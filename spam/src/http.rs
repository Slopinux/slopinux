//! HTTP/1.1 requests and one transfer on non-blocking sockets (Stage 8 #10, D-092).
//!
//! A [`Transfer`] fetches one URL into a sink file, following up to
//! [`MAX_REDIRECTS`] redirects. It is a state machine driven by the scheduler in
//! [`crate::download`]: it says which descriptor and events it waits for and until
//! when, and is told when the descriptor is ready or the time is up. Every request
//! is a new connection with `Connection: close` (no keep-alive, no pipelining).
//!
//! Trust never comes from the transport: callers verify what was downloaded. The
//! transfer only bounds it: the sink never grows beyond the caller's maximum, and a
//! body shorter than its framing promised is an error, never a success.
//!
//! `https://` (Stage 8 #13 part 5, D-119): after the TCP connect the transfer runs the
//! TLS 1.3 handshake of [`crate::transport::TlsStream`] for the URL's host, with the
//! caller's trust anchors and the real-time clock, and writes the request only once
//! the handshake is complete (the server's chain validated for that host). Every body
//! byte is authenticated plaintext from the TLS client. There is no fallback to plain
//! TCP: any TLS failure fails the attempt. How the end of a TLS connection is judged
//! (close_notify, a transport end without it, a failure) is decided in one place,
//! [`judge_tls_end`]. After a response complete by its own framing the transfer sends
//! close_notify and reads on for at most [`TLS_CLOSE_WAIT_MS`] (and the idle limit),
//! so a TLS failure that the server's last bytes carry is still seen.

use alloc::rc::Rc;
use alloc::string::String;
use alloc::vec::Vec;
use core::fmt;

use sloplibc::ffi;
use sloplibc::net::{self as c, SlopAddr};
use sloptls::{Config, ErrorKind, ServerName, TlsError, TrustAnchors, UnixTime};

use crate::fs::Fd;
use crate::http_response::{
    parse_content_range, ContentRange, Framing, Head, ParseError, ResponseParser, Single, Step,
};
use crate::net::{self, Connecting, ResolveFailure, Resolver};
use crate::transport::{Stream, TlsStream};
use crate::url::{Url, UrlError};

#[path = "http_tls.rs"]
mod tls;
pub use tls::{judge_tls_end, tls_text, TlsEnd, TLS_CLOSE_WAIT_MS};
use tls::{handshake_error, send_failure, send_request};

/// The `User-Agent` sent with every request: a fixed name, nothing about the user,
/// the machine or the version.
pub const CLIENT_NAME: &str = "spam";
/// The most redirects followed for one request (owner decision, D-092).
pub const MAX_REDIRECTS: usize = 5;
/// The largest time limit accepted, in milliseconds (24 hours).
pub const MAX_LIMIT_MS: u32 = 86_400_000;
/// The default time limits (the integration may choose others).
pub const DEFAULT_CONNECT_MS: u32 = 15_000;
pub const DEFAULT_IDLE_MS: u32 = 30_000;
pub const DEFAULT_TOTAL_MS: u32 = 3_600_000;

/// Time limits of one attempt on one mirror, in milliseconds (1 to [`MAX_LIMIT_MS`]).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limits {
    /// Name resolution, the TCP connect over all addresses and, for `https://`, the
    /// TLS handshake of each request (D-119).
    pub connect_ms: u32,
    /// The longest time without any byte sent or received on a connection.
    pub idle_ms: u32,
    /// The whole attempt, redirects included.
    pub total_ms: u32,
}

impl Limits {
    pub const DEFAULT: Limits =
        Limits { connect_ms: DEFAULT_CONNECT_MS, idle_ms: DEFAULT_IDLE_MS, total_ms: DEFAULT_TOTAL_MS };

    pub fn validate(&self) -> Result<(), Error> {
        let ok = |v: u32| (1..=MAX_LIMIT_MS).contains(&v);
        if ok(self.connect_ms) && ok(self.idle_ms) && ok(self.total_ms) {
            Ok(())
        } else {
            Err(Error::Invalid("time limit out of range"))
        }
    }
}

/// Why an attempt or a download failed.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Error {
    /// A mirror URL or a redirect target is invalid.
    Url(UrlError),
    /// An `https://` URL (a mirror or a redirect target) while the caller gave no
    /// trust anchors (D-119): refused before any connection.
    NoTrustAnchors,
    /// A redirect from `https://` to `http://` (D-119: refused as a downgrade).
    Downgrade,
    /// The host of an `https://` URL is not a name TLS can verify (sloptls
    /// `ServerName::parse`).
    TlsName(ErrorKind),
    /// The TLS handshake did not complete within the connect or the idle limit.
    HandshakeTimeout,
    /// TLS failed (`handshake`: before the handshake was complete), or the connection
    /// ended without close_notify before the response was complete
    /// ([`TlsError::Truncated`]; see [`judge_tls_end`]).
    Tls { error: TlsError, handshake: bool },
    /// The host name did not resolve.
    Resolve(ResolveFailure),
    /// No address accepted the connection; the last `connect` errno.
    Connect(i32),
    /// Resolution and connect took longer than the connect limit.
    ConnectTimeout,
    /// `send` or `recv` failed (for example ECONNRESET).
    Io(i32),
    /// Nothing was sent or received for the idle limit.
    IdleTimeout,
    /// The attempt took longer than the total limit.
    TotalTimeout,
    /// The job took longer than its overall limit across all mirrors
    /// (`download::Job::limit_ms`); final: no further mirror is tried.
    JobTimeout,
    /// The response is malformed or ended early (see [`ParseError`]).
    Protocol(ParseError),
    /// The server answered with this status (not 2xx, redirect or a handled 416).
    Status(u16),
    /// A redirect without exactly one `Location`.
    MissingLocation,
    /// More than [`MAX_REDIRECTS`] redirects.
    TooManyRedirects,
    /// A redirect back to a URL already visited in this chain.
    RedirectLoop,
    /// The repository has no configured server at the redirect origin.
    RedirectOrigin,
    /// The file would grow beyond the caller's maximum size.
    TooLarge,
    /// A 206 or 416 without a usable `Content-Range`, or a range other than the one
    /// requested.
    BadContentRange,
    /// A 206 answer to a request without `Range`.
    UnexpectedPartial,
    /// The body is shorter or longer than its `Content-Range` announced.
    LengthMismatch,
    /// A `Content-Encoding` other than identity.
    ContentCoding,
    /// The complete file has the wrong size or SHA-256 (D-092, owner answer 1).
    Mismatch,
    /// Writing, seeking or truncating the sink failed (local, final).
    Sink(i32),
    /// A local failure such as descriptor exhaustion, `poll`, the clock or an
    /// unusable resolver file (final).
    Local(i32),
    /// Invalid arguments (final).
    Invalid(&'static str),
}

impl Error {
    /// A local failure: trying another mirror cannot help. Also final: a failing
    /// random source. A refused server certificate fails that mirror only, also on a
    /// redirect target (owners' answer of 2026-12-07 to D-119 question 1): it is never
    /// retried on that server for this file, and it is reported as itself.
    pub fn is_final(&self) -> bool {
        matches!(
            self,
            Self::Sink(_) | Self::Local(_) | Self::Invalid(_) | Self::JobTimeout | Self::Tls { error: TlsError::Random, .. }
        )
    }

    /// The connection was cut while the body was arriving: the bytes received so far
    /// are kept so that the next attempt can resume them with `Range`.
    /// Over TLS the sink only ever holds plaintext the TLS client authenticated, so
    /// a transport end without close_notify keeps it too; any other TLS failure
    /// discards what the attempt wrote (D-119).
    pub fn keeps_partial(&self) -> bool {
        matches!(
            self,
            Self::Io(_)
                | Self::IdleTimeout
                | Self::TotalTimeout
                | Self::Protocol(ParseError::Truncated)
                | Self::Tls { error: TlsError::Truncated, handshake: false }
        )
    }

    /// A short stable name, for tests and `--json` output.
    pub fn code(&self) -> &'static str {
        match self {
            Self::Url(_) => "bad-url",
            Self::NoTrustAnchors => "no-trust-anchors",
            Self::Downgrade => "https-downgrade",
            Self::TlsName(_) => "tls-name",
            Self::HandshakeTimeout => "tls-handshake-timeout",
            Self::Tls { error: TlsError::Certificate(_), .. } => "tls-certificate",
            Self::Tls { error: TlsError::Truncated, handshake: false } => "tls-truncated",
            Self::Tls { .. } => "tls",
            Self::Resolve(_) => "resolve",
            Self::Connect(_) => "connect",
            Self::ConnectTimeout => "connect-timeout",
            Self::Io(_) => "io",
            Self::IdleTimeout => "idle-timeout",
            Self::TotalTimeout => "total-timeout",
            Self::JobTimeout => "job-timeout",
            Self::Protocol(_) => "protocol",
            Self::Status(_) => "status",
            Self::MissingLocation => "missing-location",
            Self::TooManyRedirects => "too-many-redirects",
            Self::RedirectLoop => "redirect-loop",
            Self::RedirectOrigin => "redirect-origin",
            Self::TooLarge => "too-large",
            Self::BadContentRange => "bad-content-range",
            Self::UnexpectedPartial => "unexpected-partial",
            Self::LengthMismatch => "length-mismatch",
            Self::ContentCoding => "content-coding",
            Self::Mismatch => "mismatch",
            Self::Sink(_) => "sink",
            Self::Local(_) => "local",
            Self::Invalid(_) => "invalid",
        }
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Url(e) => write!(f, "{}", e),
            Self::NoTrustAnchors => {
                f.write_str("https:// needs trusted CA certificates, and none were given (pass the CA file)")
            }
            Self::Downgrade => f.write_str("refused a redirect from https:// to http://"),
            Self::TlsName(kind) => write!(f, "host name cannot be used with TLS: {}", kind.message()),
            Self::HandshakeTimeout => f.write_str("TLS handshake timed out"),
            Self::Tls { error, handshake } => f.write_str(&tls_text(error, *handshake)),
            Self::Resolve(r) => write!(f, "{}", r.text()),
            Self::Connect(errno) => write!(f, "connection failed (errno {})", errno),
            Self::ConnectTimeout => f.write_str("connection timed out"),
            Self::Io(errno) => write!(f, "connection error (errno {})", errno),
            Self::IdleTimeout => f.write_str("no data received in time"),
            Self::TotalTimeout => f.write_str("download took too long"),
            Self::JobTimeout => f.write_str("the file took longer than its overall limit over all servers"),
            Self::Protocol(e) => write!(f, "invalid response: {}", e),
            Self::Status(code) => write!(f, "server answered {}", code),
            Self::MissingLocation => f.write_str("redirect without a single Location"),
            Self::TooManyRedirects => f.write_str("too many redirects"),
            Self::RedirectLoop => f.write_str("redirect loop"),
            Self::RedirectOrigin => f.write_str("refused a redirect to an unconfigured origin"),
            Self::TooLarge => f.write_str("file larger than allowed"),
            Self::BadContentRange => f.write_str("invalid Content-Range"),
            Self::UnexpectedPartial => f.write_str("partial content that was not requested"),
            Self::LengthMismatch => f.write_str("body length differs from Content-Range"),
            Self::ContentCoding => f.write_str("unsupported Content-Encoding"),
            Self::Mismatch => f.write_str("downloaded file has the wrong size or checksum"),
            Self::Sink(errno) => write!(f, "cannot write the file (errno {})", errno),
            Self::Local(errno) => write!(f, "local error (errno {})", errno),
            Self::Invalid(what) => write!(f, "invalid download: {}", what),
        }
    }
}

/// The bytes of a GET request for `url`, with `Range: bytes=OFFSET-` if `offset` > 0.
pub fn request(url: &Url, offset: u64) -> Vec<u8> {
    let mut text = String::new();
    text.push_str("GET ");
    text.push_str(&url.target());
    text.push_str(" HTTP/1.1\r\nHost: ");
    text.push_str(&url.authority());
    text.push_str("\r\nUser-Agent: ");
    text.push_str(CLIENT_NAME);
    text.push_str("\r\nAccept-Encoding: identity\r\n");
    if offset > 0 {
        text.push_str(&alloc::format!("Range: bytes={}-\r\n", offset));
    }
    text.push_str("Connection: close\r\n\r\n");
    text.into_bytes()
}

fn sink_truncate(sink: i32, length: u64) -> Result<(), Error> {
    let length = i64::try_from(length).map_err(|_| Error::Sink(c::EINVAL))?;
    // SAFETY: plain integer arguments.
    if unsafe { c::ftruncate(sink, length) } != 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    sink_seek(sink, length as u64)
}

fn sink_seek(sink: i32, offset: u64) -> Result<(), Error> {
    let offset = i64::try_from(offset).map_err(|_| Error::Sink(c::EINVAL))?;
    // SAFETY: plain integer arguments.
    if unsafe { c::lseek(sink, offset, c::SEEK_SET) } < 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    Ok(())
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Phase {
    /// Waiting for a non-blocking connect to the address before `next_addr`.
    Connecting,
    /// `https://`: the TLS handshake runs (D-119).
    Handshaking,
    Sending,
    Receiving,
    /// `https://`: the response is complete by its framing; close_notify was queued
    /// and the end of the connection is awaited (at most [`TLS_CLOSE_WAIT_MS`]).
    Closing,
    Complete,
}

/// What happened in one step of a transfer.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Progress {
    /// Bytes were written to the sink (or it was truncated for a restart).
    pub wrote: bool,
    /// A redirect is being followed.
    pub redirected: bool,
    /// The file is complete.
    pub complete: bool,
}

/// An `https://` server whose certificate was refused while one file was fetched,
/// with that refusal (D-119; the maintainer's P2 of 2026-12-07): the name TLS
/// verified and the port. [`crate::download::run`] keeps them per job and passes them
/// to each attempt; [`Transfer`] fails before any connection to one of them, for a
/// mirror URL and for a redirect target alike, with the same error.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Refused {
    pub name: ServerName,
    pub port: u16,
    pub error: TlsError,
}

/// One URL fetched into a sink, with redirects. See the module documentation.
pub struct Transfer {
    url: Url,
    redirect_origins: Option<Rc<[Url]>>,
    visited: Vec<Url>,
    sink: i32,
    max_size: u64,
    /// The expected SHA-256 of the whole file; its size is then exactly `max_size`.
    expect: Option<[u8; 32]>,
    limits: Limits,
    /// Trust anchors for `https://` URLs (D-119); `None`: `https://` is refused.
    anchors: Option<Rc<TrustAnchors>>,
    /// Servers whose certificate an earlier attempt for this file refused: never
    /// contacted again (D-119).
    refused: Vec<Refused>,
    /// The sink length that later failures fall back to (see [`Transfer::fail`]).
    base: u64,
    /// The sink length including `pending`.
    written: u64,
    /// Body bytes of the current `feed` call, written to the sink at its end.
    pending: Vec<u8>,
    /// The final sink length, once the response tells it.
    total: Option<u64>,
    /// The `Range` offset of the current request (0: none).
    range: u64,
    restarted: bool,
    phase: Phase,
    /// The connecting socket, then the request's connection (plain or TLS).
    stream: Option<Stream>,
    /// The TLS server name of the current URL (its host), for `https://`.
    server_name: Option<ServerName>,
    addrs: Vec<SlopAddr>,
    next_addr: usize,
    last_errno: i32,
    request: Vec<u8>,
    sent: usize,
    parser: ResponseParser,
    connect_deadline: u64,
    phase_deadline: u64,
    total_deadline: u64,
    /// [`Fetch::deadline`], `u64::MAX` without one.
    job_deadline: u64,
}

/// What one attempt fetches, and where to (the arguments of [`Transfer::start`]).
pub struct Fetch {
    /// Configured repository servers; None for unrestricted HTTP clients.
    pub redirect_origins: Option<Rc<[Url]>>,
    pub url: Url,
    /// The sink, holding `written` valid bytes (resumed with `Range` if above 0)
    /// and positioned after them.
    pub sink: i32,
    pub written: u64,
    pub max_size: u64,
    /// With a SHA-256, the finished file must be exactly `max_size` bytes with it,
    /// and `sink` must be open for reading too.
    pub expect: Option<[u8; 32]>,
    /// The CA certificates `https://` URLs are verified against (none: `https://`
    /// fails with [`Error::NoTrustAnchors`]).
    pub anchors: Option<Rc<TrustAnchors>>,
    /// Servers whose certificate was refused earlier for this file; the URL and
    /// every redirect target on one of them fails with that refusal before any
    /// connection.
    pub refused: Vec<Refused>,
    /// The end of the whole job on the monotonic clock (`net::now_ms`), over all
    /// its mirrors (`download::Job::limit_ms`). This attempt's own waits (name
    /// lookups, the first and after a redirect, and the time until `poll` wakes
    /// it) end there with [`Error::JobTimeout`]; the scheduler then ends the
    /// attempt after at most one more read of a ready socket. Another job's name
    /// lookup started before this deadline is cut at it too (owners' answer 192.b;
    /// every mirror refreshes this cap, leaving expired deadlines out, #191).
    /// A later synchronous lookup can delay reporting expiry, as can hashing a
    /// finished file (191.a, D-118).
    /// `None`: only the per-attempt limits.
    pub deadline: Option<u64>,
}

impl Transfer {
    /// Starts fetching `fetch.url` into `fetch.sink` (see [`Fetch`]).
    pub fn start(fetch: Fetch, limits: Limits, resolver: &mut Resolver, now: u64) -> Result<Transfer, Error> {
        let Fetch { url, redirect_origins, sink, written, max_size, expect, anchors, refused, deadline } = fetch;
        let mut transfer = Transfer {
            redirect_origins,
            visited: alloc::vec![url.clone()],
            url,
            sink,
            max_size,
            expect,
            limits,
            anchors,
            refused,
            base: written,
            written,
            pending: Vec::new(),
            total: None,
            range: 0,
            restarted: false,
            phase: Phase::Complete,
            stream: None,
            server_name: None,
            addrs: Vec::new(),
            next_addr: 0,
            last_errno: 0,
            request: Vec::new(),
            sent: 0,
            parser: ResponseParser::new(),
            connect_deadline: 0,
            phase_deadline: 0,
            total_deadline: now.saturating_add(u64::from(limits.total_ms)),
            job_deadline: deadline.unwrap_or(u64::MAX),
        };
        transfer.begin_request(resolver, now)?;
        Ok(transfer)
    }

    /// The URL now being fetched (after redirects).
    pub fn url(&self) -> &Url {
        &self.url
    }

    /// The server this attempt failed on, if `error` refused its certificate: the
    /// current URL's TLS name and port (after redirects, the target's).
    pub fn refusal(&self, error: &Error) -> Option<Refused> {
        match error {
            Error::Tls { error: error @ TlsError::Certificate(_), .. } => {
                self.server_name.map(|name| Refused { name, port: self.url.port(), error: *error })
            }
            _ => None,
        }
    }

    /// The current sink length.
    pub fn written(&self) -> u64 {
        self.written
    }

    /// The sink holds bytes this attempt did not fetch: it continued an earlier
    /// file with `Range` and was not answered with the whole file (D-118).
    pub fn continued(&self) -> bool {
        self.base > 0
    }

    /// The response is complete by its own length and only the end of the TLS
    /// connection is awaited (close_notify): the file needs nothing more from the
    /// server (D-119; a missing close_notify is then no error).
    pub fn awaiting_close(&self) -> bool {
        self.phase == Phase::Closing
    }

    /// The final length, once known.
    pub fn total(&self) -> Option<u64> {
        self.total
    }

    /// The descriptor and poll events this transfer waits for.
    pub fn interest(&self) -> Option<(i32, i16)> {
        let stream = self.stream.as_ref()?;
        let fd = stream.fd();
        let events = match (self.phase, stream) {
            (Phase::Connecting, _) | (Phase::Sending, Stream::Plain(_)) => c::POLLOUT,
            (Phase::Receiving, Stream::Plain(_)) => c::POLLIN,
            // TLS: POLLOUT while output waits, POLLIN while input is wanted. While
            // the request is being sent the server's bytes wait in the kernel, so a
            // readable socket cannot wake this transfer in vain.
            (Phase::Handshaking | Phase::Receiving | Phase::Closing, Stream::Tls(tls)) => tls.events(true),
            (Phase::Sending, Stream::Tls(_)) => c::POLLOUT,
            _ => 0,
        };
        Some((fd, events))
    }

    /// When the transfer next has to act if nothing happens.
    pub fn deadline(&self) -> u64 {
        let deadline = self.phase_deadline.min(self.total_deadline).min(self.job_deadline);
        if self.phase == Phase::Handshaking {
            // The handshake is part of establishing the connection (D-119).
            deadline.min(self.connect_deadline)
        } else {
            deadline
        }
    }

    /// A new request on `self.url` from the current sink length: resolve, connect.
    fn begin_request(&mut self, resolver: &mut Resolver, now: u64) -> Result<(), Error> {
        self.stream = None;
        self.server_name = None;
        self.range = self.written;
        self.request = request(&self.url, self.range);
        self.sent = 0;
        self.parser = ResponseParser::new();
        self.total = None;
        if self.url.is_https() {
            // Checked before any lookup or connection: never plaintext, never
            // unverified (D-119).
            if self.anchors.is_none() {
                return Err(Error::NoTrustAnchors);
            }
            let name = ServerName::parse(self.url.host().as_bytes()).map_err(Error::TlsName)?;
            // A server whose certificate was refused for this file is not contacted
            // again, by mirror or by redirect (D-119; the maintainer's P2 of
            // 2026-12-07): this attempt fails with that refusal.
            let port = self.url.port();
            if let Some(r) = self.refused.iter().find(|r| r.name == name && r.port == port) {
                return Err(Error::Tls { error: r.error, handshake: true });
            }
            self.server_name = Some(name);
        }
        self.connect_deadline = now.saturating_add(u64::from(self.limits.connect_ms));
        // The lookup may use neither more than the connect limit nor the total
        // time that is left, of the attempt or of the job.
        if now >= self.job_deadline {
            return Err(Error::JobTimeout);
        }
        let left = self.connect_deadline.min(self.total_deadline).min(self.job_deadline).saturating_sub(now);
        if left == 0 {
            return Err(Error::TotalTimeout);
        }
        let timeout = i32::try_from(left).unwrap_or(i32::MAX);
        let looked_up = resolver.resolve(self.url.host(), timeout);
        let now = net::now_ms().map_err(Error::Local)?;
        self.addrs = match looked_up {
            Ok(addrs) => addrs,
            Err(failure) if failure.is_local() => {
                return Err(Error::Local(if failure.errno > 0 { failure.errno } else { ffi::EIO }));
            }
            Err(_) if now >= self.job_deadline => return Err(Error::JobTimeout),
            Err(_) if now >= self.total_deadline => return Err(Error::TotalTimeout),
            Err(failure) => return Err(Error::Resolve(failure)),
        };
        if now >= self.job_deadline {
            return Err(Error::JobTimeout);
        }
        self.next_addr = 0;
        self.last_errno = 0;
        self.connect_next(now)
    }

    /// Starts a connect to the next address, with an equal share of the connect
    /// time that is left (as `slop_tcp_connect` does).
    fn connect_next(&mut self, now: u64) -> Result<(), Error> {
        self.stream = None;
        loop {
            if now >= self.connect_deadline {
                return Err(Error::ConnectTimeout);
            }
            let Some(addr) = self.addrs.get(self.next_addr).copied() else {
                return Err(if self.last_errno == c::ETIMEDOUT {
                    Error::ConnectTimeout
                } else {
                    Error::Connect(self.last_errno)
                });
            };
            let remaining = (self.addrs.len() - self.next_addr) as u64;
            self.next_addr += 1;
            let share = ((self.connect_deadline - now) / remaining).max(1);
            match net::connect_start(&addr, self.url.port()) {
                Ok(Connecting::Connected(fd)) => return self.connected(fd, now),
                Ok(Connecting::InProgress(fd)) => {
                    self.stream = Some(Stream::Plain(fd));
                    self.phase = Phase::Connecting;
                    self.phase_deadline = now.saturating_add(share);
                    return Ok(());
                }
                Err((true, errno)) => return Err(Error::Local(errno)),
                Err((false, errno)) => self.last_errno = errno,
            }
        }
    }

    /// The TCP connection is up: send the request (`http://`) or start the TLS
    /// handshake for the current URL's host (`https://`). A TLS failure is never a
    /// reason to try the next address or plain TCP: it fails the attempt.
    fn connected(&mut self, fd: Fd, now: u64) -> Result<(), Error> {
        self.phase_deadline = now.saturating_add(u64::from(self.limits.idle_ms));
        if !self.url.is_https() {
            self.stream = Some(Stream::Plain(fd));
            self.phase = Phase::Sending;
            return Ok(());
        }
        let (Some(anchors), Some(server_name)) = (self.anchors.clone(), self.server_name) else {
            return Err(Error::NoTrustAnchors);
        };
        let time = net::unix_time().map_err(Error::Local)?;
        let config = Config { server_name, anchors, now: UnixTime(time) };
        let tls = TlsStream::new(fd, config).map_err(|error| Error::Tls { error, handshake: true })?;
        self.stream = Some(Stream::Tls(alloc::boxed::Box::new(tls)));
        self.phase = Phase::Handshaking;
        Ok(())
    }

    /// The deadline has passed (`now >= deadline()`).
    pub fn on_timer(&mut self, now: u64) -> Result<Progress, Error> {
        if self.phase == Phase::Closing {
            if now >= self.deadline() {
                return self.finish_closing(None);
            }
            return Ok(Progress::default());
        }
        if now >= self.job_deadline {
            return Err(Error::JobTimeout);
        }
        if now >= self.total_deadline {
            return Err(Error::TotalTimeout);
        }
        if self.phase == Phase::Handshaking && now >= self.connect_deadline {
            return Err(Error::HandshakeTimeout);
        }
        if now < self.phase_deadline {
            return Ok(Progress::default());
        }
        match self.phase {
            Phase::Connecting => {
                self.last_errno = c::ETIMEDOUT;
                self.connect_next(now)?;
                Ok(Progress::default())
            }
            Phase::Handshaking => Err(Error::HandshakeTimeout),
            Phase::Sending | Phase::Receiving => Err(Error::IdleTimeout),
            Phase::Closing | Phase::Complete => Ok(Progress::default()),
        }
    }

    /// The descriptor reported `revents`. `buffer` is scratch space for `recv` (and,
    /// for TLS, the decrypted data: at least 2 bytes).
    pub fn on_ready(
        &mut self,
        revents: i16,
        now: u64,
        buffer: &mut [u8],
        resolver: &mut Resolver,
    ) -> Result<Progress, Error> {
        if revents & c::POLLNVAL != 0 {
            return Err(Error::Local(ffi::EBADF));
        }
        if self.phase == Phase::Closing {
            return self.closing_step(now, buffer);
        }
        // A peer that keeps the socket busy must not outlive the total limit (the
        // scheduler enforces the job's deadline, see `download::run`).
        if now >= self.total_deadline {
            return Err(Error::TotalTimeout);
        }
        // Nor the connect limit, which covers the TCP connect and the TLS handshake:
        // `download::run` handles a ready descriptor before an expired deadline, so a
        // server that keeps the handshake's socket readable would otherwise never meet
        // the timer path (D-119; the maintainer's P2 of 2026-12-07).
        if now >= self.connect_deadline {
            match self.phase {
                Phase::Connecting => return Err(Error::ConnectTimeout),
                Phase::Handshaking => return Err(Error::HandshakeTimeout),
                _ => {}
            }
        }
        let idle = u64::from(self.limits.idle_ms);
        match (self.phase, self.stream.as_mut()) {
            (_, None) | (Phase::Complete | Phase::Closing, _) => Ok(Progress::default()),
            (Phase::Connecting, Some(stream)) => {
                let Stream::Plain(fd) = stream else {
                    return Ok(Progress::default());
                };
                let error = net::connect_result(fd);
                if error != 0 {
                    self.last_errno = error;
                    self.connect_next(now)?;
                    return Ok(Progress::default());
                }
                let Some(Stream::Plain(fd)) = self.stream.take() else {
                    return Ok(Progress::default());
                };
                self.connected(fd, now)?;
                Ok(Progress::default())
            }
            (Phase::Handshaking, Some(Stream::Tls(tls))) => {
                let before = tls.activity();
                let connected = tls.handshake(buffer).map_err(handshake_error)?;
                if tls.activity() != before {
                    self.phase_deadline = now.saturating_add(idle);
                }
                if connected {
                    // Only now may the request be written (D-119).
                    self.phase = Phase::Sending;
                    self.phase_deadline = now.saturating_add(idle);
                }
                Ok(Progress::default())
            }
            (Phase::Sending, Some(Stream::Plain(fd))) => {
                let n = net::send(fd, &self.request[self.sent..]).map_err(Error::Io)?;
                if n > 0 {
                    self.sent += n;
                    self.phase_deadline = now.saturating_add(idle);
                    if self.sent >= self.request.len() {
                        self.phase = Phase::Receiving;
                    }
                }
                Ok(Progress::default())
            }
            (Phase::Sending, Some(Stream::Tls(tls))) => {
                let before = tls.activity();
                let done = match send_request(tls, &self.request, &mut self.sent) {
                    Ok(done) => done,
                    // The server's alert, if one arrived before a reset, is what the
                    // user sees (owners' answer 145.b of 2026-12-11, D-119).
                    Err(error) => return Err(send_failure(tls, error, buffer)),
                };
                if tls.activity() != before {
                    self.phase_deadline = now.saturating_add(idle);
                }
                if !done {
                    return Ok(Progress::default());
                }
                self.phase = Phase::Receiving;
                // Data the TLS client already holds would not wake `poll`.
                self.receive_tls(now, buffer, resolver, false)
            }
            (Phase::Receiving, Some(Stream::Plain(fd))) => {
                let Some(n) = net::recv(fd, buffer).map_err(Error::Io)? else {
                    return Ok(Progress::default());
                };
                self.phase_deadline = now.saturating_add(idle);
                if n == 0 {
                    self.parser.finish().map_err(Error::Protocol)?;
                    return self.complete(true);
                }
                self.feed_and_flush(n, buffer, resolver, now)
            }
            (Phase::Receiving, Some(Stream::Tls(_))) => self.receive_tls(now, buffer, resolver, true),
            (Phase::Handshaking, Some(Stream::Plain(_))) => Ok(Progress::default()),
        }
    }

    /// Passes `buffer[..n]` through the parser into the sink, then writes the body
    /// bytes of this call to the sink in one write; after an error they are dropped,
    /// so `written` is again the sink's length.
    fn feed_and_flush(&mut self, n: usize, buffer: &[u8], resolver: &mut Resolver, now: u64) -> Result<Progress, Error> {
        match self.feed(n, buffer, resolver, now) {
            Ok(progress) => {
                self.flush()?;
                Ok(progress)
            }
            Err(error) => {
                self.written -= self.pending.len() as u64;
                self.pending.clear();
                Err(error)
            }
        }
    }

    /// Passes `buffer[..n]` through the parser into the sink.
    fn feed(&mut self, n: usize, buffer: &[u8], resolver: &mut Resolver, now: u64) -> Result<Progress, Error> {
        let mut input = &buffer[..n];
        let mut progress = Progress::default();
        loop {
            let (used, step) = self.parser.advance(input).map_err(Error::Protocol)?;
            input = &input[used..];
            match step {
                Step::NeedMore => return Ok(progress),
                Step::Head => {
                    let head = self.parser.head().cloned().ok_or(Error::Protocol(ParseError::Truncated))?;
                    match self.on_head(&head, resolver, now)? {
                        HeadAction::Body => progress.wrote = true,
                        HeadAction::Redirected => {
                            progress.redirected = true;
                            return Ok(progress);
                        }
                        HeadAction::Restarted => {
                            progress.wrote = true;
                            return Ok(progress);
                        }
                        HeadAction::Complete => {
                            let mut done = self.message_done(now)?;
                            done.wrote = true;
                            return Ok(done);
                        }
                    }
                }
                Step::Data(data) => {
                    self.write(data)?;
                    progress.wrote = true;
                }
                Step::Done => {
                    let mut done = self.message_done(now)?;
                    done.wrote |= progress.wrote;
                    return Ok(done);
                }
            }
        }
    }

    fn write(&mut self, data: &[u8]) -> Result<(), Error> {
        let end = self.written.checked_add(data.len() as u64).ok_or(Error::TooLarge)?;
        if end > self.max_size {
            return Err(Error::TooLarge);
        }
        if self.total.is_some_and(|total| end > total) {
            return Err(Error::LengthMismatch);
        }
        self.pending.extend_from_slice(data);
        self.written = end;
        Ok(())
    }

    /// Writes the pending body bytes to the sink.
    fn flush(&mut self) -> Result<(), Error> {
        if !self.pending.is_empty() {
            sloplibc::io::write_all(self.sink, &self.pending).map_err(|e| Error::Sink(e.0))?;
            self.pending.clear();
        }
        Ok(())
    }

    /// The message ended (`closed`: by the connection closing). Checks the length
    /// the response announced and, with `expect`, the size and SHA-256 of the whole
    /// file before reporting success.
    fn complete(&mut self, closed: bool) -> Result<Progress, Error> {
        self.flush()?;
        if self.total.is_some_and(|total| total != self.written) {
            // A close before the announced end is a cut connection; a framed body
            // (chunked) that ends early contradicts its own Content-Range.
            return Err(if closed { Error::Protocol(ParseError::Truncated) } else { Error::LengthMismatch });
        }
        if let Some(expected) = self.expect {
            if self.written != self.max_size || sink_sha256(self.sink, self.written)? != Some(expected) {
                return Err(Error::Mismatch);
            }
        }
        self.phase = Phase::Complete;
        self.stream = None;
        Ok(Progress { complete: true, ..Progress::default() })
    }

    /// Starts the body over from byte 0 (a 200 to a `Range` request, or a 416).
    fn restart_sink(&mut self) -> Result<(), Error> {
        sink_truncate(self.sink, 0)?;
        self.written = 0;
        self.base = 0;
        Ok(())
    }

    fn on_head(&mut self, head: &Head, resolver: &mut Resolver, now: u64) -> Result<HeadAction, Error> {
        match head.status {
            200 | 206 => {
                for value in head.values("content-encoding") {
                    for coding in value.split(|&b| b == b',') {
                        let coding = coding.trim_ascii();
                        if !coding.is_empty() && !coding.eq_ignore_ascii_case(b"identity") {
                            return Err(Error::ContentCoding);
                        }
                    }
                }
                let body = match head.framing {
                    Framing::Length(n) => Some(n),
                    _ => None,
                };
                if head.status == 200 {
                    if self.range > 0 {
                        // The whole representation, not the range (RFC 9110 §14.2).
                        self.restart_sink()?;
                    }
                    self.total = body;
                } else {
                    if self.range == 0 {
                        return Err(Error::UnexpectedPartial);
                    }
                    let Single::One(value) = head.single("content-range") else {
                        return Err(Error::BadContentRange);
                    };
                    let Some(ContentRange::Range { first, last, complete }) = parse_content_range(value) else {
                        return Err(Error::BadContentRange);
                    };
                    // The exclusive end and the length come from the network: checked,
                    // an unrepresentable value is a bad range, never an abort.
                    let end = last.checked_add(1).ok_or(Error::BadContentRange)?;
                    let length = end.checked_sub(first).ok_or(Error::BadContentRange)?;
                    let ends_at_end = complete.is_none_or(|c| end == c);
                    if first != self.range || !ends_at_end || body.is_some_and(|n| n != length) {
                        return Err(Error::BadContentRange);
                    }
                    self.total = Some(end);
                }
                if self.total.is_some_and(|total| total > self.max_size) {
                    return Err(Error::TooLarge);
                }
                Ok(HeadAction::Body)
            }
            416 if self.range > 0 => {
                let complete = match head.single("content-range") {
                    Single::One(value) => match parse_content_range(value) {
                        Some(ContentRange::Unsatisfied { complete }) => Some(complete),
                        _ => return Err(Error::BadContentRange),
                    },
                    Single::Absent => None,
                    Single::Repeated => return Err(Error::BadContentRange),
                };
                if complete == Some(self.range) {
                    // The partial file already is the whole representation.
                    self.total = complete;
                    return Ok(HeadAction::Complete);
                }
                if self.restarted {
                    return Err(Error::Status(416));
                }
                // The partial file does not fit the representation: fetch it whole.
                self.restarted = true;
                self.restart_sink()?;
                self.begin_request(resolver, now)?;
                Ok(HeadAction::Restarted)
            }
            301 | 302 | 303 | 307 | 308 => {
                let Single::One(location) = head.single("location") else {
                    return Err(Error::MissingLocation);
                };
                let text = core::str::from_utf8(location).map_err(|_| Error::Url(UrlError::BadCharacter))?;
                let target = self.url.join(text).map_err(Error::Url)?;
                // D-119: https:// may lead to https:// only (a downgrade is
                // refused); http:// may lead to https://, verified for the new host.
                if self.url.is_https() && !target.is_https() {
                    return Err(Error::Downgrade);
                }
                // Check each origin before begin_request checks trust anchors
                // and resolves the target. An unauthorized HTTPS redirect
                // must allow mirror fallback even without a CA file.
                if let Some(servers) = &self.redirect_origins {
                    if !servers.iter().any(|u| {
                        u.scheme() == target.scheme() && u.host() == target.host() && u.port() == target.port()
                    }) {
                        return Err(Error::RedirectOrigin);
                    }
                }
                if self.visited.contains(&target) {
                    return Err(Error::RedirectLoop);
                }
                if self.visited.len() > MAX_REDIRECTS {
                    return Err(Error::TooManyRedirects);
                }
                self.visited.push(target.clone());
                self.url = target;
                self.begin_request(resolver, now)?;
                Ok(HeadAction::Redirected)
            }
            code => Err(Error::Status(code)),
        }
    }

    /// The sink length to keep after this attempt failed with `error`, after cutting
    /// the sink to it: nothing after a [`Error::Mismatch`]; the bytes received so far
    /// when the connection was cut ([`Error::keeps_partial`]); the sink is left as
    /// it is after a [`Error::Sink`] failure (it cannot be trusted to truncate);
    /// otherwise the length before this attempt wrote anything.
    pub fn fail(&mut self, error: &Error) -> Result<u64, Error> {
        self.stream = None;
        self.phase = Phase::Complete;
        self.pending.clear();
        if matches!(error, Error::Sink(_)) {
            return Ok(self.written);
        }
        if *error == Error::Mismatch {
            self.base = 0;
        }
        if !error.keeps_partial() && self.written != self.base {
            sink_truncate(self.sink, self.base)?;
            self.written = self.base;
        }
        Ok(self.written)
    }
}

/// The SHA-256 of the first `length` bytes of `sink`, read from offset 0, or `None`
/// if the file holds fewer bytes. The sink is left positioned at `length`.
fn sink_sha256(sink: i32, length: u64) -> Result<Option<[u8; 32]>, Error> {
    sink_seek(sink, 0)?;
    let mut ctx = core::mem::MaybeUninit::<slopcrypto::Sha256Ctx>::uninit();
    // SAFETY: init fully initialises the context it is given.
    unsafe { slopcrypto::slop_sha256_init(ctx.as_mut_ptr()) };
    // SAFETY: slop_sha256_init initialised it.
    let mut ctx = unsafe { ctx.assume_init() };
    let mut buffer = alloc::vec![0u8; 64 * 1024];
    let mut left = length;
    while left > 0 {
        let want = usize::try_from(left).map_or(buffer.len(), |l| l.min(buffer.len()));
        // SAFETY: `buffer` is writable for `want` bytes.
        let n = unsafe { ffi::read(sink, buffer.as_mut_ptr().cast(), want) };
        if n < 0 {
            let errno = ffi::errno();
            if errno == ffi::EINTR {
                continue;
            }
            return Err(Error::Sink(errno));
        }
        let n = usize::try_from(n).unwrap_or(0).min(want);
        if n == 0 {
            break;
        }
        // SAFETY: the first `n` bytes of `buffer` are initialised; ctx is valid.
        unsafe { slopcrypto::slop_sha256_update(&mut ctx, buffer.as_ptr().cast(), n) };
        left -= n as u64;
    }
    let mut out = [0u8; 32];
    // SAFETY: ctx is a valid context and `out` has room for 32 bytes.
    unsafe { slopcrypto::slop_sha256_final(&mut ctx, out.as_mut_ptr()) };
    sink_seek(sink, length)?;
    Ok(if left == 0 { Some(out) } else { None })
}

enum HeadAction {
    Body,
    Redirected,
    Restarted,
    Complete,
}
