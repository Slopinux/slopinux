//! Unit tests of `spam::transport::TlsStream` over a fake socket (Stage 8 #13 part 5,
//! D-119): short reads and writes, would-block at every step, the end of the stream
//! at every byte, send errors, back-pressure, the order of handshake and request, and
//! the orderly close. The peer is the scripted server of `https-server.rs`.

use alloc::format;
use alloc::rc::Rc;
use alloc::string::String;
use alloc::vec::Vec;
use core::cell::RefCell;

use sloptls::{Alpn, Config, Reason, ServerName, TlsError, TrustAnchors, UnixTime};
use spam::transport::{Input, Socket, StreamError, TlsStream};

use super::server::{certs, unhex, Ending, Script, ScriptServer, Stop};
use super::Checks;

/// The request the tests send.
pub const REQUEST: &[u8] = b"GET /f HTTP/1.1\r\nHost: test.example\r\nConnection: close\r\n\r\n";

/// A response of `n` body bytes with Content-Length.
pub fn response(n: usize) -> Vec<u8> {
    let mut r = format!("HTTP/1.1 200 OK\r\nContent-Length: {}\r\n\r\n", n).into_bytes();
    r.extend((0..n).map(|i| (i * 7 + i / 251) as u8));
    r
}

pub fn anchors(der: &str) -> Rc<TrustAnchors> {
    let ca = unhex(der);
    Rc::new(TrustAnchors::from_der(&[&ca]).unwrap_or_else(|_| panic!("test anchors do not parse")))
}

pub fn config(host: &str) -> Config {
    Config {
        server_name: ServerName::parse(host.as_bytes()).unwrap_or_else(|_| panic!("host")),
        anchors: anchors(certs::CA),
        now: UnixTime(certs::NOT_BEFORE + 86_400),
    }
}

/// How the fake socket behaves.
#[derive(Clone, Copy)]
pub struct Behaviour {
    /// The most bytes one `recv`/`send` moves.
    pub recv_max: usize,
    pub send_max: usize,
    /// Calls (counted over both directions, from 0) that would block, as a bit mask
    /// over the call number modulo 64, and one extra call number.
    pub block_mask: u64,
    pub block_call: Option<usize>,
    /// Deliver only this many bytes of the server's output, then the end of stream.
    pub eof_after: Option<usize>,
    /// `send` fails with EPIPE from this send call on.
    pub send_error_at: Option<usize>,
}

impl Behaviour {
    pub const PLAIN: Behaviour =
        Behaviour { recv_max: usize::MAX, send_max: usize::MAX, block_mask: 0, block_call: None, eof_after: None, send_error_at: None };
}

pub struct Fake {
    pub server: Rc<RefCell<ScriptServer>>,
    pub b: Behaviour,
    pub calls: usize,
    pub sends: usize,
    pub delivered: usize,
}

impl Fake {
    fn blocks(&mut self) -> bool {
        let call = self.calls;
        self.calls += 1;
        self.b.block_call == Some(call) || self.b.block_mask & (1u64 << (call % 64)) != 0
    }
}

impl Socket for Fake {
    fn send(&mut self, bytes: &[u8]) -> Result<Option<usize>, i32> {
        if self.blocks() {
            return Ok(None);
        }
        let i = self.sends;
        self.sends += 1;
        if self.b.send_error_at.is_some_and(|at| i >= at) {
            return Err(32);
        }
        let n = bytes.len().min(self.b.send_max);
        self.server.borrow_mut().input(&bytes[..n]);
        Ok(Some(n))
    }

    fn recv(&mut self, buffer: &mut [u8]) -> Result<Option<usize>, i32> {
        if self.blocks() {
            return Ok(None);
        }
        let mut server = self.server.borrow_mut();
        let limit = self.b.eof_after.map_or(usize::MAX, |e| e.saturating_sub(self.delivered));
        if limit == 0 {
            return Ok(Some(0));
        }
        if server.out.is_empty() {
            return Ok(if server.closed { Some(0) } else { None });
        }
        let n = buffer.len().min(self.b.recv_max).min(limit);
        let data = server.take(n);
        buffer[..data.len()].copy_from_slice(&data);
        self.delivered += data.len();
        Ok(Some(data.len()))
    }
}

/// The result of one exchange.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Exchange {
    /// Whether the handshake completed.
    pub connected: bool,
    pub alpn: Option<Alpn>,
    /// The plaintext delivered.
    pub data: Vec<u8>,
    /// `None`: ended with close_notify; `Some(e)`: the error that ended it.
    pub end: Option<StreamError>,
    /// The loop stopped making progress with nothing to wait for (a stall).
    pub stalled: bool,
}

/// Runs a handshake, the request and the response over a fake socket, as the
/// transfer drives it (handshake steps, then write and flush, then fill and read).
/// `out_size`: the read buffer.
pub fn exchange(script: Script, b: Behaviour, out_size: usize) -> (Exchange, Rc<RefCell<ScriptServer>>) {
    let server = Rc::new(RefCell::new(ScriptServer::new(script)));
    let fake = Fake { server: server.clone(), b, calls: 0, sends: 0, delivered: 0 };
    let mut result = Exchange { connected: false, alpn: None, data: Vec::new(), end: None, stalled: false };
    let mut tls = match TlsStream::new(fake, config("test.example")) {
        Ok(t) => t,
        Err(e) => {
            result.end = Some(StreamError::Tls(e));
            return (result, server);
        }
    };
    let mut scratch = alloc::vec![0u8; 8192];
    let mut out = alloc::vec![0u8; out_size];
    // Every loop below makes progress or the socket would block; the fake blocks
    // only on calls the mask names, so 100,000 steps mean a stall.
    let mut steps = 0;
    let budget = 100_000;
    loop {
        steps += 1;
        if steps > budget {
            result.stalled = true;
            return (result, server);
        }
        match tls.handshake(&mut scratch) {
            Ok(true) => break,
            Ok(false) => {
                if !tls.wants_input() && !tls.wants_output() {
                    result.stalled = true;
                    return (result, server);
                }
            }
            Err(e) => {
                result.end = Some(e);
                return (result, server);
            }
        }
    }
    result.connected = true;
    result.alpn = tls.client().negotiated().map(|n| n.alpn);
    let mut sent = 0;
    while sent < REQUEST.len() || !matches!(tls.flush(), Ok(true)) {
        steps += 1;
        if steps > budget {
            result.stalled = true;
            return (result, server);
        }
        if sent < REQUEST.len() {
            match tls.flush().and_then(|_| tls.write(&REQUEST[sent..])) {
                Ok(n) => sent += n,
                Err(e) => {
                    result.end = Some(e);
                    return (result, server);
                }
            }
        }
    }
    loop {
        steps += 1;
        if steps > budget {
            result.stalled = true;
            return (result, server);
        }
        if let Err(e) = tls.fill(&mut scratch) {
            result.end = Some(e);
            return (result, server);
        }
        loop {
            match tls.read(&mut out) {
                Ok(Input::Data(n)) => result.data.extend_from_slice(&out[..n]),
                Ok(Input::Wait) => break,
                Ok(Input::End) => return (result, server),
                Err(e) => {
                    result.end = Some(e);
                    return (result, server);
                }
            }
        }
        if !tls.wants_input() && !tls.wants_output() {
            result.stalled = true;
            return (result, server);
        }
    }
}

pub(super) fn run(c: &mut Checks) {
    reference_cases(c);
    behaviour_cases(c);
    eof_cases(c);
    order_cases(c);
    close_cases(c);
    backpressure_cases(c);
    alert_send_failure_cases(c);
}

fn reference_cases(c: &mut Checks) {
    let body = response(40_000);
    let (r, server) = exchange(Script::new(body.clone()), Behaviour::PLAIN, 4096);
    c.check(r.connected && r.end.is_none() && r.data == body && !r.stalled, &format!("transport: reference exchange {:?}", (r.connected, r.end, r.data.len())));
    c.check(server.borrow().request == REQUEST, "transport: the server got the request");
    c.check(r.alpn == Some(Alpn::Confirmed(b"http/1.1".to_vec())), &format!("transport: ALPN confirmed {:?}", r.alpn));
    // D-117 T-3 as answered on 2026-12-11 (question 138.a): refused in the handshake.
    let mut script = Script::new(body.clone());
    script.alpn = false;
    let (r, server) = exchange(script, Behaviour::PLAIN, 4096);
    c.check(
        !r.connected && r.end == Some(StreamError::Tls(TlsError::Fatal(Reason::NoApplicationProtocol))) && r.data.is_empty(),
        &format!("transport: a server without ALPN is refused {:?}", (r.connected, r.end)),
    );
    c.check(
        server.borrow().request.is_empty() && server.borrow().alerts == [(2, 120)],
        &format!("transport: no request to a server without ALPN, no_application_protocol sent {:?}", server.borrow().alerts),
    );
    // Back-pressure: many small records arrive in one recv; 1-byte reads.
    let mut script = Script::new(response(3000));
    script.records = alloc::vec![1, 7, 300];
    script.empty_records = 5;
    script.tickets = 3;
    let (r, _) = exchange(script, Behaviour::PLAIN, 1);
    c.check(r.end.is_none() && r.data == response(3000), "transport: 1-byte reads of many small records with empty records and tickets");
}

/// Every behaviour must give exactly the reference result.
fn behaviour_cases(c: &mut Checks) {
    let body = response(20_000);
    let mut script = Script::new(body.clone());
    script.records = alloc::vec![5000, 1, 16384, 77];
    script.split_flight = true;
    let mut variants: Vec<(String, Behaviour)> = Vec::new();
    for max in [1usize, 2, 5, 17, 300, 4096] {
        variants.push((format!("recv {}", max), Behaviour { recv_max: max, ..Behaviour::PLAIN }));
        variants.push((format!("send {}", max), Behaviour { send_max: max, ..Behaviour::PLAIN }));
    }
    for mask in [0x5555_5555_5555_5555u64, 0xaaaa_aaaa_aaaa_aaaa, 0x3333_3333_3333_3333, 0x0f0f_0f0f_0f0f_0f0f] {
        variants.push((format!("block mask {:x}", mask), Behaviour { block_mask: mask, recv_max: 700, send_max: 50, ..Behaviour::PLAIN }));
    }
    let mut ok = 0;
    for (name, b) in &variants {
        let (r, _) = exchange(script.clone(), *b, 333);
        let good = r.end.is_none() && r.data == body && !r.stalled;
        c.check(good, &format!("transport: {} gives the reference ({:?}, {} bytes, stalled {})", name, r.end, r.data.len(), r.stalled));
        ok += usize::from(good);
    }
    // Would-block at every single call, in turn.
    let (reference, server) = exchange(script.clone(), Behaviour { recv_max: 1000, send_max: 40, ..Behaviour::PLAIN }, 333);
    let calls = {
        let s = server.borrow();
        s.taken / 1000 + 200
    };
    let mut same = 0;
    for call in 0..calls {
        let b = Behaviour { recv_max: 1000, send_max: 40, block_call: Some(call), ..Behaviour::PLAIN };
        let (r, _) = exchange(script.clone(), b, 333);
        same += usize::from(r == reference);
    }
    c.check(reference.end.is_none() && same == calls, &format!("transport: would-block at each of {} calls: {} identical", calls, same));
    // A send error at every send call is an I/O error, never a panic or a hang.
    let mut io = 0;
    for at in 0..12 {
        let (r, _) = exchange(script.clone(), Behaviour { send_max: 30, send_error_at: Some(at), ..Behaviour::PLAIN }, 333);
        io += usize::from(r.end == Some(StreamError::Io(32)) && !r.stalled);
    }
    c.check(io == 12, &format!("transport: EPIPE at each of 12 send calls gives Io(32): {}", io));
    let _ = ok;
}

/// The end of the stream after every number of bytes of the server's output.
fn eof_cases(c: &mut Checks) {
    let body = response(5000);
    for ending in [Ending::CloseNotify, Ending::Close] {
        let mut script = Script::new(body.clone());
        script.records = alloc::vec![700, 1, 2000];
        let (full, server) = exchange(script.clone(), Behaviour::PLAIN, 512);
        let total = server.borrow().taken;
        let expect_full = match ending {
            Ending::CloseNotify => None,
            _ => Some(StreamError::Tls(TlsError::Truncated)),
        };
        let _ = full;
        let mut script = script.clone();
        script.ending = ending;
        let (reference, server) = exchange(script.clone(), Behaviour { recv_max: 97, ..Behaviour::PLAIN }, 512);
        c.check(reference.data == body && reference.end == expect_full, &format!("transport: {:?} ending: {:?}", ending, reference.end));
        let server = server.borrow();
        let mut good = 0;
        let mut bad = Vec::new();
        let mut handshake_cuts = 0;
        for k in 0..=total {
            let (r, _) = exchange(script.clone(), Behaviour { recv_max: 97, eof_after: Some(k), ..Behaviour::PLAIN }, 512);
            let expected_data = &body[..server.authenticated_after(k)];
            let ok = if !r.connected {
                // Cut inside the handshake: the client saw the end without close_notify.
                handshake_cuts += 1;
                r.end == Some(StreamError::Tls(TlsError::Truncated)) && r.data.is_empty()
            } else if k >= total {
                r.data == body && r.end == expect_full
            } else {
                r.data == expected_data && r.end == Some(StreamError::Tls(TlsError::Truncated))
            };
            if ok && !r.stalled {
                good += 1;
            } else if bad.len() < 3 {
                bad.push((k, r.connected, r.data.len(), expected_data.len(), r.end));
            }
        }
        c.check(
            good == total + 1 && handshake_cuts > 0,
            &format!("transport: {:?}: end of stream after each of {} byte counts ({} cut the handshake): {} as expected; first wrong {:?}", ending, total + 1, handshake_cuts, good, bad),
        );
    }
}

/// The request is never written before the handshake is complete.
fn order_cases(c: &mut Checks) {
    for stop in [Stop::BeforeServerHello, Stop::AfterServerHello, Stop::BeforeFinished] {
        let mut script = Script::new(response(10));
        script.stop = stop;
        let server = Rc::new(RefCell::new(ScriptServer::new(script)));
        let fake = Fake { server: server.clone(), b: Behaviour::PLAIN, calls: 0, sends: 0, delivered: 0 };
        let Ok(mut tls) = TlsStream::new(fake, config("test.example")) else {
            c.check(false, "transport: stream starts");
            continue;
        };
        let mut scratch = alloc::vec![0u8; 4096];
        let mut connected = false;
        for _ in 0..50 {
            connected |= matches!(tls.handshake(&mut scratch), Ok(true));
        }
        let refused = tls.write(REQUEST) == Err(StreamError::Tls(TlsError::NotReady));
        drop(tls);
        let s = server.borrow();
        c.check(
            !connected && refused && s.request.is_empty() && !s.early_data && s.broken.is_none(),
            &format!("transport: {:?}: no request before the handshake (connected {}, refused {}, early {}, {:?})", stop, connected, refused, s.early_data, s.broken),
        );
        // Dropped during the handshake: user_canceled, then close_notify (RFC 8446 6.1).
        let expect: &[(u8, u8)] = &[(1, 90), (1, 0)];
        c.check(s.alerts == expect, &format!("transport: {:?}: dropped during the handshake sends user_canceled {:?}", stop, s.alerts));
    }
    // The wrong host name, an unknown CA: the handshake fails, nothing is sent after.
    for (host, anchor, what) in [("other.example", certs::CA, "host name"), ("test.example", certs::OTHER_CA, "unknown CA")] {
        let server = Rc::new(RefCell::new(ScriptServer::new(Script::new(response(10)))));
        let fake = Fake { server: server.clone(), b: Behaviour::PLAIN, calls: 0, sends: 0, delivered: 0 };
        let mut cfg = config(host);
        cfg.anchors = anchors(anchor);
        let Ok(mut tls) = TlsStream::new(fake, cfg) else {
            c.check(false, "transport: stream starts");
            continue;
        };
        let mut scratch = alloc::vec![0u8; 4096];
        let mut result = Ok(false);
        for _ in 0..50 {
            result = tls.handshake(&mut scratch);
            if result.is_err() {
                break;
            }
        }
        let refused = tls.write(REQUEST).is_err();
        drop(tls);
        let s = server.borrow();
        c.check(
            matches!(result, Err(StreamError::Tls(TlsError::Certificate(_)))) && refused && s.request.is_empty() && !s.early_data,
            &format!("transport: {}: handshake refused, no request ({:?})", what, result),
        );
    }
}

/// P2 of 2026-12-07: a certificate failure is kept when its alert cannot be sent.
/// The server's flight arrives; the client refuses the certificate and queues its
/// alert; sending that alert fails (EPIPE, as after a reset). The handshake must
/// report the certificate failure, not the socket error.
fn alert_send_failure_cases(c: &mut Checks) {
    for (host, anchor, what) in [("other.example", certs::CA, "wrong name"), ("test.example", certs::OTHER_CA, "unknown CA")] {
        let server = Rc::new(RefCell::new(ScriptServer::new(Script::new(response(10)))));
        // Send call 0 is the ClientHello; every later send fails.
        let b = Behaviour { send_error_at: Some(1), ..Behaviour::PLAIN };
        let fake = Fake { server: server.clone(), b, calls: 0, sends: 0, delivered: 0 };
        let mut cfg = config(host);
        cfg.anchors = anchors(anchor);
        let Ok(mut tls) = TlsStream::new(fake, cfg) else {
            c.check(false, "alert send failure: stream starts");
            continue;
        };
        let mut scratch = alloc::vec![0u8; 4096];
        let mut result = Ok(false);
        for _ in 0..50 {
            result = tls.handshake(&mut scratch);
            if result.is_err() {
                break;
            }
        }
        c.check(
            matches!(result, Err(StreamError::Tls(TlsError::Certificate(_)))),
            &format!("alert send failure ({}): the certificate failure is reported, not the socket error ({:?})", what, result),
        );
    }
}

/// Dropping a connected stream sends close_notify.
fn close_cases(c: &mut Checks) {
    let mut script = Script::new(response(10));
    script.ending = Ending::Open;
    let server = Rc::new(RefCell::new(ScriptServer::new(script)));
    let fake = Fake { server: server.clone(), b: Behaviour::PLAIN, calls: 0, sends: 0, delivered: 0 };
    let Ok(mut tls) = TlsStream::new(fake, config("test.example")) else {
        c.check(false, "transport: stream starts");
        return;
    };
    let mut scratch = alloc::vec![0u8; 4096];
    let mut connected = false;
    for _ in 0..50 {
        connected |= matches!(tls.handshake(&mut scratch), Ok(true));
    }
    let _ = tls.write(REQUEST);
    drop(tls);
    let s = server.borrow();
    c.check(connected && s.request == REQUEST && s.alerts == [(1, 0)], &format!("transport: drop after the handshake sends close_notify {:?}", s.alerts));
}

/// The transport's own buffer for bytes the TLS client refuses (D-119). The client
/// takes fewer bytes than offered only while decrypted data waits and its input
/// buffer (one record, 16,645 bytes) is full: so only with a `recv` larger than about
/// 16 KiB, which `download::run`'s 32 KiB buffer (16 KiB per `recv`) never gives, but
/// `Transfer::on_ready` accepts any buffer size. Here a 64 KiB `recv` brings several
/// full records at once while nothing is read: the rest must wait in the transport,
/// no further `recv` may happen until it is passed on, and every byte must arrive in
/// order.
fn backpressure_cases(c: &mut Checks) {
    let body = response(150_000);
    let mut script = Script::new(body.clone());
    script.records = alloc::vec![16384];
    script.ending = Ending::CloseNotifyOpen;
    script.tickets = 0;
    let server = Rc::new(RefCell::new(ScriptServer::new(script)));
    let fake = Fake { server: server.clone(), b: Behaviour::PLAIN, calls: 0, sends: 0, delivered: 0 };
    let Ok(mut tls) = TlsStream::new(fake, config("test.example")) else {
        c.check(false, "back-pressure: stream starts");
        return;
    };
    let mut scratch = alloc::vec![0u8; 65536];
    let mut connected = false;
    for _ in 0..50 {
        if matches!(tls.handshake(&mut scratch[..8192]), Ok(true)) {
            connected = true;
            break;
        }
    }
    let mut sent = 0;
    for _ in 0..50 {
        if sent < REQUEST.len() {
            sent += tls.write(&REQUEST[sent..]).unwrap_or(0);
        }
    }
    let flushed = matches!(tls.flush(), Ok(true));
    // The whole response is now queued at the server.
    let queued = server.borrow().out.len();
    let first = tls.fill(&mut scratch);
    let after_first = server.borrow().taken;
    let second = tls.fill(&mut scratch);
    let after_second = server.borrow().taken;
    let left = server.borrow().out.len();
    c.check(
        connected && flushed && sent == REQUEST.len() && queued > 65536 && first.is_ok() && second.is_ok(),
        &format!("back-pressure: setup (connected {}, queued {})", connected, queued),
    );
    // The second fill must not receive: refused bytes wait, and more are queued.
    c.check(
        after_first == after_second && left > 0,
        &format!("back-pressure: no recv while refused bytes wait (taken {} then {}, {} left at the server)", after_first, after_second, left),
    );
    let mut out = alloc::vec![0u8; 700];
    let mut data = Vec::new();
    let mut end = None;
    for _ in 0..10_000 {
        match tls.read(&mut out) {
            Ok(Input::Data(n)) => data.extend_from_slice(&out[..n]),
            Ok(Input::End) => {
                end = Some(Ok(()));
                break;
            }
            Ok(Input::Wait) => {
                if let Err(e) = tls.fill(&mut scratch) {
                    end = Some(Err(e));
                    break;
                }
            }
            Err(e) => {
                end = Some(Err(e));
                break;
            }
        }
    }
    c.check(
        data == body && end == Some(Ok(())),
        &format!("back-pressure: every byte in order, then close_notify ({} of {} bytes, end {:?})", data.len(), body.len(), end),
    );
}
