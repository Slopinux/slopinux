//! Stage 8 #13 part 4 (D-117): the sloptls TLS 1.3 client against the scripted server
//! of `tls-server.rs`. Successful handshakes (both suites, both groups, a
//! HelloRetryRequest, a CertificateRequest, application data, KeyUpdate, tickets,
//! close_notify) and every fatal path the client implements, each with the alert it
//! must send (RFC 8446 6.2) checked in its output.

use alloc::vec::Vec;

use sloptls::alert::{AlertDescription as A, Reason, TlsError};
use sloptls::codec::Writer;
use sloptls::suite::{CipherSuite, NamedGroup};
use sloptls::{Alpn, Client, Status};

use crate::support::{unhex, Tally};
use crate::tls_server::proto::{self, content, kind};
use crate::tls_server::{self as ts, certs, plain, Options, Server};

/// The alert the client queued last, decrypted with `read` if it is protected.
pub fn last_alert(client: &Client, server: &mut Server) -> Option<(u8, u8)> {
    let recs = ts::records(client.output());
    let (ty, body) = recs.last()?.clone();
    if ty == content::ALERT {
        return (body.len() == 2).then(|| (body[0], body[1]));
    }
    let opened = server.open_client(client.output())?;
    let (ty, body) = opened.last()?.clone();
    (ty == content::ALERT && body.len() == 2).then(|| (body[0], body[1]))
}

/// Checks that the client failed with `alert` and that its output ends with that alert
/// (fatal, or warning for close_notify), readable by the server.
pub fn fails(t: &mut Tally, what: &str, client: &Client, server: &mut Server, alert: A) {
    t.eq(client.status(), Status::Failed, &alloc::format!("{}: status", what));
    t.eq(client.error().and_then(|e| e.alert()), Some(alert), &alloc::format!("{}: alert", what));
    t.eq(client.alert_sent(), Some(alert), &alloc::format!("{}: alert_sent", what));
    let level = if alert == A::CloseNotify { 1 } else { 2 };
    t.eq(last_alert(client, server), Some((level, alert.code())), &alloc::format!("{}: alert on the wire", what));
}

/// A client and a server after the server read the first ClientHello (no retry).
pub fn begin_with(opts: Options, host: &str, anchor: &str, now: i64) -> (Client, Server) {
    let mut client = Client::with_random(ts::config(host, anchor, now), &mut ts::FixedRandom::new(3)).unwrap_or_else(|_| panic!("client"));
    let hello = ts::handshake_from_records(client.output());
    let n = client.output().len();
    client.consume_output(n);
    let mut server = Server::new(opts);
    server.client_hello(&hello);
    (client, server)
}

pub fn begin(opts: Options) -> (Client, Server) {
    begin_with(opts, "test.example", certs::CA, ts::NOW)
}

/// begin() and a correct ServerHello, fed to the client.
pub fn after_server_hello(opts: Options) -> (Client, Server) {
    let (mut client, mut server) = begin(opts);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    client.receive(&plain(content::HANDSHAKE, &sh)).ok();
    (client, server)
}

/// Feeds a ServerHello made by `make` (from the server's correct extensions) and
/// expects `alert`.
fn server_hello_case(t: &mut Tally, what: &str, alert: A, make: impl Fn(&Server) -> Vec<u8>) {
    let (mut client, mut server) = begin(Options::default());
    let sh = make(&server);
    let _ = client.receive(&plain(content::HANDSHAKE, &sh));
    fails(t, what, &client, &mut server, alert);
}

pub fn exts(list: &[(u16, &[u8])]) -> Vec<u8> {
    let mut out = Vec::new();
    let mut w = Writer::new(&mut out);
    for (ty, data) in list {
        ts::ext(&mut w, *ty, data);
    }
    out
}

/// The server's flight as messages (each in the transcript as built), changed by
/// `edit`, sent in one encrypted record; expects `alert`.
fn flight_case(t: &mut Tally, what: &str, opts: Options, alert: A, edit: impl Fn(&mut Vec<Vec<u8>>, &mut Server)) {
    let (mut client, mut server) = after_server_hello(opts);
    let mut flight = server.flight();
    edit(&mut flight, &mut server);
    let joined: Vec<u8> = flight.concat();
    let rec = server.seal(content::HANDSHAKE, &joined);
    let _ = client.receive(&rec);
    fails(t, what, &client, &mut server, alert);
}

/// The client and server after the server's whole flight (with a HelloRetryRequest
/// when the options ask for P-256) was fed to the client, whatever the client did.
fn through_flight(opts: Options, seed: u8) -> (Client, Server) {
    let (mut client, hello) = ts::client(seed);
    let mut server = Server::new(opts);
    if let Some(hrr) = server.client_hello(&hello) {
        let _ = client.receive(&plain(content::HANDSHAKE, &hrr));
        let hello2 = ts::handshake_from_records(client.output());
        let n = client.output().len();
        client.consume_output(n);
        assert!(server.client_hello(&hello2).is_none(), "second HelloRetryRequest");
    }
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    let _ = client.receive(&plain(content::HANDSHAKE, &sh));
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    let _ = client.receive(&rec);
    (client, server)
}

fn set_body(msg: &mut Vec<u8>, body: &[u8]) {
    let ty = msg[0];
    *msg = proto::handshake(ty, body);
}

fn successes(t: &mut Tally) {
    for suite in [CipherSuite::ChaCha20Poly1305Sha256, CipherSuite::Aes128GcmSha256] {
        for group in [NamedGroup::X25519, NamedGroup::Secp256r1] {
            let what = alloc::format!("handshake {} {}", suite.name(), group.name());
            let opts = Options { suite, group, ..Options::default() };
            let Some((mut client, mut server)) = ts::connect(opts, 5) else {
                t.check(false, &what);
                continue;
            };
            t.eq(client.status(), Status::Connected, &what);
            let n = client.negotiated();
            t.check(n.as_ref().is_some_and(|n| n.suite == suite && n.group == group && n.alpn == Alpn::Confirmed(b"http/1.1".to_vec())), &alloc::format!("{}: negotiated, http/1.1 confirmed", what));
            t.eq(n.map(|n| n.hello_retry), Some(group == NamedGroup::Secp256r1), &alloc::format!("{}: HelloRetryRequest only for P-256", what));
            // Application data both ways.
            t.eq(client.write(b"GET / HTTP/1.1\r\n\r\n"), Ok(18), &alloc::format!("{}: write", what));
            let out = client.output().to_vec();
            client.consume_output(out.len());
            t.eq(server.open_client(&out), Some(alloc::vec![(content::APPLICATION_DATA, b"GET / HTTP/1.1\r\n\r\n".to_vec())]), &alloc::format!("{}: server reads the request", what));
            let rec = server.seal(content::APPLICATION_DATA, b"HTTP/1.1 200 OK\r\n");
            t.eq(client.receive(&rec), Ok(rec.len()), &alloc::format!("{}: receive", what));
            let mut buf = [0u8; 64];
            t.eq(client.read(&mut buf).map(|n| buf[..n].to_vec()), Ok(b"HTTP/1.1 200 OK\r\n".to_vec()), &alloc::format!("{}: read", what));
        }
    }

    // A cookie in the HelloRetryRequest is echoed in the second ClientHello.
    let opts = Options { group: NamedGroup::Secp256r1, cookie: Some(alloc::vec![1, 2, 3, 4, 5]), ..Options::default() };
    let (mut client, hello) = ts::client(9);
    let mut server = Server::new(opts);
    let hrr = server.client_hello(&hello).unwrap_or_default();
    client.receive(&plain(content::HANDSHAKE, &hrr)).ok();
    let out = client.output().to_vec();
    t.eq(out.get(..3), Some(&[22u8, 3, 3][..]), "HelloRetryRequest: second ClientHello record version 0x0303");
    let hello2 = ts::handshake_from_records(&out);
    let (h1, h2) = (ts::Hello::parse(&hello), ts::Hello::parse(&hello2));
    t.check(h2.as_ref().is_some_and(|h| h.ext(44) == Some(&[0, 5, 1, 2, 3, 4, 5][..])), "HelloRetryRequest: cookie echoed");
    // 4.1.2: only key_share changes and cookie is added.
    if let (Some(h1), Some(h2)) = (h1, h2) {
        t.eq(&h1.random, &h2.random, "second ClientHello: same random");
        t.eq(&h1.suites, &h2.suites, "second ClientHello: same suites");
        let strip = |h: &ts::Hello| -> Vec<(u16, Vec<u8>)> { h.extensions.iter().filter(|e| e.0 != 51 && e.0 != 44).cloned().collect() };
        t.eq(strip(&h1), strip(&h2), "second ClientHello: other extensions unchanged");
        t.eq(h2.shares().iter().map(|s| s.0).collect::<Vec<_>>(), alloc::vec![0x0017], "second ClientHello: one P-256 share");
        t.eq(h2.shares().first().map(|s| s.1.len()), Some(65), "second ClientHello: uncompressed point");
    }

    // The first ClientHello (RFC 8446 4.1.2, 9.2; owners' decisions D-094 and D-117).
    let (_, hello) = ts::client(1);
    let h = ts::Hello::parse(&hello);
    t.check(h.is_some(), "ClientHello parses");
    if let Some(h) = h {
        t.eq(h.legacy_version, 0x0303, "ClientHello legacy_version");
        t.eq(h.session_id.len(), 0, "ClientHello: empty legacy_session_id (no middlebox mode, T-1)");
        t.eq(h.suites.clone(), alloc::vec![0x1303, 0x1301], "ClientHello cipher suites, ChaCha20 first");
        t.eq(h.compression.clone(), alloc::vec![0], "ClientHello compression");
        t.eq(h.ext(43), Some(&[2, 3, 4][..]), "ClientHello supported_versions = TLS 1.3 only");
        t.eq(h.ext(10), Some(&[0, 4, 0, 0x1d, 0, 0x17][..]), "ClientHello supported_groups");
        t.eq(h.shares().iter().map(|s| (s.0, s.1.len())).collect::<Vec<_>>(), alloc::vec![(0x1d, 32)], "ClientHello: one X25519 share (T-2)");
        t.eq(h.ext(0).map(|d| d.to_vec()), Some([&[0u8, 15, 0, 0, 12][..], b"test.example"].concat()), "ClientHello server_name");
        t.eq(h.ext(16).map(|d| d.to_vec()), Some([&[0u8, 9, 8][..], b"http/1.1"].concat()), "ClientHello ALPN http/1.1");
        t.eq(h.ext(13), Some(&[0, 12, 4, 3, 5, 3, 8, 4, 8, 5, 8, 6, 8, 7][..]), "ClientHello signature_algorithms");
        t.check(h.ext(50).is_some_and(|d| d.len() == 20), "ClientHello signature_algorithms_cert (9 schemes)");
        t.check(h.ext(41).is_none() && h.ext(45).is_none() && h.ext(42).is_none(), "ClientHello: no PSK, no early data");
        t.check(h.ext(21).is_none() && h.ext(28).is_none() && h.ext(49).is_none(), "ClientHello: no padding, record_size_limit, post_handshake_auth");
    }
    // An IP address host: no server_name (RFC 6066 3).
    let c = Client::with_random(ts::config("192.0.2.1", certs::CA, ts::NOW), &mut ts::FixedRandom::new(1));
    let h = c.ok().and_then(|c| ts::Hello::parse(&ts::handshake_from_records(c.output())));
    t.check(h.is_some_and(|h| h.ext(0).is_none()), "ClientHello for an IP address has no server_name");
    // The certificate's iPAddress entry matches an IP host; no server_name comes back.
    let (mut client, mut server) = begin_with(Options { sni_ack: false, ..Options::default() }, "192.0.2.1", certs::CA, ts::NOW);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    client.receive(&plain(content::HANDSHAKE, &sh)).ok();
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    client.receive(&rec).ok();
    t.eq(client.status(), Status::Connected, "handshake with an IP address host");

    // A CertificateRequest is answered with an empty Certificate and Finished.
    let opts = Options { request_certificate: true, ..Options::default() };
    t.check(ts::connect(opts, 4).is_some_and(|(c, _)| c.status() == Status::Connected), "CertificateRequest: empty Certificate, then Finished (server checks)");

    // D-117 T-3 (owners' answer 138.a of 2026-12-11, which replaces the answer of
    // 2026-12-07): a server that completes its flight without confirming the offered
    // "http/1.1" (no ALPN extension) is refused with no_application_protocol; nothing
    // can be written.
    for (what, opts) in [
        ("no ALPN reply", Options { alpn: None, ..Options::default() }),
        ("no ALPN reply, no server_name acknowledgement (empty EncryptedExtensions)", Options { alpn: None, sni_ack: false, ..Options::default() }),
        ("no ALPN reply, P-256 after HelloRetryRequest, CertificateRequest", Options { alpn: None, group: NamedGroup::Secp256r1, request_certificate: true, ..Options::default() }),
        ("no ALPN reply, AES-128-GCM", Options { alpn: None, suite: CipherSuite::Aes128GcmSha256, ..Options::default() }),
    ] {
        let (mut client, mut server) = through_flight(opts, 14);
        fails(t, what, &client, &mut server, A::NoApplicationProtocol);
        t.eq(client.error().map(|e| e.message()), Some("the server did not agree to http/1.1 (ALPN)"), &alloc::format!("{}: message", what));
        t.check(client.negotiated().is_none(), &alloc::format!("{}: nothing negotiated", what));
        t.check(client.write(b"GET / HTTP/1.1\r\n\r\n").is_err(), &alloc::format!("{}: write refused", what));
    }

    // Byte-by-byte delivery and coalesced delivery give the same result.
    re_fragmentation(t);
    post_handshake(t);
}

/// The same server bytes delivered in different chunks and records give the same
/// outcome and the same client output.
fn re_fragmentation(t: &mut Tally) {
    let run = |chunk: usize, split_records: bool| -> Option<(Status, Vec<u8>)> {
        let (mut client, mut server) = begin(Options::default());
        let sh = server.server_hello();
        server.accept_server_hello(&sh);
        let mut stream = Vec::new();
        if split_records {
            for piece in sh.chunks(7) {
                stream.extend_from_slice(&plain(content::HANDSHAKE, piece));
            }
        } else {
            stream.extend_from_slice(&plain(content::HANDSHAKE, &sh));
        }
        let flight = server.flight().concat();
        if split_records {
            for piece in flight.chunks(13) {
                stream.extend_from_slice(&server.seal(content::HANDSHAKE, piece));
            }
        } else {
            stream.extend_from_slice(&server.seal(content::HANDSHAKE, &flight));
        }
        for piece in stream.chunks(chunk) {
            let mut at = 0;
            while at < piece.len() {
                let k = client.receive(&piece[at..]).ok()?;
                if k == 0 {
                    return None;
                }
                at += k;
            }
        }
        Some((client.status(), client.output().to_vec()))
    };
    let reference = run(1 << 20, false);
    t.check(reference.as_ref().is_some_and(|r| r.0 == Status::Connected), "re-fragmentation: reference handshake");
    for chunk in [1, 2, 3, 5, 64, 1000] {
        t.eq(run(chunk, false), reference.clone(), &alloc::format!("re-fragmentation: reads of {} bytes", chunk));
    }
    // Records split differently change nothing either (the Finished record differs
    // only in that the server's records differ; the client's output is the same).
    t.eq(run(1 << 20, true), reference.clone(), "re-fragmentation: handshake messages split across records");
    t.eq(run(3, true), reference, "re-fragmentation: split records, 3-byte reads");
}

fn post_handshake(t: &mut Tally) {
    // Tickets are consumed and ignored; KeyUpdate with update_requested is answered.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 6) else {
        return t.check(false, "post-handshake: connect");
    };
    let nst = proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 30, 1, 2, 3, 4, 1, 9, 0, 3, 7, 7, 7, 0, 0]);
    let rec = server.seal(content::HANDSHAKE, &nst);
    t.eq(client.receive(&rec), Ok(rec.len()), "NewSessionTicket ignored");
    let ku = proto::handshake(kind::KEY_UPDATE, &[1]);
    let rec = server.seal(content::HANDSHAKE, &ku);
    t.eq(client.receive(&rec), Ok(rec.len()), "KeyUpdate(update_requested) accepted");
    // The server's next records use the next secret.
    server.update_write();
    let rec = server.seal(content::APPLICATION_DATA, b"after update");
    client.receive(&rec).ok();
    let mut buf = [0u8; 32];
    t.eq(client.read(&mut buf).map(|n| buf[..n].to_vec()), Ok(b"after update".to_vec()), "data under the server's updated key");
    // The client's KeyUpdate(update_not_requested) under the old key, then data under the new.
    client.write(b"x").ok();
    let out = client.output().to_vec();
    client.consume_output(out.len());
    let first = server.open_client(&ts::records(&out).first().map(|r| plain(23, &r.1)).unwrap_or_default());
    t.eq(first, Some(alloc::vec![(content::HANDSHAKE, proto::handshake(kind::KEY_UPDATE, &[0]))]), "client answers with KeyUpdate(update_not_requested)");
    server.update_read();
    let second = server.open_client(&ts::records(&out).get(1).map(|r| plain(23, &r.1)).unwrap_or_default());
    t.eq(second, Some(alloc::vec![(content::APPLICATION_DATA, b"x".to_vec())]), "client data under its updated key");

    // Large and tiny writes.
    let big: Vec<u8> = (0..100_000u32).map(|i| i as u8).collect();
    let mut sent = 0;
    let mut wire = Vec::new();
    while sent < big.len() {
        let n = match client.write(&big[sent..]) {
            Ok(n) => n,
            Err(e) => {
                t.check(false, &alloc::format!("100,000-byte write failed: {:?}", e));
                break;
            }
        };
        if n == 0 && client.output().is_empty() {
            t.check(false, "write blocks only with pending output");
            break;
        }
        sent += n;
        wire.extend_from_slice(client.output());
        let k = client.output().len();
        client.consume_output(k);
    }
    let opened = server.open_client(&wire).unwrap_or_default();
    t.eq(opened.len(), 7, "100,000 bytes in 7 records of at most 2^14");
    t.eq(opened.iter().flat_map(|r| r.1.iter().copied()).collect::<Vec<u8>>(), big, "100,000 bytes arrive intact");

    // The server's application data read in 1-byte steps.
    let rec = server.seal(content::APPLICATION_DATA, b"0123456789");
    client.receive(&rec).ok();
    let mut got = Vec::new();
    let mut b = [0u8; 1];
    while let Ok(1) = client.read(&mut b) {
        got.push(b[0]);
    }
    t.eq(got, b"0123456789".to_vec(), "1-byte reads");

    // Backpressure: with unread data, a second complete record is not taken.
    let r1 = server.seal(content::APPLICATION_DATA, &[1; 100]);
    let r2 = server.seal(content::APPLICATION_DATA, &[2; 100]);
    let both = [r1.clone(), r2.clone()].concat();
    let taken = client.receive(&both).unwrap_or(0);
    t.eq(taken, both.len(), "both records buffered (one decrypted, one waiting)");
    let mut buf = [0u8; 300];
    t.eq(client.read(&mut buf), Ok(100), "first record");
    t.eq(client.read(&mut buf), Ok(100), "second record after the first is read");

    // close_notify from the server: read side closed, later bytes ignored, writes refused.
    let rec = server.seal(content::ALERT, &[1, 0]);
    t.eq(client.receive(&rec), Ok(rec.len()), "close_notify");
    t.check(client.is_read_closed(), "read side closed");
    t.eq(client.receive(&[23, 3, 3, 0, 1, 0]), Ok(6), "bytes after close_notify ignored");
    t.eq(client.receive_eof(), Ok(()), "end of transport after close_notify is clean");
    t.eq(client.write(b"late"), Err(TlsError::NotReady), "no writes after the server closed (T-9)");
    client.close();
    let out = client.output().to_vec();
    t.eq(server.open_client(&out), Some(alloc::vec![(content::ALERT, alloc::vec![1, 0])]), "client close_notify");
}

fn hello_failures(t: &mut Tally) {
    let ok_exts = |s: &Server| s.server_hello_extensions();
    server_hello_case(t, "TLS 1.2 ServerHello", A::ProtocolVersion, |s| Server::hello_message(&[1; 32], &s.hello.session_id, 0xc02f, &[]));
    server_hello_case(t, "TLS 1.2 ServerHello without extensions", A::ProtocolVersion, |_| proto::handshake(kind::SERVER_HELLO, &[&[3u8, 3][..], &[1; 32], &[0, 0xc0, 0x2f, 0]].concat()));
    for (tail, what) in [(proto::DOWNGRADE_TLS12, "TLS 1.2 downgrade sentinel"), (proto::DOWNGRADE_TLS11, "TLS 1.1 downgrade sentinel")] {
        server_hello_case(t, what, A::IllegalParameter, move |s| {
            let mut random = [1u8; 32];
            random[24..].copy_from_slice(&tail);
            Server::hello_message(&random, &s.hello.session_id, 0xc02f, &exts(&[(0xff01, &[0])]))
        });
    }
    server_hello_case(t, "supported_versions TLS 1.2", A::IllegalParameter, |s| {
        let ks = &ok_exts(s)[6..];
        Server::hello_message(&[1; 32], &[], 0x1303, &[&exts(&[(43, &[3, 3])])[..], ks].concat())
    });
    server_hello_case(t, "supported_versions of 3 bytes", A::DecodeError, |s| {
        let ks = &ok_exts(s)[6..];
        Server::hello_message(&[1; 32], &[], 0x1303, &[&exts(&[(43, &[3, 4, 0])])[..], ks].concat())
    });
    server_hello_case(t, "session id echo differs", A::IllegalParameter, |s| Server::hello_message(&[1; 32], &[5; 32], 0x1303, &ok_exts(s)));
    server_hello_case(t, "cipher suite not offered", A::IllegalParameter, |s| Server::hello_message(&[1; 32], &[], 0x1302, &ok_exts(s)));
    server_hello_case(t, "compression method 1", A::IllegalParameter, |s| {
        let mut m = s.server_hello();
        let at = 4 + 2 + 32 + 1 + 2;
        m[at] = 1;
        m
    });
    server_hello_case(t, "key_share missing", A::MissingExtension, |_| Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4])])));
    server_hello_case(t, "key_share for a group without a client share", A::IllegalParameter, |_| {
        let mut ks = alloc::vec![0, 0x17, 0, 65, 4];
        ks.resize(4 + 65, 1);
        Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4]), (51, &ks)]))
    });
    server_hello_case(t, "key_share of 31 bytes", A::IllegalParameter, |_| {
        let mut ks = alloc::vec![0, 0x1d, 0, 31];
        ks.resize(4 + 31, 9);
        Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4]), (51, &ks)]))
    });
    server_hello_case(t, "X25519 share of order 1 (all-zero secret)", A::IllegalParameter, |_| {
        let mut ks = alloc::vec![0, 0x1d, 0, 32];
        ks.resize(4 + 32, 0);
        Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4]), (51, &ks)]))
    });
    server_hello_case(t, "pre_shared_key not offered", A::UnsupportedExtension, |s| Server::hello_message(&[1; 32], &[], 0x1303, &[&ok_exts(s)[..], &exts(&[(41, &[0, 0])])].concat()));
    server_hello_case(t, "server_name in ServerHello", A::IllegalParameter, |s| Server::hello_message(&[1; 32], &[], 0x1303, &[&ok_exts(s)[..], &exts(&[(0, &[])])].concat()));
    server_hello_case(t, "unknown extension in ServerHello", A::UnsupportedExtension, |s| Server::hello_message(&[1; 32], &[], 0x1303, &[&ok_exts(s)[..], &exts(&[(0x7777, &[])])].concat()));
    server_hello_case(t, "duplicate supported_versions", A::IllegalParameter, |s| Server::hello_message(&[1; 32], &[], 0x1303, &[&ok_exts(s)[..], &exts(&[(43, &[3, 4])])].concat()));
    server_hello_case(t, "ServerHello truncated", A::DecodeError, |s| {
        let m = s.server_hello();
        proto::handshake(kind::SERVER_HELLO, &m[4..m.len() - 3])
    });
    server_hello_case(t, "ServerHello with trailing byte", A::DecodeError, |s| {
        let m = s.server_hello();
        proto::handshake(kind::SERVER_HELLO, &[&m[4..], &[0][..]].concat())
    });
    server_hello_case(t, "EncryptedExtensions instead of ServerHello", A::UnexpectedMessage, |s| s.encrypted_extensions());
    server_hello_case(t, "ClientHello from the server", A::UnexpectedMessage, |_| proto::handshake(kind::CLIENT_HELLO, &[0; 40]));
    server_hello_case(t, "handshake message over the size limit", A::IllegalParameter, |_| alloc::vec![2, 0x7f, 0xff, 0xff]);

    // ServerHello and the next message in one record: the key change is not aligned.
    let (mut client, mut server) = begin(Options::default());
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    let _ = client.receive(&plain(content::HANDSHAKE, &[&sh[..], &server.encrypted_extensions()].concat()));
    let mut fresh = Server::new(Options::default());
    fails(t, "ServerHello not at the end of its record", &client, &mut fresh, A::UnexpectedMessage);

    // Record-level failures before the handshake keys.
    for (what, rec, alert) in [
        ("application data before the handshake keys", plain(content::APPLICATION_DATA, &[1, 2, 3]), A::UnexpectedMessage),
        ("unknown record type 25", plain(25, &[1]), A::UnexpectedMessage),
        ("plaintext record of 2^14 + 1 bytes", alloc::vec![22, 3, 3, 0x40, 0x01], A::RecordOverflow),
        ("empty handshake record", plain(content::HANDSHAKE, &[]), A::UnexpectedMessage),
        ("change_cipher_spec 0x02", plain(content::CHANGE_CIPHER_SPEC, &[2]), A::UnexpectedMessage),
        ("change_cipher_spec of 2 bytes", plain(content::CHANGE_CIPHER_SPEC, &[1, 1]), A::UnexpectedMessage),
        ("alert of 3 bytes", plain(content::ALERT, &[2, 40, 0]), A::DecodeError),
    ] {
        let (mut client, mut server) = begin(Options::default());
        let _ = client.receive(&rec);
        fails(t, what, &client, &mut server, alert);
    }
    // change_cipher_spec 0x01 is dropped (RFC 8446 5, D.4).
    let (mut client, mut server) = begin(Options::default());
    let ccs = plain(content::CHANGE_CIPHER_SPEC, &[1]);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    t.eq(client.receive(&[&ccs[..], &plain(content::HANDSHAKE, &sh), &ccs].concat()).map(|_| client.status()), Ok(Status::Handshaking), "change_cipher_spec before and after ServerHello dropped");
    // A CCS inside a fragmented handshake message is interleaving (5.1).
    let (mut client, mut server) = begin(Options::default());
    let sh = server.server_hello();
    let _ = client.receive(&[&plain(content::HANDSHAKE, &sh[..10])[..], &ccs, &plain(content::HANDSHAKE, &sh[10..])].concat());
    fails(t, "change_cipher_spec inside a fragmented ServerHello", &client, &mut server, A::UnexpectedMessage);
    // An alert from the server before ServerHello.
    let (mut client, _) = begin(Options::default());
    t.eq(client.receive(&plain(content::ALERT, &[2, 40])), Err(TlsError::PeerAlert(40)), "handshake_failure alert from the server");
    t.check(client.output().is_empty(), "no alert sent back after the server's alert");
    let (mut client, mut server) = begin(Options::default());
    let _ = client.receive(&plain(content::ALERT, &[1, 0]));
    fails(t, "close_notify during the handshake", &client, &mut server, A::CloseNotify);
    t.eq(client.error(), Some(TlsError::Fatal(Reason::ClosedDuringHandshake)), "close_notify during the handshake: reason");
    // A warning-level alert other than close_notify is still fatal (RFC 8446 6).
    let (mut client, _) = begin(Options::default());
    t.eq(client.receive(&plain(content::ALERT, &[1, 90])), Err(TlsError::PeerAlert(90)), "user_canceled (warning) is fatal");
    // Transport end before the handshake completes.
    let (mut client, _) = begin(Options::default());
    t.eq(client.receive_eof(), Err(TlsError::Truncated), "end of transport during the handshake");
    t.check(client.output().is_empty(), "no alert after the transport ended");
    t.eq(client.write(b"x"), Err(TlsError::Truncated), "write after a failure returns the failure");
}

fn hello_retry_failures(t: &mut Tally) {
    let hrr_with = |exts_: &[u8], suite: u16| -> Vec<u8> { Server::hello_message(&proto::HRR_RANDOM, &[], suite, exts_) };
    let cases: [(&str, A, Vec<u8>); 8] = [
        ("HelloRetryRequest for X25519 (already shared)", A::IllegalParameter, hrr_with(&exts(&[(43, &[3, 4]), (51, &[0, 0x1d])]), 0x1303)),
        ("HelloRetryRequest for secp384r1 (not offered)", A::IllegalParameter, hrr_with(&exts(&[(43, &[3, 4]), (51, &[0, 0x18])]), 0x1303)),
        ("HelloRetryRequest that changes nothing", A::IllegalParameter, hrr_with(&exts(&[(43, &[3, 4])]), 0x1303)),
        ("HelloRetryRequest with an empty cookie", A::DecodeError, hrr_with(&exts(&[(43, &[3, 4]), (44, &[0, 0])]), 0x1303)),
        ("HelloRetryRequest without supported_versions", A::MissingExtension, hrr_with(&exts(&[(51, &[0, 0x17])]), 0x1303)),
        ("HelloRetryRequest with a suite not offered", A::IllegalParameter, hrr_with(&exts(&[(43, &[3, 4]), (51, &[0, 0x17])]), 0x1302)),
        ("HelloRetryRequest with server_name", A::IllegalParameter, hrr_with(&exts(&[(43, &[3, 4]), (51, &[0, 0x17]), (0, &[])]), 0x1303)),
        ("HelloRetryRequest with an extension not offered", A::UnsupportedExtension, hrr_with(&exts(&[(43, &[3, 4]), (51, &[0, 0x17]), (0x7777, &[])]), 0x1303)),
    ];
    for (what, alert, hrr) in cases {
        let (mut client, mut server) = begin(Options::default());
        let _ = client.receive(&plain(content::HANDSHAKE, &hrr));
        fails(t, what, &client, &mut server, alert);
    }
    // A second HelloRetryRequest, and a ServerHello whose suite or group differs from
    // the HelloRetryRequest's.
    let retry = || -> (Client, Server) {
        let (mut client, hello) = ts::client(2);
        let mut server = Server::new(Options { group: NamedGroup::Secp256r1, ..Options::default() });
        let hrr = server.client_hello(&hello).unwrap_or_default();
        client.receive(&plain(content::HANDSHAKE, &hrr)).ok();
        let hello2 = ts::handshake_from_records(client.output());
        let n = client.output().len();
        client.consume_output(n);
        server.client_hello(&hello2);
        (client, server)
    };
    let (mut client, mut server) = retry();
    let hrr2 = Server::hello_message(&proto::HRR_RANDOM, &[], 0x1303, &exts(&[(43, &[3, 4]), (44, &[0, 1, 9])]));
    let _ = client.receive(&plain(content::HANDSHAKE, &hrr2));
    fails(t, "second HelloRetryRequest", &client, &mut server, A::UnexpectedMessage);
    let (mut client, mut server) = retry();
    let sh = Server::hello_message(&[1; 32], &[], 0x1301, &server.server_hello_extensions());
    let _ = client.receive(&plain(content::HANDSHAKE, &sh));
    fails(t, "ServerHello suite differs from the HelloRetryRequest", &client, &mut server, A::IllegalParameter);
    let (mut client, mut server) = retry();
    let mut ks = alloc::vec![0, 0x1d, 0, 32];
    ks.resize(36, 5);
    let sh = Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4]), (51, &ks)]));
    let _ = client.receive(&plain(content::HANDSHAKE, &sh));
    fails(t, "ServerHello group differs from the HelloRetryRequest", &client, &mut server, A::IllegalParameter);
    // A P-256 share that is not on the curve.
    let (mut client, mut server) = retry();
    let mut ks = alloc::vec![0, 0x17, 0, 65, 4];
    ks.resize(4 + 65, 1);
    let sh = Server::hello_message(&[1; 32], &[], 0x1303, &exts(&[(43, &[3, 4]), (51, &ks)]));
    let _ = client.receive(&plain(content::HANDSHAKE, &sh));
    fails(t, "P-256 share off the curve", &client, &mut server, A::IllegalParameter);
}

fn flight_failures(t: &mut Tally) {
    let d = Options::default;
    // EncryptedExtensions (4.3.1, RFC 7301, RFC 6066).
    let ee = |list: &[(u16, &[u8])]| -> Vec<u8> {
        let e = exts(list);
        proto::handshake(kind::ENCRYPTED_EXTENSIONS, &[&(e.len() as u16).to_be_bytes()[..], &e].concat())
    };
    let alpn = [&[0u8, 9, 8][..], b"http/1.1"].concat();
    let h2 = [&[0u8, 3, 2][..], b"h2"].concat();
    let two = [&[0u8, 12, 8][..], b"http/1.1", &[2], b"h2"].concat();
    for (what, alert, msg) in [
        ("ALPN protocol not offered", A::IllegalParameter, ee(&[(16, &h2)])),
        ("ALPN naming http/1.0 (not offered)", A::IllegalParameter, ee(&[(16, &[&[0u8, 9, 8][..], b"http/1.0"].concat())])),
        ("ALPN with two protocols", A::DecodeError, ee(&[(16, &two)])),
        ("ALPN with http/1.1 twice", A::DecodeError, ee(&[(16, &[&[0u8, 18, 8][..], b"http/1.1", &[8], b"http/1.1"].concat())])),
        ("ALPN with an empty name", A::DecodeError, ee(&[(16, &[0, 1, 0])])),
        ("ALPN with an empty list", A::DecodeError, ee(&[(16, &[0, 0])])),
        ("ALPN with no list", A::DecodeError, ee(&[(16, &[])])),
        ("ALPN list length too long", A::DecodeError, ee(&[(16, &[&[0u8, 10, 8][..], b"http/1.1"].concat())])),
        ("ALPN name length too long", A::DecodeError, ee(&[(16, &[&[0u8, 9, 9][..], b"http/1.1"].concat())])),
        ("ALPN with a trailing byte", A::DecodeError, ee(&[(16, &[&[0u8, 9, 8][..], b"http/1.1", &[0]].concat())])),
        ("server_name with data", A::DecodeError, ee(&[(16, &alpn), (0, &[0])])),
        ("key_share in EncryptedExtensions", A::IllegalParameter, ee(&[(16, &alpn), (51, &[0, 0x1d])])),
        ("max_fragment_length not offered", A::UnsupportedExtension, ee(&[(16, &alpn), (1, &[2])])),
        ("unknown extension in EncryptedExtensions", A::UnsupportedExtension, ee(&[(16, &alpn), (0x7777, &[])])),
        ("duplicate ALPN", A::IllegalParameter, ee(&[(16, &alpn), (16, &alpn)])),
        ("malformed supported_groups", A::DecodeError, ee(&[(16, &alpn), (10, &[0, 3, 0, 0x1d, 0])])),
        ("EncryptedExtensions with trailing byte", A::DecodeError, [&ee(&[(16, &alpn)])[..], &[0]].concat()),
    ] {
        let mut msg = msg;
        if what == "EncryptedExtensions with trailing byte" {
            msg[3] += 1;
        }
        flight_case(t, what, d(), alert, move |f, _| f[0] = msg.clone());
    }
    // Order: each message where another is expected.
    flight_case(t, "Certificate before EncryptedExtensions", d(), A::UnexpectedMessage, |f, _| f.swap(0, 1));
    flight_case(t, "CertificateVerify before Certificate", d(), A::UnexpectedMessage, |f, _| f.swap(1, 2));
    flight_case(t, "Finished before CertificateVerify", d(), A::UnexpectedMessage, |f, _| f.swap(2, 3));
    flight_case(t, "EncryptedExtensions twice", d(), A::UnexpectedMessage, |f, _| {
        let e = f[0].clone();
        f.insert(1, e);
    });
    flight_case(t, "no Certificate", d(), A::UnexpectedMessage, |f, _| {
        f.remove(1);
    });
    flight_case(t, "NewSessionTicket during the handshake", d(), A::UnexpectedMessage, |f, _| f.insert(1, proto::handshake(kind::NEW_SESSION_TICKET, &[0; 13])));
    flight_case(t, "KeyUpdate during the handshake", d(), A::UnexpectedMessage, |f, _| f.insert(1, proto::handshake(kind::KEY_UPDATE, &[0])));
    flight_case(t, "EndOfEarlyData from the server", d(), A::UnexpectedMessage, |f, _| f.insert(1, proto::handshake(kind::END_OF_EARLY_DATA, &[])));
    flight_case(t, "unknown handshake type", d(), A::UnexpectedMessage, |f, _| f.insert(1, proto::handshake(99, &[])));
    // CertificateRequest (4.3.2).
    let cr = |body: &[u8]| proto::handshake(kind::CERTIFICATE_REQUEST, body);
    flight_case(t, "CertificateRequest with a context", d(), A::IllegalParameter, move |f, _| f.insert(1, cr(&[1, 7, 0, 8, 0, 13, 0, 4, 0, 2, 8, 7])));
    flight_case(t, "CertificateRequest without signature_algorithms", d(), A::MissingExtension, move |f, _| f.insert(1, cr(&[0, 0, 4, 0x77, 0x77, 0, 0])));
    flight_case(t, "CertificateRequest with key_share", d(), A::IllegalParameter, move |f, _| f.insert(1, cr(&[0, 0, 14, 0, 13, 0, 4, 0, 2, 8, 7, 0, 51, 0, 2, 0, 0x1d])));
    flight_case(t, "CertificateRequest twice", Options { request_certificate: true, ..d() }, A::UnexpectedMessage, |f, _| {
        let c = f[1].clone();
        f.insert(2, c);
    });
    // Certificate (4.4.2, 4.4.2.4).
    flight_case(t, "Certificate with a context", d(), A::IllegalParameter, |f, _| {
        let mut body = f[1][4..].to_vec();
        body[0] = 1;
        body.insert(1, 9);
        set_body(&mut f[1], &body);
    });
    flight_case(t, "empty Certificate", d(), A::DecodeError, |f, _| set_body(&mut f[1], &[0, 0, 0, 0]));
    flight_case(t, "Certificate entry of zero bytes", d(), A::DecodeError, |f, _| set_body(&mut f[1], &[0, 0, 0, 5, 0, 0, 0, 0, 0]));
    flight_case(t, "Certificate with status_request not offered", d(), A::UnsupportedExtension, |f, _| {
        let mut body = f[1][4..].to_vec();
        let n = body.len();
        body[n - 2..].copy_from_slice(&[0, 4]);
        body.extend_from_slice(&[0, 5, 0, 0]);
        let list = body.len() - 4;
        body[1..4].copy_from_slice(&[(list >> 16) as u8, (list >> 8) as u8, list as u8]);
        set_body(&mut f[1], &body);
    });
    flight_case(t, "Certificate with trailing byte", d(), A::DecodeError, |f, _| {
        let mut body = f[1][4..].to_vec();
        body.push(0);
        set_body(&mut f[1], &body);
    });
    flight_case(t, "corrupted certificate", d(), A::BadCertificate, |f, _| {
        let n = f[1].len();
        f[1][n - 10] ^= 0x40;
    });
    flight_case(t, "nine certificates", d(), A::CertificateUnknown, |f, s| {
        s.opts.chain = alloc::vec![unhex(certs::LEAF); 9];
        f[1] = s.certificate();
    });
    // (The test CA and the leaf share their validity; the anchor is checked first, so
    // a time outside it is reported at the anchor.)
    let host_case = |t: &mut Tally, what: &str, host: &str, anchor: &str, now: i64, alert: A, at: sloptls::Position| {
        let opts = Options { sni_ack: !host.starts_with("192."), ..d() };
        let (mut client, mut server) = begin_with(opts, host, anchor, now);
        let sh = server.server_hello();
        server.accept_server_hello(&sh);
        client.receive(&plain(content::HANDSHAKE, &sh)).ok();
        let flight = server.flight().concat();
        let rec = server.seal(content::HANDSHAKE, &flight);
        let r = client.receive(&rec);
        fails(t, what, &client, &mut server, alert);
        if let Err(TlsError::Certificate(e)) = r {
            t.eq(e.position, at, &alloc::format!("{}: position", what));
        }
    };
    use sloptls::Position::{Anchor, Received};
    host_case(t, "wrong host name", "other.example", certs::CA, ts::NOW, A::BadCertificate, Received(0));
    host_case(t, "wrong IP address", "192.0.2.2", certs::CA, ts::NOW, A::BadCertificate, Received(0));
    host_case(t, "untrusted CA", "test.example", certs::OTHER_CA, ts::NOW, A::UnknownCa, Received(0));
    host_case(t, "expired certificate", "test.example", certs::CA, certs::NOT_AFTER + 1, A::CertificateExpired, Anchor);
    host_case(t, "certificate not yet valid", "test.example", certs::CA, certs::NOT_BEFORE - 1, A::CertificateExpired, Anchor);
    // CertificateVerify (4.4.3). The server's Finished is computed over the altered
    // CertificateVerify, so only the CertificateVerify check can catch these.
    let cv_case = |t: &mut Tally, what: &str, alert: A, want: Option<sloptls::ErrorKind>, edit: &dyn Fn(&mut Vec<u8>, &Server)| {
        let (mut client, mut server) = after_server_hello(d());
        let ee = server.encrypted_extensions();
        server.sent(&ee);
        let ct = server.certificate();
        server.sent(&ct);
        let mut cv = server.certificate_verify();
        edit(&mut cv, &server);
        server.sent(&cv);
        let fin = server.finished();
        let rec = server.seal(content::HANDSHAKE, &[ee, ct, cv, fin].concat());
        let r = client.receive(&rec);
        fails(t, what, &client, &mut server, alert);
        if let Some(kind) = want {
            t.check(matches!(r, Err(TlsError::Certificate(e)) if e.kind == kind), &alloc::format!("{}: reason", what));
        }
    };
    use sloptls::ErrorKind as K;
    cv_case(t, "CertificateVerify signature wrong", A::DecryptError, Some(K::BadHandshakeSignature), &|cv, _| {
        let n = cv.len();
        cv[n - 1] ^= 1;
    });
    cv_case(t, "CertificateVerify over another transcript", A::DecryptError, Some(K::BadHandshakeSignature), &|cv, s| {
        let mut other = Server::new(Options::default());
        other.transcript = s.transcript;
        other.transcript.update(b"x");
        *cv = other.certificate_verify();
    });
    cv_case(t, "CertificateVerify scheme not offered (rsa_pkcs1_sha256)", A::IllegalParameter, None, &|cv, _| cv[4..6].copy_from_slice(&[4, 1]));
    cv_case(t, "CertificateVerify scheme not for the key (ecdsa_secp256r1_sha256)", A::IllegalParameter, Some(K::SchemeNotAllowed), &|cv, _| cv[4..6].copy_from_slice(&[4, 3]));
    cv_case(t, "CertificateVerify truncated", A::DecodeError, None, &|cv, _| {
        let body = cv[4..cv.len() - 1].to_vec();
        set_body(cv, &body);
    });
    // Finished (4.4.4).
    flight_case(t, "Finished corrupted", d(), A::DecryptError, |f, _| f[3][10] ^= 0x80);
    flight_case(t, "Finished of 31 bytes", d(), A::DecodeError, |f, _| {
        let body = f[3][4..35].to_vec();
        set_body(&mut f[3], &body);
    });
    flight_case(t, "Finished over another transcript", d(), A::DecryptError, |f, s| {
        s.transcript.update(b"x");
        f[3] = s.finished();
    });
    flight_case(t, "Finished followed by data in its record", d(), A::UnexpectedMessage, |f, _| f.push(proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0])));
}

fn record_failures(t: &mut Tally) {
    let d = Options::default;
    type Make = fn(&mut Server, &[u8]) -> Vec<u8>;
    let cases: [(&str, A, Make); 8] = [
        ("plaintext handshake after ServerHello", A::UnexpectedMessage, |_, f| plain(content::HANDSHAKE, f)),
        ("plaintext alert after ServerHello", A::UnexpectedMessage, |_, _| plain(content::ALERT, &[2, 40])),
        ("record MAC wrong", A::BadRecordMac, |s, f| {
            let mut r = s.seal(content::HANDSHAKE, f);
            r[10] ^= 1;
            r
        }),
        ("protected change_cipher_spec", A::UnexpectedMessage, |s, _| s.seal(content::CHANGE_CIPHER_SPEC, &[1])),
        ("application data under the handshake key", A::UnexpectedMessage, |s, _| s.seal(content::APPLICATION_DATA, b"early")),
        ("empty protected handshake record", A::UnexpectedMessage, |s, _| s.seal(content::HANDSHAKE, &[])),
        ("unknown inner content type", A::UnexpectedMessage, |s, _| s.seal(26, &[1])),
        ("ciphertext of 2^14 + 257 bytes", A::RecordOverflow, |_, _| {
            let mut r = alloc::vec![23u8, 3, 3, 0x41, 0x01];
            r.resize(5 + 0x4101, 0);
            r
        }),
    ];
    for (what, alert, make) in cases {
        let (mut client, mut server) = after_server_hello(d());
        let flight = server.flight().concat();
        let rec = make(&mut server, &flight);
        let _ = client.receive(&rec);
        fails(t, what, &client, &mut server, alert);
    }
    // An alert inside a fragmented handshake message (5.1).
    let (mut client, mut server) = after_server_hello(d());
    let flight = server.flight().concat();
    let mut stream = server.seal(content::HANDSHAKE, &flight[..20]);
    stream.extend_from_slice(&server.seal(content::ALERT, &[2, 40]));
    let _ = client.receive(&stream);
    fails(t, "alert inside a fragmented handshake message", &client, &mut server, A::UnexpectedMessage);
    // A server alert under the handshake key.
    let (mut client, mut server) = after_server_hello(d());
    let rec = server.seal(content::ALERT, &[2, 51]);
    t.eq(client.receive(&rec), Err(TlsError::PeerAlert(51)), "decrypt_error alert from the server after ServerHello");
    // The stream ends inside a record.
    let (mut client, mut server) = after_server_hello(d());
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    client.receive(&rec[..rec.len() - 5]).ok();
    t.eq(client.receive_eof(), Err(TlsError::Truncated), "stream ends inside a record");
}

fn post_handshake_failures(t: &mut Tally) {
    let connected = || ts::connect(Options::default(), 8);
    let cases: [(&str, A, Vec<u8>); 7] = [
        ("KeyUpdate request_update 2", A::IllegalParameter, proto::handshake(kind::KEY_UPDATE, &[2])),
        ("KeyUpdate of 2 bytes", A::DecodeError, proto::handshake(kind::KEY_UPDATE, &[0, 0])),
        ("KeyUpdate not at the end of its record", A::UnexpectedMessage, [proto::handshake(kind::KEY_UPDATE, &[0]), proto::handshake(kind::KEY_UPDATE, &[0])].concat()),
        ("CertificateRequest after the handshake", A::UnexpectedMessage, proto::handshake(kind::CERTIFICATE_REQUEST, &[0, 0, 8, 0, 13, 0, 4, 0, 2, 8, 7])),
        ("NewSessionTicket with an empty ticket", A::DecodeError, proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0])),
        ("NewSessionTicket with key_share", A::IllegalParameter, proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 6, 0, 51, 0, 2, 0, 0x1d])),
        ("Finished after the handshake", A::UnexpectedMessage, proto::handshake(kind::FINISHED, &[0; 32])),
    ];
    for (what, alert, msg) in cases {
        let Some((mut client, mut server)) = connected() else { return t.check(false, what) };
        let rec = server.seal(content::HANDSHAKE, &msg);
        let _ = client.receive(&rec);
        fails(t, what, &client, &mut server, alert);
    }
    // The post-handshake limits (T-7) are tested at their boundaries in tls-limit-cases.rs.
    // End of transport without close_notify after the handshake (T-8).
    let Some((mut client, _)) = connected() else { return };
    t.eq(client.receive_eof(), Err(TlsError::Truncated), "end of transport without close_notify");
    // Writes before the handshake completes.
    let (mut client, _) = begin(Options::default());
    t.eq(client.write(b"x"), Err(TlsError::NotReady), "write during the handshake");
    t.eq(client.status(), Status::Handshaking, "a refused write does not fail the connection");
    // A fatal alert after the handshake; nothing is sent back.
    let Some((mut client, mut server)) = connected() else { return };
    let rec = server.seal(content::ALERT, &[2, 80]);
    t.eq(client.receive(&rec), Err(TlsError::PeerAlert(80)), "internal_error alert after the handshake");
    t.check(client.output().is_empty(), "nothing sent after the server's fatal alert");
    t.check(client.negotiated().is_none(), "no parameters after a failure");
}

/// Cases a review found untested (mutants m11, m12, m13 of fix round 1) and RFC 8446
/// 4.2.1's rule on legacy_version.
fn review_cases(t: &mut Tally) {
    // m11: change_cipher_spec after the server's Finished is unexpected_message (5).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 21) else { return t.check(false, "CCS after Finished: connect") };
    let _ = client.receive(&plain(content::CHANGE_CIPHER_SPEC, &[1]));
    fails(t, "change_cipher_spec after the handshake", &client, &mut server, A::UnexpectedMessage);
    let (mut client, mut server) = after_server_hello(Options::default());
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    let _ = client.receive(&[&rec[..], &plain(content::CHANGE_CIPHER_SPEC, &[1])].concat());
    t.eq(client.error(), Some(TlsError::Fatal(Reason::Unexpected("change_cipher_spec"))), "change_cipher_spec right after the server's Finished");
    // m12: application data inside a fragmented post-handshake message (5.1).
    for (what, msg) in [
        ("application data inside a fragmented NewSessionTicket", proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0])),
        ("application data inside a fragmented KeyUpdate", proto::handshake(kind::KEY_UPDATE, &[0])),
    ] {
        let Some((mut client, mut server)) = ts::connect(Options::default(), 22) else { return t.check(false, what) };
        let mut stream = server.seal(content::HANDSHAKE, &msg[..3]);
        stream.extend_from_slice(&server.seal(content::APPLICATION_DATA, b"data"));
        stream.extend_from_slice(&server.seal(content::HANDSHAKE, &msg[3..]));
        let _ = client.receive(&stream);
        fails(t, what, &client, &mut server, A::UnexpectedMessage);
        let mut b = [0u8; 8];
        t.eq(client.read(&mut b), Err(TlsError::Fatal(Reason::Unexpected("application data inside a handshake message"))), &alloc::format!("{}: nothing delivered", what));
    }
    // m13: the additional data is the received record header (5.2), whose
    // legacy_record_version is otherwise ignored (5.1).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 23) else { return t.check(false, "AAD: connect") };
    let rec = server.write.as_mut().map(|w| w.seal_with(content::APPLICATION_DATA, b"v0301", 0, 0x0301)).unwrap_or_default();
    t.eq(client.receive(&rec), Ok(rec.len()), "protected record with legacy_record_version 0x0301 (authenticated as received)");
    let mut b = [0u8; 8];
    t.eq(client.read(&mut b).map(|n| b[..n].to_vec()), Ok(b"v0301".to_vec()), "its data is delivered");
    let mut rec = server.seal(content::APPLICATION_DATA, b"x");
    rec[2] = 1;
    let _ = client.receive(&rec);
    fails(t, "record header changed after sealing (version 0x0301)", &client, &mut server, A::BadRecordMac);
    let Some((mut client, mut server)) = ts::connect(Options::default(), 24) else { return };
    let mut rec = server.seal(content::APPLICATION_DATA, b"x");
    rec[1] = 0;
    let _ = client.receive(&rec);
    fails(t, "record header changed after sealing (version 0x0003)", &client, &mut server, A::BadRecordMac);
    // A plaintext record's legacy_record_version is ignored too (5.1).
    let (mut client, mut server) = begin(Options::default());
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    let mut rec = plain(content::HANDSHAKE, &sh);
    rec[1..3].copy_from_slice(&[0x03, 0x01]);
    client.receive(&rec).ok();
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    client.receive(&rec).ok();
    t.eq(client.status(), Status::Connected, "ServerHello in a record with version 0x0301");
    // RFC 8446 4.2.1: with supported_versions present, legacy_version is ignored.
    for v in [0x0300u16, 0x0000, 0x0304, 0xffff] {
        let (mut client, mut server) = begin(Options::default());
        let mut sh = server.server_hello();
        sh[4..6].copy_from_slice(&v.to_be_bytes());
        server.accept_server_hello(&sh);
        client.receive(&plain(content::HANDSHAKE, &sh)).ok();
        let flight = server.flight().concat();
        let rec = server.seal(content::HANDSHAKE, &flight);
        client.receive(&rec).ok();
        t.eq(client.status(), Status::Connected, &alloc::format!("ServerHello legacy_version {:#06x} with supported_versions: ignored", v));
    }
    // Without supported_versions it decides: TLS 1.2 or older is refused.
    server_hello_case(t, "ServerHello legacy_version 0x0300 without supported_versions", A::ProtocolVersion, |s| {
        let mut m = Server::hello_message(&[1; 32], &s.hello.session_id, 0x1303, &[]);
        m[4..6].copy_from_slice(&[3, 0]);
        m
    });
}

pub fn run(t: &mut Tally) {
    successes(t);
    review_cases(t);
    hello_failures(t);
    hello_retry_failures(t);
    flight_failures(t);
    record_failures(t);
    post_handshake_failures(t);
    // server_name acknowledged although none was sent (IP host): not offered.
    let (mut client, mut server) = begin_with(Options::default(), "192.0.2.1", certs::CA, ts::NOW);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    client.receive(&plain(content::HANDSHAKE, &sh)).ok();
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    let _ = client.receive(&rec);
    fails(t, "server_name acknowledged for an IP host", &client, &mut server, A::UnsupportedExtension);
}
