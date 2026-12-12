//! Stage 8 #13 part 4 (D-117), fix round 1: every limit of docs/sloptls/README.md 10.4 at its
//! value (accepted) and one past it (refused, with the documented alert), where the
//! other suites did not already test both sides.
//!
//! Already tested elsewhere: a plaintext record of 2^14 + 1 bytes and a ciphertext of
//! 2^14 + 257 bytes (tls-cases.rs); 8 and 9 certificates (part 3's x509-cases.rs,
//! chain-8-with-anchor and chain-9-received); the AES-GCM record limit and the sequence
//! number on the sending side (sloptls-trace.rs, `limits`).

use alloc::vec::Vec;

use sloptls::alert::{AlertDescription as A, Reason, TlsError};
use sloptls::hooks::{Random, RandomFailure, TestVerify};
use sloptls::limits::{MAX_EMPTY_RECORDS, MAX_HANDSHAKE_MESSAGE, MAX_PENDING_OUTPUT, MAX_POST_HANDSHAKE_RUN, MAX_TICKETS};
use sloptls::record::{MAX_CIPHERTEXT, MAX_PLAINTEXT, MAX_RECORD};
use sloptls::{Client, Status};

use crate::support::Tally;
use crate::tls_cases::fails;
use crate::tls_server::proto::{self, content, kind};
use crate::tls_server::{self as ts, certs, plain, Options, Server};

fn ticket() -> Vec<u8> {
    proto::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0])
}

fn key_update(server: &mut Server) -> Vec<u8> {
    let rec = server.seal(content::HANDSHAKE, &proto::handshake(kind::KEY_UPDATE, &[0]));
    server.update_write();
    rec
}

fn data(server: &mut Server, client: &mut Client, d: &[u8]) -> bool {
    let rec = server.seal(content::APPLICATION_DATA, d);
    let ok = client.receive(&rec).is_ok();
    let mut b = [0u8; 64];
    ok && client.read(&mut b) == Ok(d.len())
}

fn post_handshake(t: &mut Tally) {
    // A run of post-handshake messages: 32 accepted, the 33rd refused.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 51) else { return t.check(false, "limits: connect") };
    let mut ok = true;
    for _ in 0..MAX_POST_HANDSHAKE_RUN {
        let rec = key_update(&mut server);
        ok &= client.receive(&rec).is_ok();
    }
    t.check(ok && client.status() == Status::Connected, &alloc::format!("{} KeyUpdates in a row accepted", MAX_POST_HANDSHAKE_RUN));
    let rec = key_update(&mut server);
    let _ = client.receive(&rec);
    fails(t, &alloc::format!("{} KeyUpdates in a row", MAX_POST_HANDSHAKE_RUN + 1), &client, &mut server, A::UnexpectedMessage);
    // Empty records do not end a run (before the fix they did).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 52) else { return };
    let mut ok = true;
    for i in 0..MAX_POST_HANDSHAKE_RUN {
        let rec = key_update(&mut server);
        ok &= client.receive(&rec).is_ok();
        if i % 4 == 3 {
            let rec = server.seal(content::APPLICATION_DATA, &[]);
            ok &= client.receive(&rec).is_ok();
        }
    }
    t.check(ok, "32 KeyUpdates with empty records in between accepted");
    let rec = key_update(&mut server);
    let _ = client.receive(&rec);
    fails(t, "the 33rd KeyUpdate after empty records", &client, &mut server, A::UnexpectedMessage);
    t.eq(client.error(), Some(TlsError::Fatal(Reason::TooManyPostHandshakeMessages)), "33rd KeyUpdate: reason");
    // Non-empty data ends a run.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 53) else { return };
    let mut ok = true;
    for _ in 0..3 {
        for _ in 0..MAX_POST_HANDSHAKE_RUN {
            let rec = key_update(&mut server);
            ok &= client.receive(&rec).is_ok();
        }
        ok &= data(&mut server, &mut client, b"d");
    }
    t.check(ok && client.status() == Status::Connected, "three runs of 32 KeyUpdates separated by data accepted");

    // Tickets: 16 per connection, whatever comes in between.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 54) else { return };
    let mut ok = true;
    for _ in 0..MAX_TICKETS {
        let rec = server.seal(content::HANDSHAKE, &ticket());
        ok &= client.receive(&rec).is_ok();
        ok &= data(&mut server, &mut client, b"d");
    }
    t.check(ok, &alloc::format!("{} tickets, each followed by data, accepted", MAX_TICKETS));
    let rec = server.seal(content::HANDSHAKE, &ticket());
    let _ = client.receive(&rec);
    fails(t, &alloc::format!("ticket {}", MAX_TICKETS + 1), &client, &mut server, A::UnexpectedMessage);
    // The review's case: 32,000 tickets in runs of 32 separated by empty records
    // (before the fix all were accepted).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 55) else { return };
    let mut accepted = 0;
    for i in 0..32_000 {
        let rec = server.seal(content::HANDSHAKE, &ticket());
        if client.receive(&rec).is_err() {
            break;
        }
        accepted += 1;
        if i % 32 == 31 {
            let rec = server.seal(content::APPLICATION_DATA, &[]);
            if client.receive(&rec).is_err() {
                break;
            }
        }
    }
    t.eq(accepted, MAX_TICKETS, "32,000 tickets in runs of 32 between empty records: refused after 16");
    // Empty records: 64 per connection.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 56) else { return };
    let mut ok = true;
    for i in 0..MAX_EMPTY_RECORDS {
        let rec = server.seal(content::APPLICATION_DATA, &[]);
        ok &= client.receive(&rec).is_ok();
        if i % 8 == 7 {
            ok &= data(&mut server, &mut client, b"d");
        }
    }
    t.check(ok, &alloc::format!("{} empty records accepted", MAX_EMPTY_RECORDS));
    let rec = server.seal(content::APPLICATION_DATA, &[]);
    let _ = client.receive(&rec);
    fails(t, &alloc::format!("empty record {}", MAX_EMPTY_RECORDS + 1), &client, &mut server, A::UnexpectedMessage);
    t.eq(client.error(), Some(TlsError::Fatal(Reason::TooManyEmptyRecords)), "empty record 65: reason");
}

fn accept_chain(_: &[&[u8]]) -> Result<(), sloptls::Error> {
    Ok(())
}

fn accept_signature(_: &[u8], _: u16, _: &[u8], _: &[u8]) -> Result<(), sloptls::ErrorKind> {
    Ok(())
}

/// A handshake whose Certificate message body has `size` bytes (8 entries; the
/// certificates' content is not checked: the test hooks replace the chain and
/// signature checks), delivered in records of 2^14 bytes.
fn big_certificate(size: usize) -> (Client, Server) {
    let verify = TestVerify { chain: accept_chain, signature: accept_signature };
    let mut client = Client::with_test_verify(ts::config("test.example", certs::CA, ts::NOW), &mut ts::FixedRandom::new(57), verify).unwrap_or_else(|_| panic!("client"));
    let hello = ts::handshake_from_records(client.output());
    let n = client.output().len();
    client.consume_output(n);
    // body = 1 + 3 + sum(3 + len + 2): seven certificates of 65,536 bytes, the eighth
    // takes the rest.
    let last = size - 4 - 7 * (3 + 65_536 + 2) - 5;
    let mut chain = alloc::vec![alloc::vec![0x30u8; 65_536]; 7];
    chain.push(alloc::vec![0x30u8; last]);
    let mut server = Server::new(Options { chain, ..Options::default() });
    server.client_hello(&hello);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    client.receive(&plain(content::HANDSHAKE, &sh)).ok();
    let flight = server.flight();
    assert!(flight[1].len() == 4 + size, "certificate size");
    let joined = flight.concat();
    for piece in joined.chunks(MAX_PLAINTEXT) {
        let rec = server.seal(content::HANDSHAKE, piece);
        if client.receive(&rec).is_err() {
            break;
        }
    }
    (client, server)
}

fn handshake_message(t: &mut Tally) {
    t.eq(MAX_HANDSHAKE_MESSAGE, 524_332, "handshake message limit: 1 + 3 + 8 * (3 + 65,536 + 2) bytes");
    let (client, _) = big_certificate(MAX_HANDSHAKE_MESSAGE);
    t.eq(client.status(), Status::Connected, "Certificate message of 524,332 bytes accepted (33 records)");
    let (client, mut server) = big_certificate(MAX_HANDSHAKE_MESSAGE + 1);
    fails(t, "Certificate message of 524,333 bytes", &client, &mut server, A::IllegalParameter);
    t.eq(client.error(), Some(TlsError::Fatal(Reason::MessageTooLarge)), "524,333 bytes: reason");
}

fn records(t: &mut Tally) {
    // A plaintext record of exactly 2^14 bytes: a HelloRetryRequest whose cookie fills it.
    let cookie = alloc::vec![0x5c; MAX_PLAINTEXT - 62];
    let (mut client, hello) = ts::client(58);
    let mut server = Server::new(Options { group: sloptls::NamedGroup::Secp256r1, cookie: Some(cookie.clone()), ..Options::default() });
    let hrr = server.client_hello(&hello).unwrap_or_default();
    t.eq(hrr.len(), MAX_PLAINTEXT, "HelloRetryRequest of 2^14 bytes");
    let _ = client.receive(&plain(content::HANDSHAKE, &hrr));
    let h2 = ts::Hello::parse(&ts::handshake_from_records(client.output()));
    t.check(client.status() == Status::Handshaking && h2.is_some_and(|h| h.ext(44).is_some_and(|c| c[2..] == cookie[..])), "plaintext record of 2^14 bytes accepted (cookie echoed)");

    // Inner plaintext: 2^14 + 1 bytes accepted, 2^14 + 2 refused (5.4).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 59) else { return };
    let full = alloc::vec![0x41u8; MAX_PLAINTEXT];
    let rec = server.seal(content::APPLICATION_DATA, &full);
    t.eq(client.receive(&rec), Ok(rec.len()), "inner plaintext of 2^14 + 1 bytes (2^14 data, type) accepted");
    let mut buf = alloc::vec![0u8; MAX_PLAINTEXT];
    t.eq(client.read(&mut buf), Ok(MAX_PLAINTEXT), "2^14 bytes delivered");
    let rec = server.write.as_mut().map(|w| w.seal_with(content::APPLICATION_DATA, &[0x41; 8192], 8192, proto::LEGACY_VERSION)).unwrap_or_default();
    t.eq(client.receive(&rec), Ok(rec.len()), "inner plaintext of 2^14 + 1 bytes with 8,192 bytes of padding accepted");
    t.eq(client.read(&mut buf), Ok(8192), "its 8,192 bytes delivered");
    let rec = server.write.as_mut().map(|w| w.seal_with(content::APPLICATION_DATA, &full, 1, proto::LEGACY_VERSION)).unwrap_or_default();
    let _ = client.receive(&rec);
    fails(t, "inner plaintext of 2^14 + 2 bytes", &client, &mut server, A::RecordOverflow);

    // Ciphertext: 2^14 + 256 bytes passes the length check (and fails authentication),
    // 2^14 + 257 is refused from its header (5.2).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 60) else { return };
    let mut rec = alloc::vec![23u8, 3, 3, (MAX_CIPHERTEXT >> 8) as u8, MAX_CIPHERTEXT as u8];
    rec.resize(5 + MAX_CIPHERTEXT, 0x11);
    let _ = client.receive(&rec);
    fails(t, "ciphertext of 2^14 + 256 bytes (reaches decryption)", &client, &mut server, A::BadRecordMac);
    let Some((mut client, mut server)) = ts::connect(Options::default(), 61) else { return };
    let _ = client.receive(&[23u8, 3, 3, ((MAX_CIPHERTEXT + 1) >> 8) as u8, (MAX_CIPHERTEXT + 1) as u8]);
    fails(t, "ciphertext of 2^14 + 257 bytes (refused from the header)", &client, &mut server, A::RecordOverflow);

    // The receiving sequence number (ChaCha20-Poly1305, whose only limit is the
    // sequence space): 2^64 - 2 is the last usable one.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 62) else { return };
    if let Some(r) = client.read_protection() {
        r.set_sequence(u64::MAX - 1);
    }
    if let Some(w) = server.write.as_mut() {
        w.seq = u64::MAX - 1;
    }
    let rec = server.seal(content::APPLICATION_DATA, b"last");
    t.eq(client.receive(&rec), Ok(rec.len()), "record at sequence 2^64 - 2 accepted");
    let mut b = [0u8; 8];
    t.eq(client.read(&mut b), Ok(4), "and delivered");
    let rec = server.seal(content::APPLICATION_DATA, b"more");
    t.eq(client.receive(&rec), Err(TlsError::Fatal(Reason::KeyExhausted)), "record at sequence 2^64 - 1 refused");
}

/// The maintainer's P2 (2026-12-07): the AES-128-GCM usage limit of 2^24 records per key
/// (RFC 8446 5.5, D-117 T-6) holds for received records too: sequence numbers 0 to
/// 2^24 - 1 are accepted, 2^24 is refused with internal_error (as on the sending
/// side); a server KeyUpdate before the limit starts the count again under the new
/// key. (ChaCha20-Poly1305's limit is the sequence space: `records` above.)
fn receive_limits(t: &mut Tally) {
    use sloptls::record::AES_GCM_RECORD_LIMIT as LIMIT;
    let aes = || Options { suite: sloptls::CipherSuite::Aes128GcmSha256, ..Options::default() };
    let at = |client: &mut Client, server: &mut Server, seq: u64| {
        if let Some(r) = client.read_protection() {
            r.set_sequence(seq);
        }
        if let Some(w) = server.write.as_mut() {
            w.seq = seq;
        }
    };
    let Some((mut client, mut server)) = ts::connect(aes(), 66) else { return t.check(false, "receive limits: connect") };
    at(&mut client, &mut server, LIMIT - 1);
    t.check(data(&mut server, &mut client, b"last"), "AES-128-GCM: received record 2^24 (sequence 2^24 - 1) accepted");
    let rec = server.seal(content::APPLICATION_DATA, b"one more");
    let _ = client.receive(&rec);
    fails(t, "AES-128-GCM: received record 2^24 + 1 (sequence 2^24)", &client, &mut server, A::InternalError);
    t.eq(client.error(), Some(TlsError::Fatal(Reason::KeyExhausted)), "AES-128-GCM: received record past the limit: reason");
    let mut b = [0u8; 16];
    t.eq(client.read(&mut b), Err(TlsError::Fatal(Reason::KeyExhausted)), "AES-128-GCM: nothing of it delivered");
    // A KeyUpdate before the limit: the next key counts from 0 and has the same limit.
    let Some((mut client, mut server)) = ts::connect(aes(), 67) else { return };
    at(&mut client, &mut server, LIMIT - 2);
    t.check(data(&mut server, &mut client, b"old key"), "AES-128-GCM: record at sequence 2^24 - 2 accepted");
    let rec = key_update(&mut server);
    t.eq(client.receive(&rec), Ok(rec.len()), "AES-128-GCM: KeyUpdate as the key's last record (sequence 2^24 - 1)");
    t.check(data(&mut server, &mut client, b"new key"), "AES-128-GCM: next key, record at sequence 0 accepted");
    t.eq(client.read_protection().map(|r| r.sequence()), Some(1), "AES-128-GCM: the read count started again at the new key");
    at(&mut client, &mut server, LIMIT - 1);
    t.check(data(&mut server, &mut client, b"last"), "AES-128-GCM: new key, sequence 2^24 - 1 accepted");
    let rec = server.seal(content::APPLICATION_DATA, b"one more");
    let _ = client.receive(&rec);
    fails(t, "AES-128-GCM: new key, sequence 2^24", &client, &mut server, A::InternalError);
}

fn buffers(t: &mut Tally) {
    // write takes data while less than MAX_PENDING_OUTPUT bytes wait.
    let Some((mut client, _)) = ts::connect(Options::default(), 63) else { return t.check(false, "buffers: connect") };
    let mut guard = 0;
    while client.write(b"x") == Ok(1) && guard < 100_000 {
        guard += 1;
    }
    let pending = client.output().len();
    t.check((MAX_PENDING_OUTPUT..MAX_PENDING_OUTPUT + 23).contains(&pending), &alloc::format!("write stops at {} pending bytes (limit {})", pending, MAX_PENDING_OUTPUT));
    client.consume_output(pending - MAX_PENDING_OUTPUT);
    t.eq(client.write(b"x"), Ok(0), "exactly MAX_PENDING_OUTPUT pending: nothing taken");
    client.consume_output(1);
    t.eq(client.write(b"x"), Ok(1), "one byte less: taken");
    // receive buffers MAX_RECORD bytes behind unread data.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 64) else { return };
    let mut stream = Vec::new();
    let first = server.seal(content::APPLICATION_DATA, &[1; 100]);
    stream.extend_from_slice(&first);
    for _ in 0..4 {
        stream.extend_from_slice(&server.seal(content::APPLICATION_DATA, &[2; 16384]));
    }
    t.eq(client.receive(&stream), Ok(first.len() + MAX_RECORD), "behind unread data: exactly MAX_RECORD more bytes taken");
}

/// A random source whose P-256 draws (the third and later) are all ones (above the
/// group order) `bad` times.
struct BadP256 {
    draws: usize,
    bad: usize,
    inner: ts::FixedRandom,
}

impl Random for BadP256 {
    fn fill(&mut self, out: &mut [u8]) -> Result<(), RandomFailure> {
        self.draws += 1;
        if self.draws >= 3 && self.draws < 3 + self.bad {
            out.fill(0xff);
            return Ok(());
        }
        self.inner.fill(out)
    }
}

struct Failing;

impl Random for Failing {
    fn fill(&mut self, _: &mut [u8]) -> Result<(), RandomFailure> {
        Err(RandomFailure)
    }
}

fn random(t: &mut Tally) {
    let new = |bad: usize| Client::with_random(ts::config("test.example", certs::CA, ts::NOW), &mut BadP256 { draws: 0, bad, inner: ts::FixedRandom::new(65) });
    t.check(new(7).is_ok(), "P-256 private key: 7 draws out of range, the 8th used");
    t.check(matches!(new(8), Err(TlsError::Random)), "8 draws out of range: TlsError::Random");
    t.check(matches!(Client::with_random(ts::config("test.example", certs::CA, ts::NOW), &mut Failing), Err(TlsError::Random)), "failing random source: TlsError::Random");
}

pub fn run(t: &mut Tally) {
    post_handshake(t);
    handshake_message(t);
    records(t);
    receive_limits(t);
    buffers(t);
    random(t);
}
