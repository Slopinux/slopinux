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
//! attempt, unless the configuration files set them: D-132), and each file with
//! more than one server has one overall limit over them ([`job_limit_ms`], D-118);
//! with one server the per-attempt limits alone apply.
//!
//! Proxy settings in the environment are ignored: the process environment is
//! never read here.
//!
//! `https://` repositories (Stage 8 #13 part 6, D-120) use the same transport:
//! the download library fetches their URLs over TLS 1.3, verifying every server
//! against the repository's own CA certificates (`anchors`, from its stored CA
//! file), never another repository's and never none. A TLS failure fails that
//! attempt like any other transfer failure; nothing here retries it in plain
//! HTTP, and the library refuses a redirect from `https://` to `http://`.
use crate::{
    download::{self, Content, Event, Failure, Job, Options, Outcome},
    fs::Fd,
    http::{Error as HttpError, Limits},
    repository::{FetchError, Net, Tls, Transport},
    url::Url,
};
use alloc::{
    boxed::Box,
    collections::BTreeMap,
    ffi::CString,
    format,
    rc::Rc,
    string::{String, ToString},
    vec::Vec,
};
use core::sync::atomic::{AtomicPtr, AtomicU32, AtomicUsize, Ordering};
use sloplibc::{ffi, net as c};
use sloptls::{ErrorKind, Position, Reason, TlsError, TrustAnchors};

/// Archives downloaded at the same time (owner decision, D-092).
pub const CONCURRENCY: usize = 5;
/// The errno (ECANCELED) of a download stopped or never started because another
/// download of the same run failed first (D-118 O).
pub const STOPPED: i32 = 125;

/// The time limits in use; `set_limits` changes them.
static CONNECT_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_CONNECT_MS);
static IDLE_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_IDLE_MS);
static TOTAL_MS: AtomicU32 = AtomicU32::new(crate::http::DEFAULT_TOTAL_MS);

/// Replace the per-attempt time limits for this process. Called by
/// `config::apply` at the start of a command that may download, with the values
/// the configuration files set (D-132), and by the test-only `spam-fault`
/// program (`SPAM_TEST_HTTP_LIMITS`), so the host suite can test slow servers
/// in seconds.
pub fn set_limits(limits: Limits) {
    CONNECT_MS.store(limits.connect_ms, Ordering::Relaxed);
    IDLE_MS.store(limits.idle_ms, Ordering::Relaxed);
    TOTAL_MS.store(limits.total_ms, Ordering::Relaxed);
}

/// Archives downloaded at the same time in this process; only the test-only CLI
/// lowers it (`set_concurrency`), so the host suite can test the scheduling at 1,
/// 2 and 5; `spam` itself always uses [`CONCURRENCY`].
static PARALLEL: AtomicUsize = AtomicUsize::new(CONCURRENCY);

/// Set the number of parallel archive downloads for this process, 1 to
/// [`CONCURRENCY`] (other values are clamped). Called only by `spam-fault`.
pub fn set_concurrency(n: usize) {
    PARALLEL.store(n.clamp(1, CONCURRENCY), Ordering::Relaxed);
}

/// The number of parallel archive downloads in use.
pub fn concurrency() -> usize {
    PARALLEL.load(Ordering::Relaxed)
}

/// The per-attempt time limits in use.
pub fn limits() -> Limits {
    Limits {
        connect_ms: CONNECT_MS.load(Ordering::Relaxed),
        idle_ms: IDLE_MS.load(Ordering::Relaxed),
        total_ms: TOTAL_MS.load(Ordering::Relaxed),
    }
}

/// A hosts file used instead of /etc/hosts; only the test-only CLI sets it.
static HOSTS: AtomicPtr<CString> = AtomicPtr::new(core::ptr::null_mut());

/// Resolve names from `path` instead of /etc/hosts for this process. Called only
/// by the test-only `spam-fault` program (`SPAM_TEST_HOSTS`), so the host suite
/// can test DNS names with certificates for them without changing the host;
/// `spam` itself always uses /etc/hosts and DNS (D-120).
pub fn set_hosts(path: CString) {
    let old = HOSTS.swap(Box::into_raw(Box::new(path)), Ordering::Relaxed);
    if !old.is_null() {
        // SAFETY: every non-null pointer stored here came from Box::into_raw above
        // and is swapped out exactly once; the process has one thread.
        drop(unsafe { Box::from_raw(old) });
    }
}

fn hosts() -> Option<CString> {
    let p = HOSTS.load(Ordering::Relaxed);
    // SAFETY: null or a live Box from `set_hosts` (never freed while stored).
    unsafe { p.as_ref() }.cloned()
}

/// The overall limit of one file over `servers` servers (owners' answer of
/// 2026-12-07, D-118): one full attempt (the per-attempt total) plus, for every
/// other server, a failure that takes as long as the per-attempt limits let an
/// unreachable or silent server take (connect plus idle). So a healthy server at
/// the slowest speed the per-attempt limits accept (the largest file in exactly
/// the total limit) is never cut, even after every other server failed that way.
/// Defaults: 3,600 s + 8 x (15 s + 30 s) = 3,960 s (66 min) for 9 servers.
pub fn job_limit_ms(limits: Limits, servers: usize) -> u64 {
    let others = servers.saturating_sub(1) as u64;
    u64::from(limits.total_ms) + others * (u64::from(limits.connect_ms) + u64::from(limits.idle_ms))
}

fn options(concurrency: usize, anchors: Option<Rc<TrustAnchors>>) -> Options {
    Options {
        concurrency,
        limits: limits(),
        hosts: hosts(),
        resolv: None,
        dns_port: 0,
        stop_after_failure: true,
        anchors,
    }
}

/// The text of a file whose overall limit was used up before another attempt.
const OVER_LIMIT: &str = "the file took longer than its overall limit over all servers";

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

    /// The whole file, which the library reported as `size` bytes, read into one
    /// buffer allocated once at that size (no growth: the file exists at most twice
    /// in memory, here and in the in-memory file, until this sink is dropped).
    fn bytes(&self, size: u64) -> Result<Vec<u8>, i32> {
        // SAFETY: plain integer arguments on our own descriptor.
        if unsafe { c::lseek(self.0 .0, 0, c::SEEK_SET) } < 0 {
            return Err(ffi::errno());
        }
        let size = usize::try_from(size).map_err(|_| ffi::ENOMEM)?;
        let mut out: Vec<u8> = Vec::with_capacity(size);
        // SAFETY: the spare capacity is `size - out.len()` writable bytes; `set_len`
        // only covers bytes `read` has written.
        unsafe {
            while out.len() < size {
                let spare = size - out.len();
                let n = ffi::read(self.0 .0, out.as_mut_ptr().add(out.len()).cast(), spare);
                if n < 0 {
                    if ffi::errno() == ffi::EINTR {
                        continue;
                    }
                    return Err(ffi::errno());
                }
                if n == 0 {
                    return Err(ffi::EIO);
                }
                out.set_len(out.len() + (n as usize).min(spare));
            }
        }
        Ok(out)
    }
}

/// The stored class of a TLS failure (D-120). A certificate error at the trust
/// anchor is about the repository's CA file, not the server.
fn tls_class(error: &TlsError) -> FetchError {
    let tls = |t| FetchError::Network(Net::Tls(t));
    match error {
        TlsError::Certificate(e) => match (e.kind, e.position) {
            (ErrorKind::UnknownIssuer, _) => tls(Tls::UnknownCa),
            (ErrorKind::HostNameMismatch, _) => tls(Tls::HostName),
            (ErrorKind::Expired, Position::Anchor) => tls(Tls::CaExpired),
            (ErrorKind::NotYetValid, Position::Anchor) => tls(Tls::CaNotYetValid),
            (ErrorKind::Expired, _) => tls(Tls::Expired),
            (ErrorKind::NotYetValid, _) => tls(Tls::NotYetValid),
            _ => tls(Tls::Certificate),
        },
        TlsError::Fatal(Reason::OldVersion) | TlsError::PeerAlert(70) => tls(Tls::Version),
        TlsError::Truncated => tls(Tls::Truncated),
        // The kernel's random source failed: a local failure, not the server's.
        TlsError::Random => FetchError::Io(ffi::EIO),
        _ => tls(Tls::Other),
    }
}

/// The repository-result class of a transfer error.
fn class(error: &HttpError) -> FetchError {
    match error {
        // Missing CA certificates (D-120). An unconfigured HTTPS origin
        // is refused earlier as RedirectOrigin.
        HttpError::NoTrustAnchors => FetchError::Network(Net::Https),
        HttpError::Downgrade => FetchError::Network(Net::Tls(Tls::Downgrade)),
        HttpError::TlsName(_) => FetchError::Network(Net::Tls(Tls::Other)),
        HttpError::HandshakeTimeout => FetchError::Network(Net::Timeout),
        HttpError::Tls { error, .. } => tls_class(error),
        HttpError::RedirectOrigin => FetchError::Network(Net::RedirectOrigin),
        HttpError::Url(_) | HttpError::MissingLocation | HttpError::TooManyRedirects | HttpError::RedirectLoop => {
            FetchError::Network(Net::Redirect)
        }
        HttpError::Resolve(r) if r.is_local() => FetchError::Io(local_errno(r.errno)),
        HttpError::Resolve(_) => FetchError::Network(Net::Resolve),
        HttpError::Connect(_) | HttpError::ConnectTimeout => FetchError::Network(Net::Connect),
        HttpError::Io(_) => FetchError::Network(Net::Connection),
        HttpError::IdleTimeout | HttpError::TotalTimeout | HttpError::JobTimeout => FetchError::Network(Net::Timeout),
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
///   its bound `TooLarge`, a local failure `Io`), except that a refused
///   certificate is not displaced by a later network failure ([`ranked`],
///   owners' answer 187.a).
pub fn classify(failure: &Failure) -> FetchError {
    let missing = failure
        .attempts
        .iter()
        .any(|(_, e)| matches!(e, HttpError::Status(404 | 410)));
    if missing {
        return FetchError::NotFound;
    }
    let classes: Vec<FetchError> = failure.attempts.iter().map(|(_, e)| class(e)).collect();
    ranked(&classes).unwrap_or(FetchError::Io(STOPPED))
}

/// The class that stands for several failed attempts once none was missing
/// (owners' answer 187.a, 2026-12-11; D-120 K): the last one's, unless it is a
/// network failure that is no refused certificate (unreachable, a timeout, a
/// reset, an HTTP status, a broken response or redirect, another TLS failure)
/// and an earlier attempt's certificate was refused; then the last refused
/// certificate's. So a refusal is recorded whatever the order of the servers,
/// while a wrong file, a file above its bound and a local failure as the last
/// attempt still decide. `classify` and `combine` both use it. `None`: no
/// attempt.
fn ranked(classes: &[FetchError]) -> Option<FetchError> {
    let certificate = |e: &FetchError| matches!(e, FetchError::Network(Net::Tls(t)) if t.certificate());
    let last = *classes.last()?;
    if matches!(last, FetchError::Network(_)) && !certificate(&last) {
        if let Some(refused) = classes.iter().rev().find(|e| certificate(e)) {
            return Some(*refused);
        }
    }
    Some(last)
}

/// Every attempt of a failed download in words, naming each server (host and
/// port) and the reason, for messages: `host:port: reason; …`. `failed` gives
/// the URL each attempt actually failed on (after redirects), in attempt order;
/// an attempt without one is named by its mirror's configured URL.
fn describe_attempts(urls: &[Url], failure: &Failure, failed: &[Url]) -> String {
    let mut parts: Vec<String> = Vec::new();
    for (i, (mirror, error)) in failure.attempts.iter().enumerate() {
        let server = failed
            .get(i)
            .or_else(|| urls.get(*mirror))
            .map_or_else(|| "?".to_string(), host_port);
        if let Some(source) = urls.get(*mirror).map(host_port).filter(|s| *s != server) {
            parts.push(format!("{} (redirected from {}): {}", server, source, error));
        } else {
            parts.push(format!("{}: {}", server, error));
        }
    }
    if parts.is_empty() {
        return "not downloaded: another download failed first".to_string();
    }
    parts.join("; ")
}

/// Every attempt of a failed download in words, naming each configured server
/// (host and port) and the reason, for messages: `host:port: reason; …`.
pub fn describe(urls: &[Url], failure: &Failure) -> String {
    describe_attempts(urls, failure, &[])
}

/// `host:port` of a URL (IPv6 in brackets), the scheme's default port too.
pub fn host_port(url: &Url) -> String {
    let authority = url.authority();
    let default = if url.is_https() { 443 } else { 80 };
    if url.port() == default {
        format!("{}:{}", authority, default)
    } else {
        authority
    }
}

/// A repository reached over HTTP or HTTPS: its base URL and its mirrors, in the
/// order to try them, and for HTTPS its CA certificates (D-120). Metadata files
/// are fetched one at a time (the TUF workflow reads each file only after the one
/// that lists it). Four rules of D-118 live here:
/// - `start_at(k)`: fetches try servers `k`, `k + 1`, … only (a new pass of the
///   update after a server's copy failed a check, repo_cli.rs);
/// - a root file while no root is pinned (the update's look for a newer root):
///   the first server's 404 or 410 is final; the other servers are asked only
///   when the first fails in another way (owners' answer, 2026-12-07);
/// - with `pin_root(Some(digest))` (bootstrap at `repo add`): each server is
///   asked in turn for a root file until one's copy has that SHA-256 (review of
///   PR #129); else the first copy received is returned, so bootstrap moves on;
/// - a metadata fetch that asks server 0 fails when the main address
///   is down: the mirrors are not asked (owners' answer 170.b, 2026-12-11). Down
///   is any failure that is no answer about the file (`down`); the rule covers
///   every metadata file, the root lookups included (the agent's reading,
///   awaiting the owners). Recipe archives try all servers in a single job.
pub struct HttpRepository {
    bases: Vec<Url>,
    anchors: Option<Rc<TrustAnchors>>,
    failure: Option<String>,
    /// Servers whose certificate was refused while a later server delivered the
    /// file (D-120): warnings for the command to show.
    warnings: Vec<String>,
    first: usize,
    pin: Option<[u8; 32]>,
    delivered: Option<usize>,
    /// Milliseconds already spent on each file (path) by this transport, over
    /// every server and pass: one limit per file when there is more than one
    /// server (owners' answer of 2026-12-07).
    spent: BTreeMap<String, u64>,
}

/// A failed fetch from a range of servers: the class and the description.
type Failed = (FetchError, String);

/// The main address is down (owners' answer 170.b; the agent's strictest
/// reading, awaiting the owners): its failure is no answer about the file. A
/// 404/410 (`NotFound`) and a copy that is wrong (`Mismatch`) or too large
/// (`TooLarge`) are answers; no connection, a timeout, any other HTTP status, a
/// broken redirect or https:// answer and a local failure are not. A valid
/// redirect outside the configured origins fails only that server (#216).
/// A downgrade is always outside the set: mirrors must use the same scheme.
fn down(error: FetchError) -> bool {
    !matches!(
        error,
        FetchError::NotFound | FetchError::Mismatch | FetchError::TooLarge
            | FetchError::Network(Net::RedirectOrigin | Net::Tls(Tls::Downgrade))
    )
}

/// The main address's failure, which ends the fetch when it is down.
fn main_down((error, why): Failed, mirrors: bool) -> Failed {
    if mirrors {
        (error, format!("{}; mirrors are not asked while the main address is down", why))
    } else {
        (error, why)
    }
}

impl HttpRepository {
    /// `url` and `mirrors` as stored (repo_config::location/mirrors), and the
    /// repository's CA certificates: required exactly when the URL is
    /// `https://` (D-120). Refused: an `https://` repository without them, CA
    /// certificates for an `http://` one, and URLs of both schemes.
    pub fn new(url: &str, mirrors: &[String], anchors: Option<Rc<TrustAnchors>>) -> Result<HttpRepository, FetchError> {
        let bases = core::iter::once(url)
            .chain(mirrors.iter().map(String::as_str))
            .map(|u| Url::parse(u).map_err(|_| FetchError::Refused))
            .collect::<Result<Vec<_>, _>>()?;
        let https = bases.iter().filter(|u| u.is_https()).count();
        if bases.len() > download::MAX_MIRRORS
            || (https != 0 && https != bases.len())
            || (https != 0) != anchors.is_some()
        {
            return Err(FetchError::Refused);
        }
        Ok(HttpRepository {
            bases,
            anchors,
            failure: None,
            warnings: Vec::new(),
            first: 0,
            pin: None,
            delivered: None,
            spent: BTreeMap::new(),
        })
    }

    /// The URL of `path` on every server, in order.
    pub fn urls(&self, path: &str) -> Result<Vec<Url>, FetchError> {
        self.bases
            .iter()
            .map(|b| b.child(path).map_err(|_| FetchError::Refused))
            .collect()
    }

    /// How many servers serve the repository (its URL and mirrors).
    pub fn servers(&self) -> usize {
        self.bases.len()
    }

    /// Fetch from servers `k` onwards only (clamped to the last server).
    pub fn start_at(&mut self, k: usize) {
        self.first = k.min(self.bases.len() - 1);
    }

    /// Bootstrap's pinned root digest, or `None`.
    pub fn pin_root(&mut self, pin: Option<[u8; 32]>) {
        self.pin = pin;
    }

    /// The server (an index into URL and mirrors) that delivered the last file
    /// fetched successfully.
    pub fn delivered(&self) -> Option<usize> {
        self.delivered
    }

    /// `host:port` of server `i`.
    pub fn server(&self, i: usize) -> String {
        self.bases.get(i).map_or_else(|| "?".to_string(), host_port)
    }

    /// Why the last failed fetch failed, naming each server tried.
    pub fn failure(&self) -> Option<&str> {
        self.failure.as_deref()
    }

    /// Every server whose certificate was refused while another server
    /// delivered the file, since the transport was opened (D-120; the owners'
    /// answer: a refused certificate fails that server only).
    pub fn warnings(&self) -> &[String] {
        &self.warnings
    }

    /// One download of `path` from servers `from..to`, in order, within what is
    /// left of the file's one limit over all the repository's servers when there
    /// is more than one (`job_limit_ms` for all of them); with one server no
    /// deadline beyond the per-attempt limits is passed, as in `download_all`.
    /// The root lookups that ask one server at a time and the later passes of an
    /// update draw on the same limit (review of PR #130's remark).
    fn over_servers(
        &mut self, from: usize, to: usize, path: &str, content: Content, refused: &mut Vec<String>,
    ) -> Result<Got, Failed> {
        let urls = self.urls(path).map_err(|e| (e, "invalid path".to_string()))?;
        let clock = |e: i32| (FetchError::Io(local_errno(e)), "reading the clock failed".to_string());
        let limit = (self.bases.len() > 1).then(|| job_limit_ms(limits(), self.bases.len()));
        let spent = self.spent.get(path).copied().unwrap_or(0);
        let left = limit.map(|limit| limit.saturating_sub(spent));
        if left == Some(0) {
            return Err((FetchError::Network(Net::Timeout), OVER_LIMIT.to_string()));
        }
        let request = Request { urls: urls[from..to].to_vec(), content };
        let started = crate::net::now_ms().map_err(clock)?;
        let results = download(core::slice::from_ref(&request), 1, &[left], Some(&self.bases), self.anchors.clone(), &mut |event| {
            if let Event::MirrorFailed { url, error, .. } = event {
                if let Some(warning) = certificate_warning(url, error) {
                    refused.push(warning);
                }
            }
        });
        let ended = crate::net::now_ms().map_err(clock)?;
        if limit.is_some() {
            self.spent.insert(path.to_string(), spent.saturating_add(ended.saturating_sub(started)));
        }
        let mut results = results.map_err(|e| (e, "download failed".to_string()))?;
        match results.pop() {
            Some(Ok(got)) => Ok(Got { server: from + got.server, bytes: got.bytes, warnings: got.warnings }),
            Some(Err(failed)) => Err(failed),
            None => Err((FetchError::Io(ffi::EIO), "no result".to_string())),
        }
    }

    fn get(&mut self, path: &str, content: Content) -> Result<Vec<u8>, FetchError> {
        self.failure = None;
        self.delivered = None;
        let (first, n) = (self.first, self.bases.len());
        let root = path.starts_with("metadata/root/");
        let mut refused = Vec::new();
        let result = match (root, self.pin) {
            (true, Some(pin)) => {
                let mut other: Option<Got> = None;
                let mut failures: Vec<Failed> = Vec::new();
                let mut found = None;
                let mut stop = None;
                for i in first..n {
                    match self.over_servers(i, i + 1, path, content, &mut refused) {
                        Ok(got) if crate::package::sha256(&got.bytes) == pin => {
                            found = Some(got);
                            break;
                        }
                        Ok(got) => {
                            failures.push((FetchError::Mismatch, format!("{}: not the pinned root file", self.server(i))));
                            other.get_or_insert(got);
                        }
                        Err(failed) if i == 0 && down(failed.0) => {
                            stop = Some(main_down(failed, n > 1));
                            break;
                        }
                        Err(failed) => failures.push(failed),
                    }
                }
                match (stop, found.or(other)) {
                    (Some(failed), _) => Err(failed),
                    (None, Some(got)) => Ok(got),
                    (None, None) => Err(combine(failures)),
                }
            }
            (true, None) => match self.over_servers(first, first + 1, path, content, &mut refused) {
                Err((FetchError::NotFound, why)) => Err((FetchError::NotFound, why)),
                Err(head) if first == 0 && down(head.0) => Err(main_down(head, n > 1)),
                Err(head) if first + 1 < n => match self.over_servers(first + 1, n, path, content, &mut refused) {
                    Ok(got) => Ok(got),
                    Err(rest) => Err(combine(alloc::vec![head, rest])),
                },
                other => other,
            },
            // RecipeTarget::path fixes the archive namespace. Keep all URLs
            // together for resume, signed-content checks and TLS refusals.
            _ if path.starts_with("recipes/") => self.over_servers(0, n, path, content, &mut refused),
            // The main address first on its own, so that the mirrors are asked
            // only when it answered (170.b).
            _ if first == 0 && n > 1 => match self.over_servers(0, 1, path, content, &mut refused) {
                Err(head) if down(head.0) => Err(main_down(head, true)),
                Err(head) => {
                    self.over_servers(1, n, path, content, &mut refused).map_err(|rest| combine(alloc::vec![head, rest]))
                }
                other => other,
            },
            _ => self.over_servers(first, n, path, content, &mut refused),
        };
        match result {
            Ok(got) => {
                self.delivered = Some(got.server);
                // One warning per server and reason per command (fix round 1 of
                // PR #130): the server is still tried again for each file.
                for w in refused {
                    if !self.warnings.contains(&w) {
                        self.warnings.push(w);
                    }
                }
                Ok(got.bytes)
            }
            Err((error, why)) => {
                self.failure = Some(why);
                Err(error)
            }
        }
    }
}

/// Warnings identify the refusing endpoint alone, even when root bootstrap
/// tried each configured URL in a separate download.
fn certificate_warning(url: &Url, error: &HttpError) -> Option<String> {
    matches!(error, HttpError::Tls { error: TlsError::Certificate(_), .. })
        .then(|| format!("{}: {} (another server was used)", host_port(url), error))
}

/// Several failed fetches as one: missing if any was missing (D-118 F), else
/// the class [`ranked`] gives (the last one's, a refused certificate before a
/// later network failure, 187.a); every description, in order. Public for the
/// unit tests.
pub fn combine(failures: Vec<(FetchError, String)>) -> (FetchError, String) {
    let missing = failures.iter().any(|(e, _)| *e == FetchError::NotFound);
    let class = if missing {
        FetchError::NotFound
    } else {
        let classes: Vec<FetchError> = failures.iter().map(|(e, _)| *e).collect();
        ranked(&classes).unwrap_or(FetchError::Io(ffi::EIO))
    };
    (class, failures.into_iter().map(|(_, why)| why).collect::<Vec<_>>().join("; "))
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

/// A downloaded file and the server (index into the request's URLs) that
/// delivered it.
pub struct Got {
    pub bytes: Vec<u8>,
    pub server: usize,
    /// Each earlier server whose certificate was refused, in words (D-120).
    pub warnings: Vec<String>,
}

/// A downloaded file, or why it failed (the class and the description of every
/// attempt).
pub type Fetched = Result<Got, (FetchError, String)>;

/// Download every request, at most `concurrency` at a time, each into its own
/// in-memory file, then read each file once. `https://` URLs are verified
/// against `anchors` (those of the one repository the requests belong to; the
/// library refuses them without). `observer` sees the library's events (job =
/// index into `requests`). An `Err` is a failure of the whole run (no in-memory
/// file, or `poll` or the clock failed); then nothing is returned and every
/// in-memory file is gone.
/// Each request has one limit over all its servers, from its own number of
/// servers (`job_limit_ms`); with one server none beyond the per-attempt limits,
/// which are the same bound there.
pub fn download_all(
    requests: &[Request],
    concurrency: usize,
    anchors: Option<Rc<TrustAnchors>>,
    observer: &mut dyn FnMut(Event<'_>),
) -> Result<Vec<Fetched>, FetchError> {
    let job_limits: Vec<Option<u64>> = requests
        .iter()
        .map(|r| (r.urls.len() > 1).then(|| job_limit_ms(limits(), r.urls.len())))
        .collect();
    download(requests, concurrency, &job_limits, None, anchors, observer)
}

/// `download_all` with each request's overall limit given (`None`: per-attempt
/// limits only); `job_limits` has one entry per request.
fn download(
    requests: &[Request],
    concurrency: usize,
    job_limits: &[Option<u64>],
    // Metadata probes can try a subset. Archive batches may mix repositories:
    // use each request's own URLs, never the union of a batch.
    bases: Option<&[Url]>,
    anchors: Option<Rc<TrustAnchors>>,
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
        .zip(job_limits)
        .map(|((r, s), &limit_ms)| Job {
            redirect_origins: Some(Rc::from(bases.unwrap_or(&r.urls))),
            urls: r.urls.clone(),
            sink: s.0 .0,
            content: r.content,
            resume: false,
            limit_ms,
        })
        .collect();
    // A refused certificate fails that server only (owners' answer, D-120): the
    // ones a later server made up for become warnings of the file. The server
    // named is the URL the attempt failed on (after redirects, the target), not
    // the configured mirror (issue #194).
    let mut refusals: Vec<Vec<String>> = requests.iter().map(|_| Vec::new()).collect();
    let mut failed_urls: Vec<Vec<Url>> = requests.iter().map(|_| Vec::new()).collect();
    let mut watch = |event: Event<'_>| {
        if let Event::MirrorFailed { job, url, error, .. } = &event {
            if let Some(failed) = failed_urls.get_mut(*job) {
                failed.push((*url).clone());
            }
            if let (Some(warning), Some(list)) = (certificate_warning(url, error), refusals.get_mut(*job)) {
                if !list.contains(&warning) {
                    list.push(warning);
                }
            }
        }
        observer(event);
    };
    let outcomes: Vec<Outcome> =
        download::run(&jobs, &options(concurrency, anchors), &mut watch).map_err(|e| class(&e))?;
    let mut out = Vec::with_capacity(requests.len());
    for (i, ((request, sink), outcome)) in requests.iter().zip(sinks).zip(outcomes).enumerate() {
        out.push(match outcome {
            Ok(done) if done.size <= request.content.max_size() => sink
                .bytes(done.size)
                .map(|bytes| Got { bytes, server: done.mirror, warnings: core::mem::take(&mut refusals[i]) })
                .map_err(|n| (FetchError::Io(local_errno(n)), format!("reading the downloaded file failed (errno {})", n))),
            Ok(_) => Err((FetchError::Io(ffi::EIO), "the downloaded file exceeds its bound".to_string())),
            Err(failure) => Err((classify(&failure), describe_attempts(&request.urls, &failure, &failed_urls[i]))),
        });
        // `sink` is dropped here: the in-memory file is released before the next
        // one is read, so at most one file exists twice (memory and bytes).
    }
    Ok(out)
}
