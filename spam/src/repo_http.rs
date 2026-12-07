//! HTTP repositories (Stage 8 #10 part 2, D-118): the repository transport over
//! the download library of D-092, and the downloads of package archives.
//!
//! Trust never comes from here. This module only bounds what a server can make
//! SPAM receive: every file is fetched with its size bound (a role's fixed file
//! bound for `repository.json` and root files, the signed length and SHA-256 for
//! snapshot and targets files and archives), into an anonymous in-memory file
//! (`memfd_create`) that exists in no directory and disappears with the process,
//! so a failed, interrupted or killed transfer leaves nothing on disk. The bytes
//! are then read once and handed to the same checks the local-directory transport
//! feeds (signatures, thresholds, versions, expiry, lengths and digests).
//!
//! A repository is its URL followed by its mirrors; for each file the download
//! library tries them in that order, resumes a cut transfer on the next one and
//! fails a server that gives a wrong file (D-092). Time limits are per attempt
//! (`http::Limits::DEFAULT`: 15 s to connect, 30 s without data, 1 h per
//! attempt); there is no overall deadline (owner, D-092).
//!
//! Proxy settings in the environment are ignored: the process environment is
//! never read here.
use crate::{
    download::{self, Content, Event, Failure, Job, Options, Outcome},
    fs::Fd,
    http::{Error as HttpError, Limits},
    repository::{FetchError, Net, Transport},
    url::Url,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use core::sync::atomic::{AtomicU32, Ordering};
use sloplibc::{ffi, net as c};

/// Archives downloaded at the same time (owner decision, D-092).
pub const CONCURRENCY: usize = 5;

/// The time limits in use; only the test-only CLI changes them (`set_limits`).
static CONNECT_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_CONNECT_MS);
static IDLE_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_IDLE_MS);
static TOTAL_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_TOTAL_MS);

/// Replace the per-attempt time limits for this process. Called only by the
/// test-only `spam-fault` program, so the host suite can test slow servers in
/// seconds; `spam` itself always uses the documented defaults (D-118).
pub fn set_limits(limits: Limits) {
    CONNECT_MS.store(limits.connect_ms, Ordering::Relaxed);
    IDLE_MS.store(limits.idle_ms, Ordering::Relaxed);
    TOTAL_MS.store(limits.total_ms, Ordering::Relaxed);
}

/// The per-attempt time limits in use.
pub fn limits() -> Limits {
    Limits {
        connect_ms: CONNECT_MS.load(Ordering::Relaxed),
        idle_ms: IDLE_MS.load(Ordering::Relaxed),
        total_ms: TOTAL_MS.load(Ordering::Relaxed),
    }
}

fn options(concurrency: usize) -> Options {
    Options { concurrency, limits: limits(), hosts: None, resolv: None, dns_port: 0, anchors: None }
}

/// An anonymous in-memory file: the sink of one download.
struct Sink(Fd);

impl Sink {
    fn new() -> Result<Sink, i32> {
        // SAFETY: a fixed NUL-terminated name and a flag constant.
        let fd = unsafe { ffi::memfd_create(c"spam-download".as_ptr().cast(), ffi::MFD_CLOEXEC) };
        if fd < 0 {
            return Err(ffi::errno());
        }
        Ok(Sink(Fd(fd)))
    }

    /// The whole file, at most `max` bytes.
    fn bytes(&self, max: u64) -> Result<Vec<u8>, i32> {
        // SAFETY: plain integer arguments on our own descriptor.
        if unsafe { c::lseek(self.0 .0, 0, c::SEEK_SET) } < 0 {
            return Err(ffi::errno());
        }
        let max = usize::try_from(max).map_err(|_| ffi::ENOMEM)?;
        self.0.read_to_end(max).map_err(|e| match e {
            crate::fs::Error::Io(n) => n,
            _ => ffi::EIO,
        })
    }
}

/// The repository-result class of a transfer error.
fn class(error: &HttpError) -> FetchError {
    match error {
        // No trust anchors are passed yet: an https:// redirect target is refused
        // by the download library before any connection (D-119).
        HttpError::NoTrustAnchors => FetchError::Network(Net::Https),
        HttpError::Downgrade
        | HttpError::TlsName(_)
        | HttpError::HandshakeTimeout
        | HttpError::Tls { .. } => FetchError::Network(Net::Https),
        HttpError::Url(_) | HttpError::MissingLocation | HttpError::TooManyRedirects | HttpError::RedirectLoop => {
            FetchError::Network(Net::Redirect)
        }
        HttpError::Resolve(r) if r.is_local() => FetchError::Io(local_errno(r.errno)),
        HttpError::Resolve(_) => FetchError::Network(Net::Resolve),
        HttpError::Connect(_) | HttpError::ConnectTimeout => FetchError::Network(Net::Connect),
        HttpError::Io(_) => FetchError::Network(Net::Connection),
        HttpError::IdleTimeout | HttpError::TotalTimeout => FetchError::Network(Net::Timeout),
        HttpError::Status(code) => FetchError::Network(Net::Status((*code).clamp(100, 999))),
        HttpError::Protocol(_)
        | HttpError::BadContentRange
        | HttpError::UnexpectedPartial
        | HttpError::LengthMismatch
        | HttpError::ContentCoding => FetchError::Network(Net::Protocol),
        HttpError::TooLarge => FetchError::TooLarge,
        HttpError::Mismatch => FetchError::Mismatch,
        HttpError::Sink(n) | HttpError::Local(n) => FetchError::Io(local_errno(*n)),
        HttpError::Invalid(_) => FetchError::Io(22),
    }
}

/// An errno for a stored result code (1 to 4095; anything else is EIO).
fn local_errno(n: i32) -> i32 {
    if (1..=4095).contains(&n) {
        n
    } else {
        ffi::EIO
    }
}

/// What a failed download means for the repository (D-118):
/// - `NotFound` when some server answered 404 or 410: a server that can be
///   reached says the file does not exist (how a missing `metadata/root/N.json`
///   ends the root walk); trust does not depend on it, since a server can always
///   withhold files;
/// - otherwise the last attempt's class (a wrong file is `Mismatch`, a file above
///   its bound `TooLarge`, a local failure `Io`).
pub fn classify(failure: &Failure) -> FetchError {
    let missing = failure
        .attempts
        .iter()
        .any(|(_, e)| matches!(e, HttpError::Status(404 | 410)));
    if missing {
        return FetchError::NotFound;
    }
    failure.error().map_or(FetchError::Io(ffi::EIO), class)
}

/// Every attempt of a failed download in words, naming each server (host and
/// port) and the reason, for messages: `host:port: reason; …`.
pub fn describe(urls: &[Url], failure: &Failure) -> String {
    let mut parts: Vec<String> = Vec::new();
    for (mirror, error) in &failure.attempts {
        let server = urls.get(*mirror).map_or_else(|| "?".to_string(), host_port);
        parts.push(format!("{}: {}", server, error));
    }
    if parts.is_empty() {
        return "no server was tried".to_string();
    }
    parts.join("; ")
}

/// `host:port` of a URL (IPv6 in brackets).
pub fn host_port(url: &Url) -> String {
    let authority = url.authority();
    if url.port() == 80 {
        format!("{}:80", authority)
    } else {
        authority
    }
}

/// A repository reached over HTTP: its base URL and its mirrors, in the order to
/// try them. Metadata files are fetched one at a time (the TUF workflow reads
/// each file only after the one that lists it).
pub struct HttpRepository {
    bases: Vec<Url>,
    failure: Option<String>,
}

impl HttpRepository {
    /// `url` and `mirrors` as stored (repo_config::location/mirrors).
    pub fn new(url: &str, mirrors: &[String]) -> Result<HttpRepository, FetchError> {
        let bases = core::iter::once(url)
            .chain(mirrors.iter().map(String::as_str))
            .map(|u| Url::parse(u).map_err(|_| FetchError::Refused))
            .collect::<Result<Vec<_>, _>>()?;
        // No CA file reaches this transport yet (D-118): https:// is refused.
        if bases.len() > download::MAX_MIRRORS || bases.iter().any(Url::is_https) {
            return Err(FetchError::Refused);
        }
        Ok(HttpRepository { bases, failure: None })
    }

    /// The URL of `path` on every server, in order.
    pub fn urls(&self, path: &str) -> Result<Vec<Url>, FetchError> {
        self.bases
            .iter()
            .map(|b| b.child(path).map_err(|_| FetchError::Refused))
            .collect()
    }

    /// Why the last failed fetch failed, naming each server tried.
    pub fn failure(&self) -> Option<&str> {
        self.failure.as_deref()
    }

    fn get(&mut self, path: &str, content: Content) -> Result<Vec<u8>, FetchError> {
        self.failure = None;
        let urls = self.urls(path)?;
        let request = Request { urls, content };
        let mut results = download_all(core::slice::from_ref(&request), 1, &mut |_| {})?;
        match results.pop() {
            Some(Ok(bytes)) => Ok(bytes),
            Some(Err((error, why))) => {
                self.failure = Some(why);
                Err(error)
            }
            None => Err(FetchError::Io(ffi::EIO)),
        }
    }
}

impl Transport for HttpRepository {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        if max == 0 {
            return Err(FetchError::TooLarge);
        }
        self.get(path, Content::Bounded { max_size: max as u64 })
    }

    fn fetch_listed(&mut self, path: &str, length: u64, sha256: &[u8; 32]) -> Result<Vec<u8>, FetchError> {
        if length == 0 || i64::try_from(length).is_err() {
            return Err(FetchError::TooLarge);
        }
        self.get(path, Content::Known { size: length, sha256: *sha256 })
    }
}

/// One file to download: its URL on each server, in order, and what it must be.
pub struct Request {
    pub urls: Vec<Url>,
    pub content: Content,
}

/// The bytes of a downloaded file, or why it failed (the class and the
/// description of every attempt).
pub type Fetched = Result<Vec<u8>, (FetchError, String)>;

/// Download every request, at most `concurrency` at a time, each into its own
/// in-memory file, then read each file once. `observer` sees the library's
/// events (job = index into `requests`). An `Err` is a failure of the whole run
/// (no in-memory file, or `poll` or the clock failed); then nothing is returned
/// and every in-memory file is gone.
pub fn download_all(
    requests: &[Request],
    concurrency: usize,
    observer: &mut dyn FnMut(Event<'_>),
) -> Result<Vec<Fetched>, FetchError> {
    let sinks = requests
        .iter()
        .map(|_| Sink::new())
        .collect::<Result<Vec<_>, _>>()
        .map_err(|n| FetchError::Io(local_errno(n)))?;
    let jobs: Vec<Job> = requests
        .iter()
        .zip(&sinks)
        .map(|(r, s)| Job { urls: r.urls.clone(), sink: s.0 .0, content: r.content, resume: false })
        .collect();
    let outcomes: Vec<Outcome> =
        download::run(&jobs, &options(concurrency), observer).map_err(|e| class(&e))?;
    let mut out = Vec::with_capacity(requests.len());
    for ((request, sink), outcome) in requests.iter().zip(sinks).zip(outcomes) {
        out.push(match outcome {
            Ok(done) => sink
                .bytes(request.content.max_size())
                .map_err(|n| (FetchError::Io(local_errno(n)), format!("reading the downloaded file failed (errno {})", n)))
                .and_then(|bytes| {
                    if bytes.len() as u64 == done.size {
                        Ok(bytes)
                    } else {
                        Err((FetchError::Io(ffi::EIO), "the downloaded file changed size".to_string()))
                    }
                }),
            Err(failure) => Err((classify(&failure), describe(&request.urls, &failure))),
        });
        // `sink` is dropped here: the in-memory file is released before the next
        // one is read, so at most one file exists twice (memory and bytes).
    }
    Ok(out)
}
