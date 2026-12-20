//! The HTTP-over-TLS seam under random schedules (Stage 8 #13 part 5, D-119).
//!
//! Each case runs the real `spam::http::Transfer` (connect, TLS handshake, request,
//! response parser, sink, the end-of-connection decision) against the scripted TLS
//! server of `https-server.rs` in this process, over a real TCP connection on
//! 127.0.0.1. The driver decides everything else at random: how the server's bytes
//! are cut into records and into TCP writes, how large each `recv` buffer is, the
//! order in which the server and the transfer act, readiness reports that are false
//! (`on_ready` without a ready socket), and when time jumps to the next deadline
//! (time is the driver's: the transfer is given `now`).
//!
//! Valid responses (every framing, every ending the owners' answer accepts) must give
//! exactly the response body and success in every schedule. Hostile variants must give
//! their defined error, the sink cut back as `Transfer::fail` defines (authenticated
//! bytes only), never a panic or a hang (a step budget).

use alloc::ffi::CString;
use alloc::format;
use alloc::rc::Rc;
use alloc::string::String;
use alloc::vec::Vec;
use core::mem::size_of;

use sloplibc::ffi;
use sloplibc::net::{self as c, Pollfd};
use sloptls::{TlsError, TrustAnchors};
use spam::fs::Fd;
use spam::http::{Error, Fetch, Limits, Transfer};
use spam::net::{self, Resolver};
use spam::url::Url;

use super::server::{certs, unhex, Ending, Script, ScriptServer, Stop};

/// A small deterministic generator (xorshift64*).
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        Rng(seed.max(1))
    }
    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 >> 12;
        self.0 ^= self.0 << 25;
        self.0 ^= self.0 >> 27;
        self.0.wrapping_mul(0x2545_f491_4f6c_dd1d)
    }
    pub fn below(&mut self, n: usize) -> usize {
        (self.next() % n.max(1) as u64) as usize
    }
    pub fn chance(&mut self, percent: usize) -> bool {
        self.below(100) < percent
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Framing {
    Length,
    Chunked,
    Close,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Kind {
    /// Success with exactly the body.
    Valid,
    /// A close-delimited body ended by a TCP close without close_notify.
    CloseDelimitedCut,
    /// The response cut short, then a TCP close without close_notify.
    CutThenClose,
    /// The response cut short, then close_notify (Content-Length or chunked).
    CutThenNotify,
    /// A record that fails authentication after the complete response.
    GarbageAfter,
    /// A response record that fails authentication.
    BadRecord,
    /// A fatal alert (internal_error) after the response.
    AlertAfter,
    /// 70 empty application data records (the client allows 64).
    TooManyEmpty,
    /// 17 NewSessionTickets (the client allows 16).
    TooManyTickets,
    /// The server stops inside the handshake.
    StallHandshake(Stop),
    /// The handshake completes; the request is never answered.
    StallResponse,
    /// A close-delimited body; the server neither closes nor sends close_notify.
    CloseDelimitedOpen,
    /// The URL names another host than the certificate.
    WrongHost,
    /// The server does not confirm ALPN "http/1.1" (D-117 T-3 as answered on
    /// 2026-12-11: refused in the handshake).
    NoAlpn,
}

const KINDS: &[Kind] = &[
    Kind::CloseDelimitedCut,
    Kind::CutThenClose,
    Kind::CutThenNotify,
    Kind::GarbageAfter,
    Kind::BadRecord,
    Kind::AlertAfter,
    Kind::TooManyEmpty,
    Kind::TooManyTickets,
    Kind::StallHandshake(Stop::BeforeServerHello),
    Kind::StallHandshake(Stop::AfterServerHello),
    Kind::StallHandshake(Stop::BeforeFinished),
    Kind::StallResponse,
    Kind::CloseDelimitedOpen,
    Kind::WrongHost,
    Kind::NoAlpn,
];

struct Case {
    kind: Kind,
    framing: Framing,
    body: Vec<u8>,
    script: Script,
    /// Known size and SHA-256 (else a bound only).
    known: bool,
    host: &'static str,
    /// The server writes everything it has in one `send` (fixed cases).
    whole: bool,
}

fn body(rng: &mut Rng) -> Vec<u8> {
    let n = match rng.below(10) {
        0 => 0,
        1..=3 => rng.below(64),
        4..=7 => rng.below(20_000),
        _ => 16_000 + rng.below(50_000),
    };
    let salt = rng.next() as u8;
    (0..n).map(|i| (i as u8).wrapping_mul(31) ^ salt ^ (i >> 9) as u8).collect()
}

fn chunked(rng: &mut Rng, data: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    let mut at = 0;
    while at < data.len() {
        let limit = if rng.chance(50) { 20 } else { 9000 };
        let n = (1 + rng.below(limit)).min(data.len() - at);
        out.extend_from_slice(format!("{:x}\r\n", n).as_bytes());
        out.extend_from_slice(&data[at..at + n]);
        out.extend_from_slice(b"\r\n");
        at += n;
    }
    out.extend_from_slice(if rng.chance(30) { b"0\r\nX-T: 1\r\n\r\n" } else { b"0\r\n\r\n" });
    out
}

fn gen_case(rng: &mut Rng, hostile: bool) -> Case {
    let kind = if hostile { KINDS[rng.below(KINDS.len())] } else { Kind::Valid };
    let mut framing = [Framing::Length, Framing::Chunked, Framing::Close][rng.below(3)];
    match kind {
        Kind::CloseDelimitedCut | Kind::CloseDelimitedOpen => framing = Framing::Close,
        Kind::CutThenNotify if framing == Framing::Close => framing = Framing::Length,
        _ => {}
    }
    let mut data = body(rng);
    if matches!(kind, Kind::CutThenClose | Kind::CutThenNotify | Kind::BadRecord) && data.len() < 10 {
        data.resize(10 + rng.below(5000), 0x41);
    }
    let response = match framing {
        Framing::Length => {
            let mut r = format!("HTTP/1.1 200 OK\r\nContent-Length: {}\r\n\r\n", data.len()).into_bytes();
            r.extend_from_slice(&data);
            r
        }
        Framing::Chunked => {
            let mut r = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n".to_vec();
            r.extend_from_slice(&chunked(rng, &data));
            r
        }
        Framing::Close => {
            let mut r = b"HTTP/1.0 200 OK\r\n\r\n".to_vec();
            r.extend_from_slice(&data);
            r
        }
    };
    let head = response.len() - data.len();
    let mut script = Script::new(response.clone());
    script.suite = if rng.chance(50) { sloptls::CipherSuite::ChaCha20Poly1305Sha256 } else { sloptls::CipherSuite::Aes128GcmSha256 };
    script.alpn = kind != Kind::NoAlpn;
    script.split_flight = rng.chance(50);
    script.tickets = rng.below(3);
    script.empty_records = if rng.chance(20) { rng.below(4) } else { 0 };
    let sizes = 1 + rng.below(4);
    script.records = (0..sizes)
        .map(|_| match rng.below(4) {
            0 => 1 + rng.below(3),
            1 => 1 + rng.below(200),
            2 => 1000 + rng.below(4000),
            _ => 16384 - rng.below(100),
        })
        .collect();
    // A valid case ends in any way the owners' answer accepts.
    script.ending = match framing {
        Framing::Close => [Ending::CloseNotify, Ending::CloseNotifyOpen][rng.below(2)],
        _ => [Ending::CloseNotify, Ending::CloseNotifyOpen, Ending::Close, Ending::Open][rng.below(4)],
    };
    let mut host = "test.example";
    match kind {
        Kind::Valid => {}
        Kind::CloseDelimitedCut => script.ending = Ending::Close,
        Kind::CloseDelimitedOpen => script.ending = Ending::Open,
        Kind::CutThenClose | Kind::CutThenNotify => {
            // Inside the head or the body, never the whole response.
            script.cut = Some(rng.below(response.len().max(1)).max(if rng.chance(70) { head } else { 0 }).min(response.len() - 1));
            script.ending = if kind == Kind::CutThenClose { Ending::Close } else { Ending::CloseNotify };
        }
        Kind::GarbageAfter => script.ending = Ending::Garbage,
        Kind::BadRecord => {
            script.records = alloc::vec![1 + rng.below(3000)];
            let records = response.len().div_ceil(script.records[0]);
            script.bad_record = Some(rng.below(records));
        }
        Kind::AlertAfter => script.ending = Ending::Alert(80),
        Kind::TooManyEmpty => script.empty_records = 70,
        Kind::TooManyTickets => script.tickets = 17,
        Kind::StallHandshake(stop) => script.stop = stop,
        Kind::StallResponse => script.stop = Stop::BeforeResponse,
        Kind::WrongHost => host = "other.example",
        Kind::NoAlpn => {}
    }
    Case { kind, framing, body: data, script, known: rng.chance(40), host, whole: false }
}

/// What a case must give: `Ok(())` for success with the body, else the error code
/// (`describe`) and the sink length after `Transfer::fail` (`None`: a prefix of the
/// body, checked as such).
fn expected(case: &Case, server: &ScriptServer) -> (Result<(), &'static str>, Option<usize>) {
    let response = &case.script.response;
    let head = response.windows(4).position(|w| w == b"\r\n\r\n").map_or(response.len(), |p| p + 4);
    let delivered_body = |n: usize| n.saturating_sub(head).min(case.body.len());
    match case.kind {
        Kind::Valid => (Ok(()), Some(case.body.len())),
        Kind::CloseDelimitedCut => (Err("tls-truncated"), Some(case.body.len())),
        Kind::CloseDelimitedOpen => (Err("idle-timeout"), Some(case.body.len())),
        Kind::CutThenClose => {
            let cut = case.script.cut.unwrap_or(0);
            let kept = if case.framing == Framing::Chunked { None } else { Some(delivered_body(cut)) };
            if cut < head {
                // Cut inside the head: nothing of the body arrived.
                (Err("tls-truncated"), Some(0))
            } else {
                (Err("tls-truncated"), kept)
            }
        }
        Kind::CutThenNotify => {
            let cut = case.script.cut.unwrap_or(0);
            if cut < head {
                let code = if cut == 0 { "protocol:NoResponse" } else { "protocol:Truncated" };
                return (Err(code), Some(0));
            }
            let kept = if case.framing == Framing::Chunked { None } else { Some(delivered_body(cut)) };
            (Err("protocol:Truncated"), kept)
        }
        Kind::GarbageAfter | Kind::BadRecord => (Err("tls:Fatal(BadRecordMac)"), Some(0)),
        Kind::AlertAfter => (Err("tls:PeerAlert(80)"), Some(0)),
        Kind::TooManyEmpty => (Err("tls:Fatal(TooManyEmptyRecords)"), Some(0)),
        Kind::TooManyTickets => (Err("tls:Fatal(TooManyPostHandshakeMessages)"), Some(0)),
        Kind::StallHandshake(_) => (Err("tls-handshake-timeout"), Some(0)),
        Kind::StallResponse => (Err("idle-timeout"), Some(0)),
        Kind::WrongHost => {
            let _ = server;
            (Err("tls-certificate:HostNameMismatch"), Some(0))
        }
        Kind::NoAlpn => (Err("tls:Fatal(NoApplicationProtocol)"), Some(0)),
    }
}

pub fn describe(error: &Error) -> String {
    match error {
        Error::Tls { error: TlsError::Certificate(e), .. } => format!("tls-certificate:{:?}", e.kind),
        Error::Tls { error: TlsError::Truncated, handshake: false } => String::from("tls-truncated"),
        Error::Tls { error, .. } => format!("tls:{:?}", error),
        Error::Protocol(p) => format!("protocol:{:?}", p),
        other => String::from(other.code()),
    }
}

// ------------------------------------------------------------------ sockets

fn listen_loopback() -> Result<(Fd, u16), String> {
    // SAFETY: plain integer arguments.
    let fd = unsafe { c::socket(c::AF_INET, c::SOCK_STREAM | c::SOCK_NONBLOCK | c::SOCK_CLOEXEC, 0) };
    if fd < 0 {
        return Err(format!("socket: errno {}", ffi::errno()));
    }
    let fd = Fd(fd);
    let mut sa = c::SockaddrIn { sin_family: c::AF_INET as u16, sin_port: 0, sin_addr: [127, 0, 0, 1], sin_zero: [0; 8] };
    let mut len = size_of::<c::SockaddrIn>() as u32;
    // SAFETY: `sa` is a complete sockaddr_in and its size is passed.
    if unsafe { c::bind(fd.0, (&sa as *const c::SockaddrIn).cast(), len) } != 0 {
        return Err(format!("bind: errno {}", ffi::errno()));
    }
    // SAFETY: plain integer arguments.
    if unsafe { c::listen(fd.0, 16) } != 0 {
        return Err(format!("listen: errno {}", ffi::errno()));
    }
    // SAFETY: `sa` and `len` are writable and `len` holds the size of `sa`.
    if unsafe { c::getsockname(fd.0, (&mut sa as *mut c::SockaddrIn).cast(), &mut len) } != 0 {
        return Err(format!("getsockname: errno {}", ffi::errno()));
    }
    Ok((fd, u16::from_be(sa.sin_port)))
}

fn accept(listener: &Fd) -> Option<Fd> {
    // SAFETY: a NULL address with a NULL length is allowed by accept4.
    let fd = unsafe { c::accept4(listener.0, core::ptr::null_mut(), core::ptr::null_mut(), c::SOCK_NONBLOCK | c::SOCK_CLOEXEC) };
    (fd >= 0).then_some(Fd(fd))
}

fn ready(fd: i32, events: i16) -> i16 {
    let mut p = [Pollfd { fd, events, revents: 0 }];
    // SAFETY: one initialised pollfd.
    unsafe { c::poll(p.as_mut_ptr(), 1, 0) };
    p[0].revents
}

/// Whether no descriptor becomes ready within three waits of 20 ms: bytes sent on
/// the loopback interface may reach the other socket a little later (softirq).
fn quiet(fd: i32, events: i16, conn: Option<&Fd>, listener: &Fd) -> bool {
    for _ in 0..3 {
        let mut p = [
            Pollfd { fd, events, revents: 0 },
            Pollfd { fd: conn.map_or(-1, |c| c.0), events: c::POLLIN, revents: 0 },
            Pollfd { fd: listener.0, events: c::POLLIN, revents: 0 },
        ];
        // SAFETY: three initialised pollfd structures.
        if unsafe { c::poll(p.as_mut_ptr(), 3, 20) } != 0 {
            return false;
        }
    }
    true
}

fn write_file(path: &str, data: &[u8], mode: u32) -> Result<(), String> {
    let p = CString::new(path).map_err(|_| String::from("path"))?;
    // SAFETY: a NUL-terminated path; the result is ignored (the file may not exist).
    unsafe { ffi::unlinkat(ffi::AT_FDCWD, p.as_ptr(), 0) };
    // SAFETY: a NUL-terminated path; the mode is passed for O_CREAT.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | ffi::O_EXCL | ffi::O_CLOEXEC, mode) };
    if fd < 0 {
        return Err(format!("{}: errno {}", path, ffi::errno()));
    }
    let fd = Fd(fd);
    sloplibc::io::write_all(fd.0, data).map_err(|e| format!("{}: errno {}", path, e.0))
}

fn sink_contents(fd: i32) -> Vec<u8> {
    let mut out = Vec::new();
    // SAFETY: plain integer arguments.
    unsafe { c::lseek(fd, 0, c::SEEK_SET) };
    let mut chunk = [0u8; 8192];
    loop {
        // SAFETY: `chunk` is writable for its length.
        let n = unsafe { ffi::read(fd, chunk.as_mut_ptr().cast(), chunk.len()) };
        if n <= 0 {
            break;
        }
        out.extend_from_slice(&chunk[..n as usize]);
    }
    out
}

// ------------------------------------------------------------------ one case

struct Outcome {
    result: Result<(), Error>,
    sink: Vec<u8>,
    steps: usize,
    false_wakeups: usize,
    early_data: bool,
    request_seen: bool,
    /// The transfer's steps (for a failure report).
    trace: Vec<String>,
}

fn run_case(rng: &mut Rng, case: &Case, listener: &Fd, port: u16, sink: i32, resolver: &mut Resolver, anchors: &Rc<TrustAnchors>) -> Result<(Outcome, ScriptServer), String> {
    // SAFETY: plain integer arguments.
    if unsafe { c::ftruncate(sink, 0) } != 0 || unsafe { c::lseek(sink, 0, c::SEEK_SET) } != 0 {
        return Err(String::from("sink reset"));
    }
    let url = Url::parse(&format!("https://{}:{}/f", case.host, port)).map_err(|e| format!("url: {}", e))?;
    let limits = Limits { connect_ms: 20_000, idle_ms: 20_000, total_ms: 60_000 };
    let expect = case.known.then(|| sloptls::crypto::sha256(&case.body));
    let max = if case.known { case.body.len() as u64 } else { 1 << 20 };
    let mut server = ScriptServer::new(case.script.clone());
    // A connection an earlier case left in the queue is closed unread.
    while accept(listener).is_some() {}
    let mut conn: Option<Fd> = None;
    let mut offset = 0u64;
    let clock = |offset: u64| net::now_ms().map(|t| t + offset).map_err(|e| format!("clock: errno {}", e));
    let fetch = Fetch {
        redirect_origins: None,
        url,
        sink,
        written: 0,
        max_size: max.max(1),
        expect: expect.filter(|_| !case.body.is_empty()),
        anchors: Some(anchors.clone()),
        refused: Vec::new(),
        deadline: None,
    };
    let start = Transfer::start(fetch, limits, resolver, clock(offset)?);
    let mut transfer = match start {
        Ok(t) => t,
        Err(e) => {
            return Ok((Outcome { result: Err(e), sink: sink_contents(sink), steps: 0, false_wakeups: 0, early_data: false, request_seen: false, trace: Vec::new() }, server));
        }
    };
    let mut buffer = alloc::vec![0u8; 65536];
    let mut steps = 0;
    let mut false_wakeups = 0;
    let mut trace: Vec<String> = Vec::new();
    let result = loop {
        steps += 1;
        if steps > 400_000 {
            return Err(format!("case {:?} {:?}: no end after 400,000 steps (a hang)", case.kind, case.framing));
        }
        // The server: accept, read what the client sent, send a piece, close.
        let mut server_busy = false;
        if conn.is_none() {
            conn = accept(listener);
            server_busy |= conn.is_some();
        }
        if let Some(fd) = conn.as_ref() {
            if rng.chance(60) {
                let mut chunk = [0u8; 4096];
                while let Ok(Some(n)) = net::recv(fd, &mut chunk) {
                    if n == 0 {
                        break;
                    }
                    server.input(&chunk[..n]);
                    server_busy = true;
                }
                if !server.out.is_empty() {
                    let size = if case.whole { usize::MAX } else { match rng.below(4) {
                        0 => 1 + rng.below(8),
                        1 => 1 + rng.below(1500),
                        2 => 1 + rng.below(20_000),
                        _ => usize::MAX,
                    } };
                    let n = size.min(server.out.len());
                    match net::send(fd, &server.out[..n]) {
                        Ok(sent) if sent > 0 => {
                            server.take(sent);
                            server_busy = true;
                        }
                        Ok(_) => {}
                        Err(_) => server.out.clear(),
                    }
                }
                if server.out.is_empty() && server.closed {
                    // Read what is left first, so the close is a FIN, not a reset.
                    let mut chunk = [0u8; 4096];
                    while let Ok(Some(n)) = net::recv(fd, &mut chunk) {
                        if n == 0 {
                            break;
                        }
                        server.input(&chunk[..n]);
                    }
                    conn = None;
                    server.closed = false;
                    server_busy = true;
                }
            }
        }
        // The transfer: a ready descriptor, sometimes a false report.
        let now = clock(offset)?;
        let Some((fd, events)) = transfer.interest() else {
            break Err(Error::Invalid("transfer without a descriptor"));
        };
        let revents = if events != 0 { ready(fd, events) } else { 0 };
        let before = trace.len();
        let step = if revents != 0 && rng.chance(70) {
            trace.push(format!("{} ready ev {} rev {}", steps, events, revents));
            let limit = if rng.chance(30) { 64 } else { 65534 };
            let size = 2 + rng.below(limit);
            Some(transfer.on_ready(revents, now, &mut buffer[..size], resolver))
        } else if events != 0 && rng.chance(3) {
            false_wakeups += 1;
            trace.push(format!("{} false ev {}", steps, events));
            Some(transfer.on_ready(events, now, &mut buffer[..4096], resolver))
        } else if revents == 0 && !server_busy && server.out.is_empty() && quiet(fd, events, conn.as_ref(), listener) {
            // Nothing can happen (also after waiting for bytes in flight on the
            // loopback interface): time jumps to the transfer's next deadline.
            let deadline = transfer.deadline();
            trace.push(format!("{} timer ev {} +{} ms server out {} taken {} req {}", steps, events, deadline.saturating_sub(now), server.out.len(), server.taken, server.request.len()));
            if deadline > now {
                offset += deadline - now;
            }
            Some(transfer.on_timer(clock(offset)?))
        } else {
            None
        };
        if trace.len() > before {
            let last = trace.len() - 1;
            trace[last].push_str(&format!(" -> {:?}", step.as_ref().map(|r| r.as_ref().map(|_| ()).map_err(describe))));
        }
        match step {
            Some(Ok(progress)) if progress.complete => break Ok(()),
            Some(Ok(_)) | None => {}
            Some(Err(e)) => break Err(e),
        }
    };
    let result = match result {
        Ok(()) => Ok(()),
        Err(e) => {
            transfer.fail(&e).map_err(|f| format!("fail: {:?}", f))?;
            Err(e)
        }
    };
    drop(transfer);
    // Let the server read the client's last records (close_notify, alerts).
    if let Some(fd) = conn.as_ref() {
        let mut chunk = [0u8; 4096];
        while let Ok(Some(n)) = net::recv(fd, &mut chunk) {
            if n == 0 {
                break;
            }
            server.input(&chunk[..n]);
        }
    }
    let early_data = server.early_data;
    let request_seen = !server.request.is_empty();
    Ok((Outcome { result, sink: sink_contents(sink), steps, false_wakeups, early_data, request_seen, trace }, server))
}

/// P2 of 2026-12-07: the connect limit (which covers the handshake) must hold when the
/// socket is reported ready, not only when the timer path runs: `download::run`
/// handles a ready descriptor before an expired deadline, so a server that keeps the
/// socket readable without finishing the handshake would otherwise outlive it. The
/// server accepts and stays silent; readiness is reported before and after the limit.
fn ready_after_connect_limit(listener: &Fd, port: u16, sink: i32, resolver: &mut Resolver, anchors: &Rc<TrustAnchors>) -> Result<(), String> {
    while accept(listener).is_some() {}
    let url = Url::parse(&format!("https://test.example:{}/f", port)).map_err(|e| format!("url: {}", e))?;
    let limits = Limits { connect_ms: 2_000, idle_ms: 20_000, total_ms: 60_000 };
    let start = net::now_ms().map_err(|e| format!("clock: errno {}", e))?;
    let fetch = Fetch {
        redirect_origins: None,
        url,
        sink,
        written: 0,
        max_size: 1 << 20,
        expect: None,
        anchors: Some(anchors.clone()),
        refused: Vec::new(),
        deadline: None,
    };
    let mut transfer = Transfer::start(fetch, limits, resolver, start)
        .map_err(|e| format!("ready after the connect limit: start: {}", describe(&e)))?;
    let mut conn = None;
    for _ in 0..100 {
        conn = accept(listener);
        if conn.is_some() {
            break;
        }
        let mut p = [Pollfd { fd: listener.0, events: c::POLLIN, revents: 0 }];
        // SAFETY: one initialised pollfd.
        unsafe { c::poll(p.as_mut_ptr(), 1, 20) };
    }
    if conn.is_none() {
        return Err(String::from("ready after the connect limit: no connection"));
    }
    let mut buffer = alloc::vec![0u8; 4096];
    let before = transfer.on_ready(c::POLLIN, start + 1_000, &mut buffer, resolver);
    let after = transfer.on_ready(c::POLLIN, start + 2_000, &mut buffer, resolver);
    match (before, after) {
        (Ok(_), Err(Error::HandshakeTimeout)) => Ok(()),
        (b, a) => Err(format!(
            "ready after the connect limit: before the limit {:?}, at the limit {:?} (expected tls-handshake-timeout)",
            b.map(|_| ()).map_err(|e| describe(&e)),
            a.map(|_| ()).map_err(|e| describe(&e))
        )),
    }
}

extern "C" {
    /// sloplibc's setsockopt(2) (sys/socket.h; not in the Rust bindings).
    fn setsockopt(fd: i32, level: i32, name: i32, value: *const core::ffi::c_void, len: u32) -> i32;
}

/// SO_LINGER and struct linger (socket(7)): a zero linger time makes close(2) send
/// a TCP reset.
const SO_LINGER: i32 = 13;
#[repr(C)]
struct Linger {
    onoff: i32,
    seconds: i32,
}

/// Owners' answer 145.b of 2026-12-11 (D-119): a server sends a fatal alert and
/// resets the connection while the client is still sending its request; the user
/// must see the server's alert, not the socket error. The handshake completes, the
/// server answers the client's Finished with internal_error and a reset (SO_LINGER
/// 0), and only once the reset has arrived does the transfer take its next step,
/// which writes the request: the write fails. Deterministic: the transfer writes the
/// request only in the step after the one that completed the handshake.
fn alert_reset_while_sending(listener: &Fd, port: u16, sink: i32, resolver: &mut Resolver, anchors: &Rc<TrustAnchors>) -> Result<(), String> {
    let what = "alert and reset while the request is sent";
    while accept(listener).is_some() {}
    let url = Url::parse(&format!("https://test.example:{}/f", port)).map_err(|e| format!("url: {}", e))?;
    let limits = Limits { connect_ms: 10_000, idle_ms: 10_000, total_ms: 60_000 };
    let start = net::now_ms().map_err(|e| format!("clock: errno {}", e))?;
    let fetch = Fetch {
        redirect_origins: None,
        url,
        sink,
        written: 0,
        max_size: 1 << 20,
        expect: None,
        anchors: Some(anchors.clone()),
        refused: Vec::new(),
        deadline: None,
    };
    let mut transfer = Transfer::start(fetch, limits, resolver, start).map_err(|e| format!("{}: start: {}", what, describe(&e)))?;
    let mut conn = None;
    for _ in 0..100 {
        conn = accept(listener);
        if conn.is_some() {
            break;
        }
        let mut p = [Pollfd { fd: listener.0, events: c::POLLIN, revents: 0 }];
        // SAFETY: one initialised pollfd.
        unsafe { c::poll(p.as_mut_ptr(), 1, 20) };
    }
    let conn = conn.ok_or_else(|| format!("{}: no connection", what))?;
    let mut script = Script::new(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n".to_vec());
    script.tickets = 0;
    script.alert_after_finished = Some(80);
    let mut server = ScriptServer::new(script);
    let mut buffer = alloc::vec![0u8; 4096];
    let mut chunk = alloc::vec![0u8; 16384];
    let mut steps = 0;
    while !server.finished {
        steps += 1;
        if steps > 2000 || server.broken.is_some() {
            return Err(format!("{}: the handshake did not complete ({:?})", what, server.broken));
        }
        if let Some((fd, events)) = transfer.interest() {
            let revents = ready(fd, events);
            if revents != 0 {
                let now = net::now_ms().map_err(|e| format!("clock: errno {}", e))?;
                transfer.on_ready(revents, now, &mut buffer, resolver).map_err(|e| format!("{}: handshake: {}", what, describe(&e)))?;
            }
        }
        while let Ok(Some(n)) = net::recv(&conn, &mut chunk) {
            if n == 0 {
                break;
            }
            server.input(&chunk[..n]);
        }
        if !server.finished && !server.out.is_empty() {
            let out = server.take(server.out.len());
            sloplibc::io::write_all(conn.0, &out).map_err(|e| format!("{}: server write: errno {}", what, e.0))?;
        }
        let mut p = [Pollfd { fd: conn.0, events: c::POLLIN, revents: 0 }];
        // SAFETY: one initialised pollfd.
        unsafe { c::poll(p.as_mut_ptr(), 1, 5) };
    }
    // The server's alert, then a reset.
    let out = server.take(server.out.len());
    sloplibc::io::write_all(conn.0, &out).map_err(|e| format!("{}: server write: errno {}", what, e.0))?;
    let linger = Linger { onoff: 1, seconds: 0 };
    // SAFETY: `linger` is a struct linger and its size is passed.
    if unsafe { setsockopt(conn.0, c::SOL_SOCKET, SO_LINGER, (&linger as *const Linger).cast(), size_of::<Linger>() as u32) } != 0 {
        return Err(format!("{}: SO_LINGER: errno {}", what, ffi::errno()));
    }
    drop(conn);
    let (fd, events) = transfer.interest().ok_or_else(|| format!("{}: no interest after the handshake", what))?;
    let mut reset = false;
    for _ in 0..200 {
        let mut p = [Pollfd { fd, events: c::POLLIN, revents: 0 }];
        // SAFETY: one initialised pollfd.
        unsafe { c::poll(p.as_mut_ptr(), 1, 10) };
        if p[0].revents & (c::POLLERR | c::POLLHUP) != 0 {
            reset = true;
            break;
        }
    }
    if !reset {
        return Err(format!("{}: the reset did not arrive", what));
    }
    let now = net::now_ms().map_err(|e| format!("clock: errno {}", e))?;
    let revents = ready(fd, events) | c::POLLOUT;
    let mut result = Ok(Default::default());
    for _ in 0..4 {
        result = transfer.on_ready(revents, now, &mut buffer, resolver);
        if result.is_err() {
            break;
        }
    }
    match result {
        Err(Error::Tls { error: TlsError::PeerAlert(80), handshake: false }) => Ok(()),
        other => Err(format!(
            "{}: {:?} (expected the server's alert, tls:PeerAlert(80))",
            what,
            other.map(|_| ()).map_err(|e| describe(&e))
        )),
    }
}

/// Runs `count` cases (half valid, half hostile) from `seed`. Returns the summary.
pub fn run(scratch: &str, count: u64, seed: u64) -> Result<String, String> {
    let hosts = format!("{}/hosts", scratch);
    write_file(&hosts, b"127.0.0.1 test.example\n127.0.0.1 other.example\n", 0o644)?;
    let sink_path = CString::new(format!("{}/sink", scratch)).map_err(|_| String::from("path"))?;
    // SAFETY: a NUL-terminated path; the mode is passed for O_CREAT.
    let sink = unsafe { ffi::openat(ffi::AT_FDCWD, sink_path.as_ptr(), ffi::O_RDWR | ffi::O_CREAT | ffi::O_CLOEXEC, 0o600u32) };
    if sink < 0 {
        return Err(format!("sink: errno {}", ffi::errno()));
    }
    let sink = Fd(sink);
    let (listener, port) = listen_loopback()?;
    let mut resolver = Resolver::new(Some(CString::new(hosts).map_err(|_| String::from("path"))?), None, 0);
    let anchors = Rc::new(TrustAnchors::from_der(&[&unhex(certs::CA)]).map_err(|_| String::from("anchors"))?);
    let mut rng = Rng::new(seed);
    // Fixed cases first. The server sends its whole response with the handshake
    // flight, before the request arrives, in one write, and keeps the connection
    // open: the response is already inside the TLS client when the request has
    // been sent, so the transfer must read it then (D-119) instead of waiting for
    // the socket, which stays silent.
    for (name, framing, ending) in [
        ("early response, Content-Length, close_notify, TCP open", Framing::Length, Ending::CloseNotifyOpen),
        ("early response, chunked, nothing more, TCP open", Framing::Chunked, Ending::Open),
        ("early response, close-delimited, close_notify, TCP open", Framing::Close, Ending::CloseNotifyOpen),
    ] {
        let mut case = gen_case(&mut rng, false);
        let data: Vec<u8> = (0..5000u32).map(|i| (i * 7) as u8).collect();
        let mut response = match framing {
            Framing::Length => format!("HTTP/1.1 200 OK\r\nContent-Length: {}\r\n\r\n", data.len()).into_bytes(),
            Framing::Chunked => format!("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n{:x}\r\n", data.len()).into_bytes(),
            Framing::Close => b"HTTP/1.0 200 OK\r\n\r\n".to_vec(),
        };
        response.extend_from_slice(&data);
        if framing == Framing::Chunked {
            response.extend_from_slice(b"\r\n0\r\n\r\n");
        }
        case.framing = framing;
        case.body = data;
        case.script.response = response;
        case.script.ending = ending;
        case.script.early_response = true;
        case.script.tickets = 0;
        case.script.empty_records = 0;
        case.whole = true;
        let (outcome, _) = run_case(&mut rng, &case, &listener, port, sink.0, &mut resolver, &anchors)?;
        let got = outcome.result.as_ref().map(|_| ()).map_err(describe);
        if got != Ok(()) || outcome.sink != case.body {
            return Err(format!("fixed case {}: result {:?}, sink {} bytes; last steps: {:?}", name, got, outcome.sink.len(),
                outcome.trace[outcome.trace.len().saturating_sub(8)..].to_vec()));
        }
    }
    ready_after_connect_limit(&listener, port, sink.0, &mut resolver, &anchors)?;
    alert_reset_while_sending(&listener, port, sink.0, &mut resolver, &anchors)?;
    let mut valid = 0;
    let mut by_kind: Vec<(Kind, usize)> = Vec::new();
    let mut endings: Vec<(Ending, usize)> = Vec::new();
    let mut steps = 0;
    let mut false_wakeups = 0;
    for i in 0..count {
        let case = gen_case(&mut rng, i % 2 == 1);
        let (outcome, server) = run_case(&mut rng, &case, &listener, port, sink.0, &mut resolver, &anchors)?;
        steps += outcome.steps;
        false_wakeups += outcome.false_wakeups;
        let (want, kept) = expected(&case, &server);
        let got = outcome.result.as_ref().map(|_| ()).map_err(describe);
        let fail = |what: String| {
            format!(
                "case {} (seed {:#x}): {:?} {:?} ending {:?} records {:?} cut {:?} bad {:?} alpn {} known {} body {}: {}",
                i, seed, case.kind, case.framing, case.script.ending, case.script.records, case.script.cut, case.script.bad_record,
                case.script.alpn, case.known, case.body.len(), what
            )
        };
        if got.as_ref().map(|_| ()).map_err(String::as_str) != want {
            return Err(fail(format!(
                "result {:?}, expected {:?} (server: request {} bytes, sent {}, unsent {}, alerts {:?}, broken {:?}; sink {} bytes; {} steps)",
                got, want, server.request.len(), server.taken, server.out.len(), server.alerts, server.broken, outcome.sink.len(), outcome.steps
            ) + &format!("; last steps: {:?}", outcome.trace[outcome.trace.len().saturating_sub(12)..].to_vec())));
        }
        match kept {
            Some(n) if outcome.sink != case.body[..n] => {
                return Err(fail(format!("sink holds {} bytes, expected the first {}", outcome.sink.len(), n)));
            }
            None if !case.body.starts_with(&outcome.sink) => return Err(fail(String::from("sink is not a prefix of the body"))),
            _ => {}
        }
        if outcome.early_data || server.broken.is_some() {
            return Err(fail(format!("server saw early data {} or a broken client record {:?}", outcome.early_data, server.broken)));
        }
        let handshake_done = !matches!(case.kind, Kind::StallHandshake(_) | Kind::WrongHost | Kind::NoAlpn);
        if outcome.request_seen != handshake_done {
            return Err(fail(format!("request seen {} although the handshake completed {}", outcome.request_seen, handshake_done)));
        }
        if case.kind == Kind::Valid {
            valid += 1;
            match endings.iter_mut().find(|(e, _)| *e == case.script.ending) {
                Some((_, n)) => *n += 1,
                None => endings.push((case.script.ending, 1)),
            }
        } else {
            match by_kind.iter_mut().find(|(k, _)| *k == case.kind) {
                Some((_, n)) => *n += 1,
                None => by_kind.push((case.kind, 1)),
            }
        }
    }
    if valid == 0 || by_kind.len() < KINDS.len() / 2 {
        return Err(format!("too few cases: {} valid, {} hostile kinds", valid, by_kind.len()));
    }
    Ok(format!(
        "{} cases (seed {:#x}): {} valid by ending {:?}; hostile {:?}; {} driver steps, {} false readiness reports",
        count, seed, valid, endings, by_kind, steps, false_wakeups
    ))
}
