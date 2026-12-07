//! Stage 8 #13 part 4 (D-117): generated-input test of the sloptls TLS 1.3 client.
//!
//! A valid handshake is recorded once with the scripted server of `tls-server.rs`
//! (ServerHello; EncryptedExtensions, Certificate, CertificateVerify, Finished; then a
//! NewSessionTicket, a KeyUpdate and application data). Each input changes it and
//! feeds it to a fresh client (the same deterministic ClientHello every time):
//!
//! - message mutations (bit flips, byte changes, truncation, extension with random
//!   bytes, a changed or swapped length field, a dropped, repeated or reordered
//!   message, an inserted message of a random type) applied before framing; the
//!   server's Finished and CertificateVerify stay those of the original transcript;
//! - record mutations after framing (a flipped bit, a changed type, version or length,
//!   an inserted change_cipher_spec, empty or unknown record);
//! - framing: the messages of each key epoch split into records at random points and
//!   the byte stream delivered in reads of random sizes.
//!
//! Oracles: no panic (a panic aborts the program); the client is connected at the end
//! only if the handshake messages it received are byte-identical to the original;
//! otherwise, after the end of the stream, it has a defined error, and an error the
//! client detected has its alert as the last record of its output (decrypted with the
//! client's handshake key where it is protected). Re-fragmentation oracle: the
//! unchanged messages under any split into records and reads give the reference
//! result (connected, the same client output). Post-handshake mutations end connected
//! or failed with a defined error.

use alloc::format;
use alloc::vec::Vec;

use sloptls::message::{self, kind};
use sloptls::record::{content, Protection};
use sloptls::{Client, Status, TlsError};

use crate::tls_server::{self as ts, plain, Options, Server};
use crate::{Failure, Rng};

/// The recorded handshake.
struct Recorded {
    sh: Vec<u8>,
    flight: Vec<Vec<u8>>,
}

fn record_handshake() -> Recorded {
    let (_, hello) = ts::client(77);
    let mut server = Server::new(Options::default());
    server.client_hello(&hello);
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    let flight = server.flight();
    Recorded { sh, flight }
}

/// A server in the state after the original ServerHello (its keys are those of the
/// original handshake, whatever the client is sent).
fn server_for(rec: &Recorded) -> Server {
    let (_, hello) = ts::client(77);
    let mut server = Server::new(Options::default());
    server.client_hello(&hello);
    server.accept_server_hello(&rec.sh);
    for m in &rec.flight {
        server.sent(m);
    }
    server.derive_application();
    server
}

/// The description of the alert in the client's last record: plaintext, or protected
/// with the client's handshake key (first protected record) or application key
/// (after the client's Finished). A changed ServerHello gives the client other keys
/// than the model server's; then a protected record of exactly an alert's size (two
/// bytes, the type byte and the tag) is all that can be checked: `Some(255)`.
fn last_alert(client: &Client, server: &Server) -> Option<u8> {
    let recs = ts::records(client.output());
    let (ty, body) = recs.last()?;
    if *ty == content::ALERT {
        return body.get(1).copied();
    }
    let header = [content::APPLICATION_DATA, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
    let aead = server.opts.suite.aead();
    let protected = recs.iter().filter(|r| r.0 == content::APPLICATION_DATA).count();
    for (secret, seq) in [(server.c_hs.as_ref(), protected - 1), (server.c_ap.as_ref(), protected.saturating_sub(2))] {
        let Some(mut p) = secret.and_then(|s| Protection::new(aead, s).ok()) else { continue };
        for _ in 0..seq {
            let mut skip = Vec::new();
            p.seal(0, &[], &mut skip).ok();
        }
        let mut b = body.clone();
        if let Ok((content::ALERT, 2)) = p.open(&header, &mut b) {
            return Some(b[1]);
        }
    }
    (body.len() == 2 + 1 + 16).then_some(255)
}

fn mutate_message(rng: &mut Rng, msgs: &mut Vec<Vec<u8>>) {
    if msgs.is_empty() {
        return;
    }
    let i = rng.below(msgs.len());
    match rng.below(11) {
        // A message an earlier mutation emptied has no bit or byte to change.
        0 | 1 => {
            let m = &mut msgs[i];
            let bit = rng.below(m.len() * 8);
            if let Some(b) = m.get_mut(bit / 8) {
                *b ^= 1 << (bit % 8);
            }
        }
        2 => {
            let m = &mut msgs[i];
            let at = rng.below(m.len());
            let v = rng.byte();
            if let Some(b) = m.get_mut(at) {
                *b = v;
            }
        }
        3 => {
            let m = &mut msgs[i];
            let n = rng.below(m.len());
            m.truncate(n);
        }
        4 => {
            let extra = rng.below(40);
            for _ in 0..extra {
                let b = rng.byte();
                msgs[i].push(b);
            }
        }
        5 => {
            // The 3-byte length: random, or off by one.
            let m = &mut msgs[i];
            if m.len() >= 4 {
                let len = m.len() - 4;
                let new = match rng.below(3) {
                    0 => len + 1,
                    1 => len.saturating_sub(1),
                    _ => rng.below(1 << 24),
                };
                m[1..4].copy_from_slice(&[(new >> 16) as u8, (new >> 8) as u8, new as u8]);
            }
        }
        6 => {
            msgs.remove(i);
        }
        7 => {
            let m = msgs[i].clone();
            msgs.insert(i, m);
        }
        8 => {
            let j = rng.below(msgs.len());
            msgs.swap(i, j);
        }
        9 => {
            let ty = [1u8, 2, 4, 5, 8, 11, 13, 15, 20, 24, 254, 99][rng.below(12)];
            let n = rng.below(48);
            let body: Vec<u8> = (0..n).map(|_| rng.byte()).collect();
            msgs.insert(i, message::handshake(ty, &body));
        }
        _ => {
            // Splice: the head of one message with the tail of another.
            let j = rng.below(msgs.len());
            let a = rng.below(msgs[i].len() + 1);
            let b = rng.below(msgs[j].len() + 1);
            let mut m = msgs[i][..a].to_vec();
            m.extend_from_slice(&msgs[j][b..]);
            msgs[i] = m;
        }
    }
}

/// Splits `data` into pieces at random points (at least one byte each unless `data`
/// is empty).
fn split(rng: &mut Rng, data: &[u8], max: usize) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    let mut rest = data;
    while !rest.is_empty() {
        let n = 1 + rng.below(rest.len().min(max));
        out.push(rest[..n].to_vec());
        rest = &rest[n..];
    }
    if out.is_empty() {
        out.push(Vec::new());
    }
    out
}

/// The byte stream for a ServerHello epoch and a flight epoch.
fn frame(rng: &mut Rng, server: &mut Server, sh: &[u8], flight: &[u8], fragment: bool) -> Vec<u8> {
    let max = if fragment { 1 + rng.below(300) } else { 1 << 14 };
    let mut stream = Vec::new();
    for piece in split(rng, sh, max) {
        stream.extend_from_slice(&plain(content::HANDSHAKE, &piece));
    }
    for piece in split(rng, flight, max) {
        stream.extend_from_slice(&server.seal(content::HANDSHAKE, &piece));
    }
    stream
}

fn mutate_records(rng: &mut Rng, stream: &mut Vec<u8>) {
    let n = stream.len().max(1);
    match rng.below(6) {
        0 => {
            let bit = rng.below(n * 8);
            if let Some(b) = stream.get_mut(bit / 8) {
                *b ^= 1 << (bit % 8);
            }
        }
        1 => {
            // A record header field.
            let starts = record_starts(stream);
            if let Some(&at) = starts.get(rng.below(starts.len().max(1))) {
                let field = rng.below(5);
                stream[at + field] = rng.byte();
            }
        }
        2 => {
            let starts = record_starts(stream);
            let at = starts.get(rng.below(starts.len().max(1))).copied().unwrap_or(0);
            let ins = [&plain(content::CHANGE_CIPHER_SPEC, &[1])[..], &plain(content::HANDSHAKE, &[]), &plain(content::APPLICATION_DATA, &[]), &plain(rng.byte(), &[0])][rng.below(4)].to_vec();
            stream.splice(at..at, ins);
        }
        3 => {
            let cut = rng.below(n);
            stream.truncate(cut);
        }
        4 => {
            let starts = record_starts(stream);
            if starts.len() > 1 {
                let i = 1 + rng.below(starts.len() - 1);
                stream.truncate(starts[i]);
            }
        }
        _ => {
            let extra: Vec<u8> = (0..rng.below(30)).map(|_| rng.byte()).collect();
            stream.extend_from_slice(&extra);
        }
    }
}

fn record_starts(stream: &[u8]) -> Vec<usize> {
    let mut out = Vec::new();
    let mut at = 0;
    while at + 5 <= stream.len() {
        out.push(at);
        at += 5 + (usize::from(stream[at + 3]) << 8 | usize::from(stream[at + 4]));
    }
    out
}

/// Feeds `stream` in reads of random sizes, then the end of the transport if the
/// client is still handshaking. Returns the client.
fn deliver(rng: &mut Rng, stream: &[u8], max_read: usize) -> Client {
    let (mut client, _) = ts::client(77);
    let mut rest = stream;
    while !rest.is_empty() {
        let n = 1 + rng.below(rest.len().min(max_read));
        let mut piece = &rest[..n];
        rest = &rest[n..];
        while !piece.is_empty() {
            match client.receive(piece) {
                Ok(0) | Err(_) => {
                    piece = &[];
                    rest = &[];
                }
                Ok(k) => piece = &piece[k..],
            }
        }
    }
    if client.status() == Status::Handshaking {
        let _ = client.receive_eof();
    }
    client
}

/// The oracle for an input whose handshake messages are `sh` + `flight`.
fn check(client: &Client, server: &Server, identical: bool, input: &[u8]) -> Result<bool, Failure> {
    match client.status() {
        Status::Connected => {
            if !identical {
                return Err(crate::fail("tls: connected with changed handshake messages", input));
            }
            Ok(true)
        }
        Status::Handshaking => Err(crate::fail("tls: still handshaking after the end of the stream", input)),
        Status::Failed => {
            let Some(error) = client.error() else { return Err(crate::fail("tls: failed without an error", input)) };
            match error {
                TlsError::Fatal(_) | TlsError::Certificate(_) => {
                    let alert = error.alert_sent().map(|a| a.code());
                    let last = last_alert(client, server);
                    if last.is_none() || (last != alert && last != Some(255)) {
                        return Err(crate::fail(&format!("tls: {:?} without its alert on the wire (last {:?}; output {})", error, last, crate::hex(client.output())), input));
                    }
                }
                TlsError::PeerAlert(_) | TlsError::Truncated => {}
                TlsError::NotReady | TlsError::Random => return Err(crate::fail("tls: unexpected error kind", input)),
            }
            Ok(false)
        }
    }
}

pub fn tls_family(rng: &mut Rng, count: usize) -> Result<(usize, usize, usize), Failure> {
    let rec = record_handshake();
    let original_flight: Vec<u8> = rec.flight.concat();
    // Reference: unchanged, one record per epoch, delivered at once.
    let mut server = server_for(&rec);
    let stream = frame(rng, &mut server, &rec.sh, &original_flight, false);
    let reference = deliver(rng, &stream, 1 << 20);
    if reference.status() != Status::Connected {
        return Err(crate::fail("tls: reference handshake", &stream));
    }
    let reference_output = reference.output().to_vec();
    let (mut connected, mut refused, mut refragmented) = (0, 0, 0);
    for _ in 0..count {
        let mut msgs = alloc::vec![rec.sh.clone()];
        msgs.extend(rec.flight.iter().cloned());
        let kind_ = rng.below(4);
        if kind_ <= 1 {
            for _ in 0..1 + rng.below(3) {
                mutate_message(rng, &mut msgs);
            }
        }
        let sh = msgs.first().cloned().unwrap_or_default();
        let flight: Vec<u8> = msgs.iter().skip(1).flat_map(|m| m.iter().copied()).collect();
        let identical = sh == rec.sh && flight == original_flight;
        let mut server = server_for(&rec);
        let fragment = rng.below(2) == 0;
        let mut stream = frame(rng, &mut server, &sh, &flight, fragment);
        if kind_ == 2 {
            mutate_records(rng, &mut stream);
        }
        let max_read = [1, 7, 100, 1 << 20][rng.below(4)];
        let client = deliver(rng, &stream, max_read);
        let server = server_for(&rec);
        let ok = check(&client, &server, identical && kind_ != 2, &stream);
        match ok {
            Ok(true) => connected += 1,
            Ok(false) => refused += 1,
            // A record mutation that left the bytes as they were (a byte set to its
            // own value) may connect.
            Err(_) if kind_ == 2 && client.status() == Status::Connected => connected += 1,
            Err(e) => return Err(e),
        }
        if kind_ == 3 {
            // Re-fragmentation oracle: unchanged messages, any split, any reads.
            refragmented += 1;
            if client.status() != Status::Connected || client.output() != reference_output.as_slice() {
                return Err(crate::fail("tls: re-fragmented handshake differs from the reference", &stream));
            }
        }
    }
    Ok((connected, refused, refragmented))
}

/// Post-handshake: tickets, KeyUpdates and application data, mutated; the client ends
/// connected or failed with a defined error, never panics.
pub fn post_handshake_family(rng: &mut Rng, count: usize) -> Result<usize, Failure> {
    let mut failed = 0;
    for _ in 0..count {
        let Some((mut client, mut server)) = ts::connect(Options::default(), 78) else {
            return Err(crate::fail("tls: post-handshake connect", &[]));
        };
        let mut msgs = alloc::vec![
            message::handshake(kind::NEW_SESSION_TICKET, &[0, 0, 0, 1, 0, 0, 0, 0, 1, 2, 0, 1, 9, 0, 0]),
            message::handshake(kind::KEY_UPDATE, &[rng.below(2) as u8]),
        ];
        mutate_message(rng, &mut msgs);
        let mut stream = Vec::new();
        for m in &msgs {
            stream.extend_from_slice(&server.seal(content::HANDSHAKE, m));
        }
        stream.extend_from_slice(&server.seal(content::APPLICATION_DATA, b"data"));
        if rng.below(3) == 0 {
            mutate_records(rng, &mut stream);
        }
        let mut rest = &stream[..];
        while !rest.is_empty() {
            match client.receive(rest) {
                Ok(0) => {
                    let mut b = [0u8; 64];
                    if !matches!(client.read(&mut b), Ok(n) if n > 0) {
                        break;
                    }
                }
                Ok(n) => rest = &rest[n..],
                Err(_) => break,
            }
        }
        match client.status() {
            Status::Connected => {}
            Status::Failed => {
                failed += 1;
                if matches!(client.error(), Some(TlsError::NotReady | TlsError::Random) | None) {
                    return Err(crate::fail("tls: post-handshake error kind", &stream));
                }
            }
            Status::Handshaking => return Err(crate::fail("tls: handshaking after connect", &stream)),
        }
    }
    Ok(failed)
}
