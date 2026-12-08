//! Stage 8 #13 part 4 (D-117), fix round 1: the caller-facing behaviour of the client.
//!
//! - Memory: the output buffer stays under `MAX_OUTPUT_BUFFER` whatever the pattern of
//!   `consume_output` calls, and every other buffer under its stated bound; KeyUpdate
//!   requests that arrive while the client is silent are answered once.
//! - Order independence: the same server bytes give the same delivered plaintext and
//!   the same final outcome for every interleaving of `receive` chunk sizes, `read`
//!   sizes and the position of `receive_eof`; data authenticated before a failure or
//!   the end of the transport stays readable; nothing at or after a failure is read.
//! - `close()` during the handshake: user_canceled and close_notify, then nothing.
//! - `alert_sent()`: the alert actually queued, or none.

use alloc::vec::Vec;

use sloptls::alert::{AlertDescription as A, Reason, TlsError};
use sloptls::limits::{MAX_OUTPUT, MAX_OUTPUT_BUFFER};
use sloptls::record::MAX_RECORD;
use sloptls::{Client, Status};

use crate::support::Tally;
use crate::tls_cases::{after_server_hello, begin};
use crate::tls_server::proto::{self, content, kind};
use crate::tls_server::{self as ts, plain, Options, Server};

fn capacity(client: &Client, name: &str) -> usize {
    client.buffer_capacities().iter().find(|b| b.0 == name).map_or(usize::MAX, |b| b.1)
}

/// The stated bound of every buffer (docs/sloptls/README.md 10.4): output by MAX_OUTPUT_BUFFER;
/// received input below MAX_RECORD bytes waiting (a growing Vec at most doubles it);
/// decrypted data at most one record, or what the waiting input holds at the end of
/// the transport; the record scratch one ciphertext.
fn within_bounds(client: &Client) -> bool {
    capacity(client, "output") <= MAX_OUTPUT_BUFFER
        && capacity(client, "incoming") <= 2 * MAX_RECORD
        && capacity(client, "plaintext") <= 4 * MAX_RECORD
        && capacity(client, "record") <= 2 * MAX_RECORD
}

fn memory(t: &mut Tally) {
    // The review's pattern: write 16 KiB, report all but 100 bytes sent, 6,000 times
    // (before the fix the buffer grew by 16 KiB per round, to 98 MB).
    let Some((mut client, _)) = ts::connect(Options::default(), 31) else { return t.check(false, "memory: connect") };
    let data = [7u8; 16384];
    let mut bounded = true;
    let mut pending_ok = true;
    for _ in 0..6000 {
        let _ = client.write(&data);
        let n = client.output().len();
        client.consume_output(n.saturating_sub(100));
        bounded &= capacity(&client, "output") <= MAX_OUTPUT_BUFFER;
        pending_ok &= client.output().len() <= MAX_OUTPUT;
    }
    t.check(bounded, &alloc::format!("write 16 KiB, consume all but 100 bytes, 6,000 times: output buffer <= {} bytes (now {})", MAX_OUTPUT_BUFFER, capacity(&client, "output")));
    t.check(pending_ok, "pending output never above MAX_OUTPUT");
    // Other consume patterns: one byte at a time, nothing, everything but one byte.
    for (what, consume) in [("1 byte", 1usize), ("0 bytes", 0), ("all but 1 byte", usize::MAX)] {
        let Some((mut client, mut server)) = ts::connect(Options::default(), 32) else { return };
        let mut wire = Vec::new();
        let mut ok = true;
        let mut written = 0usize;
        for i in 0..3000u32 {
            if let Ok(n) = client.write(&i.to_be_bytes().repeat(512)) {
                written += n;
            }
            let pending = client.output().len();
            let k = if consume == usize::MAX { pending.saturating_sub(1) } else { consume.min(pending) };
            wire.extend_from_slice(&client.output()[..k]);
            client.consume_output(k);
            ok &= capacity(&client, "output") <= MAX_OUTPUT_BUFFER && client.output().len() <= MAX_OUTPUT;
        }
        wire.extend_from_slice(client.output());
        t.check(ok, &alloc::format!("consume {} per call: output within bounds", what));
        let total: usize = server.open_client(&wire).map_or(0, |r| r.iter().map(|x| x.1.len()).sum());
        t.eq(total, written, &alloc::format!("consume {} per call: every written byte arrives intact", what));
    }

    // The receiving side: unread data blocks decryption; input waits up to one record.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 33) else { return };
    let mut stream = Vec::new();
    for i in 0..40u8 {
        stream.extend_from_slice(&server.seal(content::APPLICATION_DATA, &[i; 16384]));
    }
    let mut at = 0;
    let mut got = 0usize;
    let mut ok = true;
    let mut buf = [0u8; 1000];
    while at < stream.len() {
        match client.receive(&stream[at..(at + 3000).min(stream.len())]) {
            Ok(k) => at += k,
            Err(_) => break,
        }
        ok &= within_bounds(&client);
        if let Ok(n) = client.read(&mut buf) {
            got += n;
        }
        ok &= within_bounds(&client);
    }
    while let Ok(n) = client.read(&mut buf) {
        if n == 0 {
            break;
        }
        got += n;
    }
    t.check(ok, "640 KiB received in 3,000-byte chunks with 1,000-byte reads: every buffer within its bound");
    t.eq(got, 40 * 16384, "640 KiB delivered");

    // Many KeyUpdate(update_requested) while the client neither reads nor writes: no
    // output; one KeyUpdate before the next data (RFC 8446 4.6.3). (Before the fix
    // each request queued its own answer.)
    let Some((mut client, mut server)) = ts::connect(Options::default(), 34) else { return };
    let mut silent = true;
    for i in 0..60 {
        let rec = server.seal(content::HANDSHAKE, &proto::handshake(kind::KEY_UPDATE, &[1]));
        server.update_write();
        silent &= client.receive(&rec).is_ok() && client.output().is_empty();
        if i % 20 == 19 {
            // Data in between keeps the run of post-handshake messages under its limit.
            let rec = server.seal(content::APPLICATION_DATA, b"d");
            silent &= client.receive(&rec).is_ok();
            let mut b = [0u8; 4];
            silent &= client.read(&mut b) == Ok(1) && client.output().is_empty();
        }
    }
    t.check(silent, "60 KeyUpdate(update_requested) while silent: nothing queued");
    t.eq(client.write(b"q"), Ok(1), "then a write");
    let out = client.output().to_vec();
    let recs = ts::records(&out);
    t.eq(recs.len(), 2, "one KeyUpdate and one data record");
    let first = server.open_client(&recs.first().map(|r| plain(23, &r.1)).unwrap_or_default());
    t.eq(first, Some(alloc::vec![(content::HANDSHAKE, proto::handshake(kind::KEY_UPDATE, &[0]))]), "the KeyUpdate is update_not_requested");
    server.update_read();
    let second = server.open_client(&recs.get(1).map(|r| plain(23, &r.1)).unwrap_or_default());
    t.eq(second, Some(alloc::vec![(content::APPLICATION_DATA, b"q".to_vec())]), "the data under the next key");
}

/// What the server sends after the handshake, for the order-independence test.
#[derive(Clone, Copy, Debug)]
enum Tail {
    /// close_notify, then bytes that must be ignored.
    CloseNotify,
    /// Nothing: the transport ends.
    Nothing,
    /// Half a record.
    Partial,
    /// A record whose tag is wrong, then a good one.
    BadRecord,
    /// A fatal alert, then a good record.
    FatalAlert,
    /// KeyUpdate(update_requested), data under the next key, close_notify.
    KeyUpdate,
}

/// The stream after the handshake and what the client must deliver and report.
fn stream(server: &mut Server, tail: Tail) -> (Vec<u8>, Vec<u8>, Result<(), TlsError>) {
    let mut s = Vec::new();
    let mut data = Vec::new();
    for (i, n) in [(1u8, 16384usize), (2, 5000), (3, 1), (4, 16384)] {
        let d: Vec<u8> = (0..n).map(|k| i.wrapping_mul(31).wrapping_add(k as u8)).collect();
        s.extend_from_slice(&server.seal(content::APPLICATION_DATA, &d));
        data.extend_from_slice(&d);
    }
    let result = match tail {
        Tail::CloseNotify => {
            s.extend_from_slice(&server.seal(content::ALERT, &[1, 0]));
            s.extend_from_slice(&[23, 3, 3, 0, 3, 1, 2, 3]);
            Ok(())
        }
        Tail::Nothing => Err(TlsError::Truncated),
        Tail::Partial => {
            let r = server.seal(content::APPLICATION_DATA, b"never delivered");
            s.extend_from_slice(&r[..r.len() / 2]);
            Err(TlsError::Truncated)
        }
        Tail::BadRecord => {
            let mut r = server.seal(content::APPLICATION_DATA, b"forged");
            let n = r.len();
            r[n - 1] ^= 1;
            s.extend_from_slice(&r);
            s.extend_from_slice(&server.seal(content::APPLICATION_DATA, b"after the failure"));
            Err(TlsError::Fatal(Reason::BadRecordMac))
        }
        Tail::FatalAlert => {
            s.extend_from_slice(&server.seal(content::ALERT, &[2, 80]));
            s.extend_from_slice(&server.seal(content::APPLICATION_DATA, b"after the alert"));
            Err(TlsError::PeerAlert(80))
        }
        Tail::KeyUpdate => {
            s.extend_from_slice(&server.seal(content::HANDSHAKE, &proto::handshake(kind::KEY_UPDATE, &[1])));
            server.update_write();
            s.extend_from_slice(&server.seal(content::APPLICATION_DATA, b"new key"));
            data.extend_from_slice(b"new key");
            s.extend_from_slice(&server.seal(content::ALERT, &[1, 0]));
            Ok(())
        }
    };
    (s, data, result)
}

/// The outcome of one interleaving: delivered bytes, the final read result after
/// everything was read, whether the server closed, the error, and the delivered count.
type Outcome = (Vec<u8>, Result<usize, TlsError>, bool, Option<TlsError>, u64);

/// `eof_at`: how many reads happen after all bytes were taken and before receive_eof
/// (usize::MAX: read everything first). `eager`: read after every receive call, not
/// only when receive is blocked.
pub fn interleave(client: &mut Client, s: &[u8], chunk: usize, read: usize, eof_at: usize, eager: bool) -> Outcome {
    let mut got = Vec::new();
    let mut buf = alloc::vec![0u8; read];
    let mut at = 0;
    let mut stuck = 0;
    while at < s.len() {
        let end = (at + chunk).min(s.len());
        let k = match client.receive(&s[at..end]) {
            Ok(k) => k,
            Err(_) => break,
        };
        at += k;
        if eager || k == 0 {
            if let Ok(n) = client.read(&mut buf) {
                got.extend_from_slice(&buf[..n]);
                stuck = if k == 0 && n == 0 { stuck + 1 } else { 0 };
            }
            if stuck > 2 {
                break;
            }
        }
    }
    let mut reads = 0;
    let mut eof_done = false;
    let last = loop {
        if reads == eof_at && !eof_done {
            let _ = client.receive_eof();
            eof_done = true;
        }
        let r = client.read(&mut buf);
        reads += 1;
        match r {
            Ok(0) if eof_done => break r,
            Ok(0) => {
                let _ = client.receive_eof();
                eof_done = true;
            }
            Ok(n) => got.extend_from_slice(&buf[..n]),
            Err(_) if eof_done => break r,
            Err(_) => {
                let _ = client.receive_eof();
                eof_done = true;
            }
        }
    };
    (got, last, client.is_read_closed(), client.error(), client.delivered())
}

fn order_independence(t: &mut Tally) {
    for tail in [Tail::CloseNotify, Tail::Nothing, Tail::Partial, Tail::BadRecord, Tail::FatalAlert, Tail::KeyUpdate] {
        let what = alloc::format!("order independence ({:?})", tail);
        let mut expected: Option<(Vec<u8>, Result<(), TlsError>)> = None;
        let mut reference: Option<Outcome> = None;
        let mut same = 0;
        let mut differ = Vec::new();
        for chunk in [1usize, 7, 100, 4096, 20000, 1 << 20] {
            for read in [1usize, 3, 1000, 16384, 65536] {
                for eof_at in [0usize, 1, 2, usize::MAX] {
                    for eager in [false, true] {
                        if chunk == 1 && read < 1000 && eof_at != 0 {
                            continue; // the slowest combinations add nothing new
                        }
                        let Some((mut client, mut server)) = ts::connect(Options::default(), 35) else { return t.check(false, &what) };
                        let (s, data, result) = stream(&mut server, tail);
                        expected.get_or_insert((data, result));
                        let outcome = interleave(&mut client, &s, chunk, read, eof_at, eager);
                        match &reference {
                            None => reference = Some(outcome),
                            Some(r) if *r == outcome => same += 1,
                            Some(_) => differ.push((chunk, read, eof_at, eager)),
                        }
                    }
                }
            }
        }
        t.check(differ.is_empty(), &alloc::format!("{}: {} interleavings agree; differing: {:?}", what, same + 1, differ.get(..differ.len().min(4))));
        if let (Some((data, result)), Some(r)) = (expected, reference) {
            t.eq(r.0.len(), data.len(), &alloc::format!("{}: bytes delivered", what));
            t.check(r.0 == data, &alloc::format!("{}: exactly the authenticated data, in order", what));
            t.eq(r.4, data.len() as u64, &alloc::format!("{}: delivered() counts it", what));
            match result {
                Ok(()) => t.check(r.1 == Ok(0) && r.2 && r.3.is_none(), &alloc::format!("{}: closed with close_notify", what)),
                Err(e) => t.check(r.1 == Err(e) && r.3 == Some(e), &alloc::format!("{}: final error {:?} (got {:?})", what, e, r.1)),
            }
        }
    }

    // The review's case: [application data][close_notify] in one segment, the end of
    // the transport reported before any read (before the fix: Truncated, data lost).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 36) else { return };
    let seg = [server.seal(content::APPLICATION_DATA, b"HTTP/1.1 200 OK\r\n"), server.seal(content::ALERT, &[1, 0])].concat();
    t.eq(client.receive(&seg), Ok(seg.len()), "data and close_notify in one segment");
    t.eq(client.receive_eof(), Ok(()), "end of transport before reading: close_notify was buffered, clean end");
    let mut b = [0u8; 64];
    t.eq(client.read(&mut b).map(|n| b[..n].to_vec()), Ok(b"HTTP/1.1 200 OK\r\n".to_vec()), "the data is still delivered");
    t.eq(client.read(&mut b), Ok(0), "then the end of the data");
    t.check(client.is_read_closed(), "and the server closed");
    // After a local failure (write past the key limit), unread data stays readable.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 37) else { return };
    let rec = server.seal(content::APPLICATION_DATA, b"unread");
    client.receive(&rec).ok();
    if let Some(w) = client.write_protection() {
        w.set_sequence(u64::MAX - 1);
    }
    t.eq(client.write(b"x"), Err(TlsError::Fatal(Reason::KeyExhausted)), "a local failure with data unread");
    t.eq(client.read(&mut b).map(|n| b[..n].to_vec()), Ok(b"unread".to_vec()), "the data received before it is delivered");
    t.eq(client.read(&mut b), Err(TlsError::Fatal(Reason::KeyExhausted)), "then the failure");
    // receive after receive_eof is refused without failing the connection.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 38) else { return };
    let rec = server.seal(content::ALERT, &[1, 0]);
    client.receive(&rec).ok();
    client.receive_eof().ok();
    t.eq(client.receive(&[1]), Err(TlsError::NotReady), "receive after receive_eof: NotReady");
    t.eq(client.status(), Status::Connected, "and the connection is not failed by it");
}

/// close() in every handshake state: user_canceled then close_notify (RFC 8446 6.1),
/// Failed with Canceled, nothing more sent, never Connected.
fn close_during_handshake(t: &mut Tally) {
    // The server's messages one per record, so that the client can be stopped after each.
    for (k, opts, state) in [
        (0usize, Options::default(), "waiting for ServerHello"),
        (1, Options::default(), "after ServerHello"),
        (2, Options::default(), "after EncryptedExtensions"),
        (3, Options { request_certificate: true, ..Options::default() }, "after CertificateRequest"),
        (3, Options::default(), "after Certificate"),
        (4, Options::default(), "after CertificateVerify"),
    ] {
        let what = alloc::format!("close() {}", state);
        let (mut client, mut server) = begin(opts);
        let sh = server.server_hello();
        server.accept_server_hello(&sh);
        let flight = server.flight();
        let mut records = alloc::vec![plain(content::HANDSHAKE, &sh)];
        for m in &flight {
            records.push(server.seal(content::HANDSHAKE, m));
        }
        for r in &records[..k] {
            client.receive(r).ok();
        }
        let before = client.output().len();
        client.close();
        t.eq(client.status(), Status::Failed, &alloc::format!("{}: status", what));
        t.eq(client.error(), Some(TlsError::Canceled), &alloc::format!("{}: error", what));
        t.eq(client.alert_sent(), Some(A::UserCanceled), &alloc::format!("{}: alert_sent", what));
        let out = client.output()[before..].to_vec();
        let alerts = if k == 0 { Some(ts::records(&out)) } else { server.open_client(&out) };
        t.eq(alerts, Some(alloc::vec![(content::ALERT, alloc::vec![1, 90]), (content::ALERT, alloc::vec![1, 0])]), &alloc::format!("{}: user_canceled, then close_notify", what));
        let n = client.output().len();
        let mut rest_ok = true;
        for r in &records[k..] {
            rest_ok &= client.receive(r) == Err(TlsError::Canceled);
        }
        t.check(rest_ok && client.output().len() == n && client.status() == Status::Failed, &alloc::format!("{}: the rest of the flight changes nothing, nothing more is sent", what));
        t.eq(client.write(b"x"), Err(TlsError::Canceled), &alloc::format!("{}: no writes", what));
    }
    // The review's case (before the fix: close_notify, then Finished, then Connected).
    let (mut client, mut server) = after_server_hello(Options::default());
    client.close();
    let flight = server.flight().concat();
    let rec = server.seal(content::HANDSHAKE, &flight);
    let _ = client.receive(&rec);
    t.check(client.status() != Status::Connected && ts::records(client.output()).len() == 2, "close() after ServerHello: no Finished, never Connected");
    // After a HelloRetryRequest (second ClientHello sent, no keys yet).
    let (mut client, hello) = ts::client(39);
    let mut server = Server::new(Options { group: sloptls::NamedGroup::Secp256r1, ..Options::default() });
    let hrr = server.client_hello(&hello).unwrap_or_default();
    client.receive(&plain(content::HANDSHAKE, &hrr)).ok();
    let n = client.output().len();
    client.close();
    t.eq(ts::records(&client.output()[n..]), alloc::vec![(content::ALERT, alloc::vec![1, 90]), (content::ALERT, alloc::vec![1, 0])], "close() after a HelloRetryRequest: plaintext user_canceled, close_notify");
    // close() after the handshake is the normal close_notify.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 40) else { return };
    client.close();
    t.eq(server.open_client(client.output()), Some(alloc::vec![(content::ALERT, alloc::vec![1, 0])]), "close() when connected: close_notify only");
    t.eq(client.status(), Status::Connected, "and the connection stays usable for reading");
    t.eq(client.alert_sent(), None, "no failure alert");
}

/// alert_sent() is the alert actually queued.
fn alert_sent(t: &mut Tally) {
    // After close(), a failure sends nothing (the review's case: it claimed one).
    let Some((mut client, mut server)) = ts::connect(Options::default(), 41) else { return };
    client.close();
    let n = client.output().len();
    let mut rec = server.seal(content::APPLICATION_DATA, b"x");
    rec[8] ^= 1;
    t.eq(client.receive(&rec), Err(TlsError::Fatal(Reason::BadRecordMac)), "bad record after close()");
    t.eq(client.error().and_then(|e| e.alert()), Some(A::BadRecordMac), "the failure calls for bad_record_mac");
    t.eq(client.alert_sent(), None, "but none was sent (close_notify went first)");
    t.eq(client.output().len(), n, "nothing queued");
    // A key that cannot seal another record: no alert.
    let Some((mut client, _)) = ts::connect(Options::default(), 42) else { return };
    if let Some(w) = client.write_protection() {
        w.set_sequence(u64::MAX);
    }
    t.eq(client.write(b"x"), Err(TlsError::Fatal(Reason::KeyExhausted)), "write with the sequence number at 2^64 - 1");
    t.eq(client.alert_sent(), None, "no alert could be sealed");
    t.check(client.output().is_empty(), "nothing queued");
    // At 2^64 - 2 the alert still fits.
    let Some((mut client, _)) = ts::connect(Options::default(), 43) else { return };
    if let Some(w) = client.write_protection() {
        w.set_sequence(u64::MAX - 1);
    }
    let _ = client.write(b"x");
    t.eq(client.alert_sent(), Some(A::InternalError), "at 2^64 - 2 the internal_error alert is sealed");
    // The server's alert and the end of the transport: none.
    let Some((mut client, mut server)) = ts::connect(Options::default(), 44) else { return };
    let rec = server.seal(content::ALERT, &[2, 40]);
    let _ = client.receive(&rec);
    t.eq(client.alert_sent(), None, "after the server's fatal alert: none");
    let Some((mut client, _)) = ts::connect(Options::default(), 45) else { return };
    let _ = client.receive_eof();
    t.eq(client.alert_sent(), None, "after the end of the transport: none");
}

/// The maintainer's P2 (2026-12-07): sealing a record must not leave plaintext in freed
/// storage. Shown with the test build's observation of `Protection::seal`: for every
/// starting capacity around the record size, the buffer already has room for the whole
/// record when the plaintext is copied into it, so it cannot grow (and so cannot move)
/// before the plaintext is encrypted in place; and on the failure path the span the
/// plaintext occupied is zero before it is truncated away. This holds whatever the
/// allocator does (sloplibc's realloc often grows in place, so watching the pointer
/// would prove less). Not shown (cannot be from inside the program): what the
/// allocator does with memory freed before the plaintext was copied (it held only
/// ciphertext), and copies the compiler makes in registers or on the stack.
fn record_storage(t: &mut Tally) {
    use sloptls::crypto::{Aead, Secret};
    use sloptls::record::Protection;
    let secret = Secret::from_slice(&[0x42; 32]);
    for aead in [Aead::ChaCha20Poly1305, Aead::Aes128Gcm] {
        let Ok(mut p) = Protection::new(aead, &secret) else { return t.check(false, "record storage: key") };
        let mut moved = Vec::new();
        for len in [1usize, 100, 16_384] {
            let content = alloc::vec![0xabu8; len];
            for capacity in (0..8).chain(len..len + 30) {
                let mut out = Vec::with_capacity(capacity);
                out.extend_from_slice(&[7u8; 3][..capacity.min(3)]);
                if p.seal(23, &content, &mut out).is_err() || p.grew_with_plaintext() {
                    moved.push((len, capacity));
                }
            }
        }
        t.check(moved.is_empty(), &alloc::format!("{:?}: no record's plaintext sat in a buffer that still had to grow (length, starting capacity: {:?})", aead, moved.get(..moved.len().min(4))));
        // The failure path: the plaintext span is zero before the truncation.
        let content = [0xabu8; 100];
        let mut out = Vec::with_capacity(1000);
        out.extend_from_slice(b"ciphertext before");
        let before = out.clone();
        p.fail_next_seal();
        t.eq(p.seal(23, &content, &mut out), Err(sloptls::record::RecordError::Crypto), &alloc::format!("{:?}: forced seal failure", aead));
        t.eq(&out, &before, &alloc::format!("{:?}: the output is as before the failed seal", aead));
        let span = 5 + content.len() + 1;
        // SAFETY: `out` has capacity 1000 and the failed seal initialised the `span`
        // bytes after its current length (header, plaintext, type) before truncating;
        // they are read as plain bytes and not used beyond this check.
        let spare = unsafe { core::slice::from_raw_parts(out.as_ptr().add(out.len()), span) };
        t.check(spare.iter().all(|&b| b == 0), &alloc::format!("{:?}: the failed record's span is wiped before truncation", aead));
    }
}

pub fn run(t: &mut Tally) {
    record_storage(t);
    memory(t);
    order_independence(t);
    close_during_handshake(t);
    alert_sent(t);
}
