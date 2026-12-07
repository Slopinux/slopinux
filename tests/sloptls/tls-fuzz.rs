//! Stage 8 #13 part 4 (D-117): generated-input test of the sloptls TLS 1.3 client.
//!
//! Every input uses one of 16 setups of the scripted server (`tls-server.rs`): both
//! cipher suites; X25519 (no HelloRetryRequest), P-256 (a HelloRetryRequest, since the
//! client sends only an X25519 share) and P-256 with a cookie; with and without a
//! CertificateRequest; and X25519 with a server that sends no ALPN extension (accepted,
//! D-117 T-3: the reference result then reports `Alpn::NotConfirmed`). (The server signs with Ed25519 only: slopcrypto has no RSA or
//! ECDSA signing. The OpenSSL loopback test covers RSA, P-256, P-384 and Ed25519
//! server keys.) A server stream is the handshake, application data and close_notify;
//! the client is always created with the same fixed random bytes.
//!
//! Handshake family, one of three per input:
//! - message mutations (bit flips, byte changes, truncation, extension with random
//!   bytes, a changed length field, a dropped, repeated, swapped, spliced or inserted
//!   message) before framing; the server's Finished and CertificateVerify stay those
//!   of the original transcript. Oracle: the client ends closed with exactly the
//!   reference result if and only if the messages are byte-identical; otherwise it
//!   fails, with no data delivered.
//! - record mutations after framing, each classified before it is applied as
//!   harmless or harmful by RFC 8446's rules alone: harmless are a changed
//!   legacy_record_version of a plaintext record (5.1: ignored), a change_cipher_spec
//!   (0x01) inserted at a record boundary before the server's Finished and outside a
//!   fragmented handshake message (5, 5.1), and anything after close_notify (bytes
//!   appended, a duplicated close_notify; 6.1: ignored). Harmless inputs must give the
//!   reference result exactly; every other mutation (a bit flip or header change
//!   anywhere else, a protected record's version, a CCS after the Finished or inside a
//!   message, an empty or unknown record, a truncation, a dropped, repeated or swapped
//!   record) must fail, having delivered exactly the data of the records before the
//!   first one affected, with the alert of a detected error as the client's last
//!   record.
//! - re-fragmentation: the unchanged messages split into records at random points,
//!   random padding (5.4).
//!
//! Every input is delivered in a random call order: random receive chunk sizes, read
//! sizes, reads after every receive or only when needed, and receive_eof at a random
//! point after the last byte. The reference result (data delivered, final read result,
//! close_notify seen, error, and every byte the client sent) is the unchanged stream in
//! one record per epoch delivered at once.
//!
//! Post-handshake family: [data A][NewSessionTicket][KeyUpdate][data B][close_notify]
//! after a handshake of a random setup, with semantic mutations whose result is known
//! (KeyUpdate request flipped: reference; request_update 2..255: illegal_parameter;
//! wrong length: decode_error; ticket, nonce, lifetime or age_add changed: reference;
//! empty ticket: decode_error; message type of another handshake message:
//! unexpected_message), random byte-level message mutations (reference, or failure
//! with exactly data A delivered) and the record mutations above. Counts per setup and
//! per oracle are printed and minimums enforced.

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use sloptls::crypto::Secret;
use sloptls::suite::{CipherSuite, NamedGroup};
use sloptls::{Alpn, Client, TlsError};

use crate::tls_server::proto::{self, content, kind, Keys};
use crate::tls_server::{self as ts, plain, Options, Server};
use crate::{Failure, Rng};

/// A server setup.
#[derive(Clone, Copy, Debug)]
struct Setup {
    suite: CipherSuite,
    group: NamedGroup,
    cookie: bool,
    request: bool,
    /// Whether the server confirms ALPN.
    alpn: bool,
}

fn setups() -> Vec<Setup> {
    let mut out = Vec::new();
    for suite in [CipherSuite::ChaCha20Poly1305Sha256, CipherSuite::Aes128GcmSha256] {
        for (group, cookie) in [(NamedGroup::X25519, false), (NamedGroup::Secp256r1, false), (NamedGroup::Secp256r1, true)] {
            for request in [false, true] {
                out.push(Setup { suite, group, cookie, request, alpn: true });
            }
        }
        for request in [false, true] {
            out.push(Setup { suite, group: NamedGroup::X25519, cookie: false, request, alpn: false });
        }
    }
    out
}

fn options(s: Setup) -> Options {
    Options { suite: s.suite, group: s.group, cookie: s.cookie.then(|| alloc::vec![1, 2, 3]), request_certificate: s.request, alpn: s.alpn.then(|| b"http/1.1".to_vec()), ..Options::default() }
}

const SEED: u8 = 77;

/// The original handshake of a setup: the server's messages and the traffic secrets.
/// Every input's server keys are these, whatever the client is sent.
struct Model {
    hrr: Option<Vec<u8>>,
    sh: Vec<u8>,
    flight: Vec<Vec<u8>>,
    c_hs: Secret<32>,
    s_hs: Secret<32>,
    c_ap: Secret<32>,
    s_ap: Secret<32>,
}

fn secret(s: &Option<Secret<32>>) -> Secret<32> {
    Secret::from_slice(&s.as_ref().map_or([0; 32], |x| x.0))
}

fn model(s: Setup) -> Model {
    let (server, hrr, sh, flight) = server_for(s);
    Model { hrr, sh, flight, c_hs: secret(&server.c_hs), s_hs: secret(&server.s_hs), c_ap: secret(&server.c_ap), s_ap: secret(&server.s_ap) }
}

/// The server after the original ServerHello and flight: (server, HelloRetryRequest,
/// ServerHello, flight messages).
type Original = (Server, Option<Vec<u8>>, Vec<u8>, Vec<Vec<u8>>);

fn server_for(s: Setup) -> Original {
    let (mut client, hello) = ts::client(SEED);
    let mut server = Server::new(options(s));
    let hrr = server.client_hello(&hello);
    if let Some(h) = &hrr {
        client.receive(&plain(content::HANDSHAKE, h)).ok();
        let hello2 = ts::handshake_from_records(client.output());
        server.client_hello(&hello2);
    }
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    let flight = server.flight();
    server.derive_application();
    (server, hrr, sh, flight)
}

/// One record of a stream, and what the stream looks like around it.
#[derive(Clone)]
struct Frame {
    bytes: Vec<u8>,
    plain: bool,
    /// The application data it carries.
    data: Vec<u8>,
}

struct Stream {
    frames: Vec<Frame>,
    /// Index of the record that completes the server's Finished (None: the stream
    /// starts after the handshake).
    fin: Option<usize>,
    /// Index of the close_notify record.
    close: usize,
    /// aligned[k]: no handshake message is split across the boundary before frame k.
    aligned: Vec<bool>,
}

impl Stream {
    fn bytes(&self) -> Vec<u8> {
        self.frames.iter().flat_map(|f| f.bytes.iter().copied()).collect()
    }

    fn data(&self) -> Vec<u8> {
        self.frames.iter().flat_map(|f| f.data.iter().copied()).collect()
    }

    /// The data of the records before frame `k`.
    fn prefix(&self, k: usize) -> Vec<u8> {
        self.frames[..k.min(self.frames.len())].iter().flat_map(|f| f.data.iter().copied()).collect()
    }

    /// The frame holding byte `at` of the stream, and the offset inside it.
    fn locate(&self, at: usize) -> (usize, usize) {
        let mut start = 0;
        for (i, f) in self.frames.iter().enumerate() {
            if at < start + f.bytes.len() {
                return (i, at - start);
            }
            start += f.bytes.len();
        }
        (self.frames.len(), 0)
    }
}

/// Splits `data` into pieces of 1 to `max` bytes (one empty piece for no data).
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

/// Appends the records of `messages` (one key epoch) split at random points when
/// `fragment`, padded at random when `pad`; returns whether the last boundary is
/// aligned (always: the epoch ends with a whole message).
fn frame_messages(rng: &mut Rng, st: &mut Stream, keys: Option<&mut Keys>, messages: &[Vec<u8>], fragment: bool, pad: bool) {
    let joined: Vec<u8> = messages.concat();
    let mut ends = Vec::new();
    let mut at = 0;
    for m in messages {
        at += m.len();
        ends.push(at);
    }
    let max = if fragment { 1 + rng.below(300) } else { 1 << 14 };
    let mut keys = keys;
    let mut done = 0;
    for piece in split(rng, &joined, max) {
        done += piece.len();
        let bytes = match keys.as_deref_mut() {
            Some(k) => {
                let p = if pad { rng.below(40) } else { 0 };
                k.seal_with(content::HANDSHAKE, &piece, p, proto::LEGACY_VERSION)
            }
            None => plain(content::HANDSHAKE, &piece),
        };
        st.frames.push(Frame { bytes, plain: keys.is_none(), data: Vec::new() });
        st.aligned.push(ends.contains(&done));
    }
}

/// The application-data tail: two data records and close_notify.
fn frame_tail(st: &mut Stream, keys: &mut Keys, a: &[u8], b: &[u8]) {
    for d in [a, b] {
        st.frames.push(Frame { bytes: keys.seal(content::APPLICATION_DATA, d), plain: false, data: d.to_vec() });
        st.aligned.push(true);
    }
    st.close = st.frames.len();
    st.frames.push(Frame { bytes: keys.seal(content::ALERT, &[1, 0]), plain: false, data: Vec::new() });
    st.aligned.push(true);
}

const DATA_A: &[u8] = b"HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n";
const DATA_B: &[u8] = b"hello world";

/// The whole server stream for `msgs` = [HRR,] ServerHello, flight messages.
fn build(rng: &mut Rng, s: Setup, m: &Model, msgs: &[Vec<u8>], fragment: bool, pad: bool) -> Stream {
    let mut st = Stream { frames: Vec::new(), fin: None, close: 0, aligned: alloc::vec![true] };
    let plain_count = if m.hrr.is_some() { 2 } else { 1 };
    let (plain_msgs, flight) = msgs.split_at(plain_count.min(msgs.len()));
    for msg in plain_msgs {
        frame_messages(rng, &mut st, None, core::slice::from_ref(msg), fragment, false);
    }
    frame_messages(rng, &mut st, Some(&mut Keys::new(s.suite, &m.s_hs)), flight, fragment, pad);
    st.fin = Some(st.frames.len().saturating_sub(1));
    frame_tail(&mut st, &mut Keys::new(s.suite, &m.s_ap), DATA_A, DATA_B);
    st
}

/// The result of delivering a stream: data delivered, the final read result, whether
/// close_notify was seen, the error, and the client's output.
#[derive(Clone, PartialEq, Debug)]
struct Outcome {
    data: Vec<u8>,
    last: Result<usize, TlsError>,
    closed: bool,
    error: Option<TlsError>,
    output: Vec<u8>,
    /// The ALPN result when the handshake completed and nothing failed.
    alpn: Option<Alpn>,
}

/// Delivers `stream` in a random call order (or all at once when `simple`).
fn deliver(rng: &mut Rng, client: &mut Client, stream: &[u8], simple: bool) -> Outcome {
    let max_chunk = if simple { 1 << 20 } else { [1usize, 7, 100, 4096, 1 << 20][rng.below(5)] };
    let read = if simple { 1 << 16 } else { [1usize, 5, 1000, 1 << 15][rng.below(4)] };
    let eager = !simple && rng.below(2) == 0;
    let eof_at = if simple { usize::MAX } else { [0usize, 1, 3, usize::MAX][rng.below(4)] };
    let mut buf = alloc::vec![0u8; read];
    let mut data = Vec::new();
    let mut at = 0;
    let mut stuck = 0;
    while at < stream.len() && stuck < 3 {
        let n = 1 + rng.below((stream.len() - at).min(max_chunk));
        let k = match client.receive(&stream[at..at + n]) {
            Ok(k) => k,
            Err(_) => break,
        };
        at += k;
        if eager || k == 0 {
            match client.read(&mut buf) {
                Ok(r) => {
                    data.extend_from_slice(&buf[..r]);
                    stuck = if k == 0 && r == 0 { stuck + 1 } else { 0 };
                }
                Err(_) => break,
            }
        }
    }
    let mut reads = 0;
    let mut eof = false;
    let last = loop {
        if reads >= eof_at && !eof {
            let _ = client.receive_eof();
            eof = true;
        }
        let r = client.read(&mut buf);
        reads += 1;
        match r {
            Ok(n) if n > 0 => data.extend_from_slice(&buf[..n]),
            _ if eof => break r,
            _ => {
                let _ = client.receive_eof();
                eof = true;
            }
        }
        if reads > 1 << 20 {
            break Err(TlsError::NotReady);
        }
    };
    Outcome { data, last, closed: client.is_read_closed(), error: client.error(), output: client.output().to_vec(), alpn: client.negotiated().map(|n| n.alpn) }
}

/// The description of the alert in the client's last record: plaintext, or protected
/// with the client's handshake or application key at any sequence number of this
/// output. A changed ServerHello gives the client other keys than the model server's;
/// then a protected record of exactly an alert's size (two bytes, the type byte and
/// the tag) is all that can be checked: `Some(255)`.
fn last_alert(output: &[u8], s: Setup, m: &Model) -> Option<u8> {
    let recs = ts::records(output);
    let (ty, body) = recs.last()?;
    if *ty == content::ALERT {
        return body.get(1).copied();
    }
    let header = [content::APPLICATION_DATA, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
    let protected = recs.iter().filter(|r| r.0 == content::APPLICATION_DATA).count();
    for secret in [&m.c_hs, &m.c_ap] {
        for seq in 0..protected as u64 {
            let mut k = Keys::new(s.suite, secret);
            k.seq = seq;
            if let Some((content::ALERT, a)) = k.open(&header, body) {
                return a.get(1).copied();
            }
        }
    }
    (body.len() == 2 + 1 + 16).then_some(255)
}

/// A failed outcome: a defined error with its alert on the wire where the client
/// detected it, and exactly `prefix` delivered.
fn check_failed(o: &Outcome, s: Setup, m: &Model, prefix: &[u8], what: &str, input: &[u8]) -> Result<(), Failure> {
    let Some(error) = o.error else {
        return Err(crate::fail(&format!("tls: {}: not failed (closed {}, {} bytes)", what, o.closed, o.data.len()), input));
    };
    if o.data != prefix {
        return Err(crate::fail(&format!("tls: {}: delivered {} bytes, expected {} ({:?})", what, o.data.len(), prefix.len(), error), input));
    }
    if o.last != Err(error) {
        return Err(crate::fail(&format!("tls: {}: final read {:?} differs from the error {:?}", what, o.last, error), input));
    }
    match error {
        TlsError::Fatal(_) | TlsError::Certificate(_) => {
            let alert = error.alert().map(|a| a.code());
            let last = last_alert(&o.output, s, m);
            if last.is_none() || (last != alert && last != Some(255)) {
                return Err(crate::fail(&format!("tls: {}: {:?} without its alert on the wire (last {:?}; output {})", what, error, last, crate::hex(&o.output)), input));
            }
        }
        TlsError::PeerAlert(_) | TlsError::Truncated => {}
        TlsError::NotReady | TlsError::Random | TlsError::Canceled => return Err(crate::fail(&format!("tls: {}: unexpected error {:?}", what, error), input)),
    }
    Ok(())
}

/// A change that reaches the handshake must stop it there: the client never sent its
/// Finished (its only protected records may be one alert: 2 bytes, type, tag).
fn no_finished(o: &Outcome, what: &str, input: &[u8]) -> Result<(), Failure> {
    let protected: Vec<usize> = ts::records(&o.output).iter().filter(|r| r.0 == content::APPLICATION_DATA).map(|r| r.1.len()).collect();
    if protected.iter().any(|&n| n != 2 + 1 + 16) {
        return Err(crate::fail(&format!("tls: {}: the client finished the handshake (protected records of {:?} bytes) and failed only later ({:?})", what, protected, o.error), input));
    }
    Ok(())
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
            msgs.insert(i, proto::handshake(ty, &body));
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

/// The class of a record mutation, decided from RFC 8446's rules before it is
/// applied: `Harmless(name)` or `Harmful(first affected frame)`.
enum Class {
    Harmless(usize),
    Harmful(usize, &'static str),
}

/// Harmless classes, for the counts.
const HARMLESS: [&str; 4] = ["plaintext record version", "change_cipher_spec where allowed", "bytes after close_notify", "close_notify repeated"];

fn swap_is_noop(a: &Frame, b: &Frame) -> bool {
    let (x, y) = (&a.bytes, &b.bytes);
    x == y || (a.plain && b.plain && x.len() >= 5 && y.len() >= 5 && x[0] == y[0] && [&x[5..], &y[5..]].concat() == [&y[5..], &x[5..]].concat())
}

fn mutate_records(rng: &mut Rng, st: &mut Stream) -> Class {
    let total: usize = st.frames.iter().map(|f| f.bytes.len()).sum();
    match rng.below(11) {
        0 | 1 => {
            // A bit anywhere; or, half of the time, in a plaintext record's version.
            let plain: Vec<usize> = (0..st.frames.len()).filter(|&i| st.frames[i].plain).collect();
            let (i, at) = if rng.below(2) == 0 && !plain.is_empty() {
                (plain[rng.below(plain.len())], 1 + rng.below(2))
            } else {
                st.locate(rng.below(total))
            };
            st.frames[i].bytes[at] ^= 1 << rng.below(8);
            if st.frames[i].plain && (at == 1 || at == 2) {
                Class::Harmless(0)
            } else {
                Class::Harmful(i, "bit flip")
            }
        }
        2 => {
            // A header field set to a random value.
            let i = rng.below(st.frames.len());
            let field = rng.below(5);
            let old = st.frames[i].bytes[field];
            let new = rng.byte();
            st.frames[i].bytes[field] = new;
            if new == old || (st.frames[i].plain && (field == 1 || field == 2)) {
                Class::Harmless(0)
            } else {
                Class::Harmful(i, "header field")
            }
        }
        3 | 4 => {
            // change_cipher_spec at a record boundary; allowed before the record that
            // completes the server's Finished, outside a split message (5, 5.1).
            // Half of the time at a boundary where it is allowed (rare when the
            // flight is fragmented), else anywhere.
            let ok: Vec<usize> = (0..=st.frames.len()).filter(|&k| st.fin.is_some_and(|f| k <= f) && st.aligned[k]).collect();
            let k = if !ok.is_empty() && rng.below(2) == 0 { ok[rng.below(ok.len())] } else { rng.below(st.frames.len() + 1) };
            let allowed = st.fin.is_some_and(|f| k <= f) && st.aligned[k];
            st.frames.insert(k, Frame { bytes: plain(content::CHANGE_CIPHER_SPEC, &[1]), plain: true, data: Vec::new() });
            st.aligned.insert(k, true);
            if allowed {
                Class::Harmless(1)
            } else if k > st.close {
                Class::Harmless(2)
            } else {
                Class::Harmful(k, "change_cipher_spec not allowed")
            }
        }
        5 => {
            // Another record inserted: empty handshake, empty or unknown, CCS 0x02.
            let k = rng.below(st.frames.len() + 1);
            let ins = [plain(content::HANDSHAKE, &[]), plain(content::APPLICATION_DATA, &[]), plain(24 + rng.below(200) as u8, &[0]), plain(content::CHANGE_CIPHER_SPEC, &[2])][rng.below(4)].clone();
            st.frames.insert(k, Frame { bytes: ins, plain: true, data: Vec::new() });
            st.aligned.insert(k, true);
            if k > st.close {
                Class::Harmless(2)
            } else {
                Class::Harmful(k, "record inserted")
            }
        }
        6 => {
            // Truncated at any byte.
            let (i, at) = st.locate(rng.below(total));
            st.frames[i].bytes.truncate(at);
            st.frames.truncate(i + 1);
            Class::Harmful(i, "truncated")
        }
        7 => {
            // A record dropped, repeated or swapped with the next.
            let i = rng.below(st.frames.len());
            match rng.below(3) {
                0 => {
                    st.frames.remove(i);
                    Class::Harmful(i, "record dropped")
                }
                1 => {
                    let f = st.frames[i].clone();
                    st.frames.insert(i + 1, f);
                    if i == st.close {
                        Class::Harmless(3)
                    } else {
                        Class::Harmful(i + 1, "record repeated")
                    }
                }
                // Swapping two plaintext records of one type whose bodies concatenate to
                // the same bytes either way (fragments of a run of equal bytes) changes
                // nothing: such a pair is dropped from instead.
                _ if i + 1 < st.frames.len() && !swap_is_noop(&st.frames[i], &st.frames[i + 1]) => {
                    st.frames.swap(i, i + 1);
                    Class::Harmful(i, "records swapped")
                }
                _ => {
                    st.frames.remove(i);
                    Class::Harmful(i, "record dropped")
                }
            }
        }
        10 => {
            // close_notify repeated: the copy comes after close_notify (6.1).
            let f = st.frames[st.close].clone();
            st.frames.insert(st.close + 1, f);
            Class::Harmless(3)
        }
        _ => {
            // Random bytes after close_notify.
            let extra: Vec<u8> = (0..1 + rng.below(30)).map(|_| rng.byte()).collect();
            st.frames.push(Frame { bytes: extra, plain: true, data: Vec::new() });
            Class::Harmless(2)
        }
    }
}

/// Counts of one run, by setup and by oracle.
#[derive(Default)]
pub struct Counts {
    per_setup: Vec<usize>,
    identical: usize,
    message_refused: usize,
    harmless: [usize; 4],
    harmful: usize,
    refragmented: usize,
    post: [usize; 8],
}

const POST: [&str; 8] = ["unchanged", "request flipped", "request_update 2-255", "KeyUpdate length", "ticket fields changed", "empty ticket", "other message type", "byte-level"];

impl Counts {
    pub fn summary(&self) -> String {
        let setups = setups();
        let per: Vec<String> = setups
            .iter()
            .zip(&self.per_setup)
            .map(|(s, n)| format!("{}/{}{}{}{}: {}", if s.suite == CipherSuite::Aes128GcmSha256 { "AES" } else { "ChaCha" }, if s.group == NamedGroup::X25519 { "X25519" } else { "P-256+HRR" }, if s.cookie { "+cookie" } else { "" }, if s.request { "+CR" } else { "" }, if s.alpn { "" } else { "+noALPN" }, n))
            .collect();
        let harmless: Vec<String> = HARMLESS.iter().zip(&self.harmless).map(|(n, c)| format!("{} {}", n, c)).collect();
        let post: Vec<String> = POST.iter().zip(&self.post).map(|(n, c)| format!("{} {}", n, c)).collect();
        format!(
            "tls handshakes by setup [{}]; message mutations: {} identical and reference, {} refused; record mutations: harmless and reference [{}], {} harmful and refused with the exact prefix; {} re-fragmented as the reference; post-handshake [{}]",
            per.join(", "),
            self.identical,
            self.message_refused,
            harmless.join(", "),
            self.harmful,
            self.refragmented,
            post.join(", ")
        )
    }

    /// Every setup and every oracle must have been exercised often enough.
    fn check(&self, count: usize) -> Result<(), Failure> {
        if count < 1000 {
            return Ok(());
        }
        let low = |n: usize, per: usize| n < crate::minimum(count, per);
        let mut short = Vec::new();
        for (i, n) in self.per_setup.iter().enumerate() {
            if low(*n, 24) {
                short.push(format!("setup {}: {}", i, n));
            }
        }
        for (name, n) in [("message refused", self.message_refused), ("harmful", self.harmful), ("re-fragmented", self.refragmented)] {
            if low(n, 10) {
                short.push(format!("{}: {}", name, n));
            }
        }
        for (name, n) in HARMLESS.iter().zip(&self.harmless) {
            if low(*n, 200) {
                short.push(format!("{}: {}", name, n));
            }
        }
        for (name, n) in POST.iter().zip(&self.post) {
            if low(*n, 100) {
                short.push(format!("post {}: {}", name, n));
            }
        }
        if short.is_empty() {
            Ok(())
        } else {
            Err(Failure(format!("tls oracle coverage too low: {}", short.join(", "))))
        }
    }
}

/// Whether two message lists give the same server bytes: the plaintext messages (each
/// in its own records) equal, and the flight's concatenation equal.
fn same_stream(a: &[Vec<u8>], b: &[Vec<u8>], plain: usize) -> bool {
    let (pa, fa) = a.split_at(plain.min(a.len()));
    let (pb, fb) = b.split_at(plain.min(b.len()));
    pa == pb && fa.concat() == fb.concat()
}

/// Whether `a` is `b`'s server bytes followed by more flight bytes.
fn extends(a: &[Vec<u8>], b: &[Vec<u8>], plain: usize) -> bool {
    let (pa, fa) = a.split_at(plain.min(a.len()));
    let (pb, fb) = b.split_at(plain.min(b.len()));
    pa == pb && fa.concat().starts_with(&fb.concat())
}

fn handshake_family(rng: &mut Rng, count: usize, counts: &mut Counts) -> Result<(), Failure> {
    let all = setups();
    counts.per_setup = alloc::vec![0; all.len()];
    let mut models: Vec<Option<Model>> = (0..all.len()).map(|_| None).collect();
    let mut references: Vec<Option<Outcome>> = alloc::vec![None; all.len()];
    for _ in 0..count {
        let si = rng.below(all.len());
        let s = all[si];
        counts.per_setup[si] += 1;
        let m = models[si].get_or_insert_with(|| model(s));
        let mut original = Vec::new();
        original.extend(m.hrr.iter().cloned());
        original.push(m.sh.clone());
        original.extend(m.flight.iter().cloned());
        if references[si].is_none() {
            let st = build(rng, s, m, &original, false, false);
            let (mut client, _) = ts::client(SEED);
            let o = deliver(rng, &mut client, &st.bytes(), true);
            let alpn = if s.alpn { Alpn::Confirmed(b"http/1.1".to_vec()) } else { Alpn::NotConfirmed };
            if o.error.is_some() || !o.closed || o.data != st.data() || o.alpn != Some(alpn) {
                return Err(crate::fail(&format!("tls: reference handshake for {:?}: {:?}", s, o.error), &st.bytes()));
            }
            references[si] = Some(o);
        }
        let reference = references[si].clone().unwrap_or_else(|| panic!("reference"));
        let what = rng.below(3);
        let mut msgs = original.clone();
        if what == 0 {
            for _ in 0..1 + rng.below(3) {
                mutate_message(rng, &mut msgs);
            }
        }
        let fragment = what == 2 || rng.below(2) == 0;
        let pad = what == 2 && rng.below(2) == 0;
        let mut st = build(rng, s, m, &msgs, fragment, pad);
        let class = if what == 1 { Some(mutate_records(rng, &mut st)) } else { None };
        let bytes = st.bytes();
        let (mut client, _) = ts::client(SEED);
        let o = deliver(rng, &mut client, &bytes, false);
        let expect_reference = |o: &Outcome, name: &str| -> Result<(), Failure> {
            if *o != reference {
                return Err(crate::fail(&format!("tls: {} ({:?}) differs from the reference: error {:?}, closed {}, {} bytes", name, s, o.error, o.closed, o.data.len()), &bytes));
            }
            Ok(())
        };
        match (what, class) {
            // The flight is framed as one byte string: messages that differ only in
            // where an emptied message was are the same stream.
            (0, _) if same_stream(&msgs, &original, if m.hrr.is_some() { 2 } else { 1 }) => {
                expect_reference(&o, "identical messages")?;
                counts.identical += 1;
            }
            (0, _) => {
                let changed: Vec<String> = msgs.iter().enumerate().filter(|(i, x)| original.get(*i) != Some(*x)).map(|(i, x)| format!("#{} {}", i, crate::hex(x))).collect();
                let what = format!("changed handshake messages ({} of {} -> {}: {})", changed.len(), original.len(), msgs.len(), changed.join(" "));
                check_failed(&o, s, m, &[], &what, &bytes)?;
                // Bytes appended after the intact original handshake may complete it
                // correctly (the failure comes after); any other change must stop it.
                if !extends(&msgs, &original, if m.hrr.is_some() { 2 } else { 1 }) {
                    no_finished(&o, &what, &bytes)?;
                }
                counts.message_refused += 1;
            }
            (_, Some(Class::Harmless(c))) => {
                expect_reference(&o, HARMLESS[c])?;
                counts.harmless[c] += 1;
            }
            (_, Some(Class::Harmful(k, name))) => {
                let what = format!("harmful record mutation ({} at record {})", name, k);
                check_failed(&o, s, m, &st.prefix(k), &what, &bytes)?;
                if st.fin.is_some_and(|f| k <= f) {
                    no_finished(&o, &what, &bytes)?;
                }
                counts.harmful += 1;
            }
            _ => {
                expect_reference(&o, "re-fragmented stream")?;
                counts.refragmented += 1;
            }
        }
    }
    Ok(())
}

/// A NewSessionTicket with `ticket` and `nonce`.
fn ticket(lifetime: u32, age_add: u32, nonce: &[u8], ticket: &[u8]) -> Vec<u8> {
    let mut b = Vec::new();
    b.extend_from_slice(&lifetime.to_be_bytes());
    b.extend_from_slice(&age_add.to_be_bytes());
    b.push(nonce.len() as u8);
    b.extend_from_slice(nonce);
    b.extend_from_slice(&(ticket.len() as u16).to_be_bytes());
    b.extend_from_slice(ticket);
    b.extend_from_slice(&[0, 0]);
    proto::handshake(kind::NEW_SESSION_TICKET, &b)
}

fn post_handshake_family(rng: &mut Rng, count: usize, counts: &mut Counts) -> Result<(), Failure> {
    let all = setups();
    for _ in 0..count {
        let s = all[rng.below(all.len())];
        let Some((mut client, mut server)) = ts::connect(options(s), 78) else {
            return Err(crate::fail("tls: post-handshake connect", &[]));
        };
        // The client's alerts are under its application key (no client KeyUpdate: the
        // client writes nothing).
        let m = Model { hrr: None, sh: Vec::new(), flight: Vec::new(), c_hs: secret(&server.c_hs), s_hs: secret(&server.s_hs), c_ap: secret(&server.c_ap), s_ap: secret(&server.s_ap) };
        let request = rng.below(2) as u8;
        let mut nst = ticket(7200, 0x0102_0304, &[1, 2], &[9; 20]);
        let mut ku = proto::handshake(kind::KEY_UPDATE, &[request]);
        // The semantic mutation and whether the result is the reference.
        let class = rng.below(10).min(7);
        let ok = match class {
            1 => {
                ku[4] ^= 1;
                true
            }
            2 => {
                ku[4] = 2 + rng.below(254) as u8;
                false
            }
            3 => {
                ku = proto::handshake(kind::KEY_UPDATE, &[request, 0][..rng.below(2) * 2]);
                false
            }
            4 => {
                let n = 1 + rng.below(40);
                let t: Vec<u8> = (0..n).map(|_| rng.byte()).collect();
                let nonce: Vec<u8> = (0..rng.below(8)).map(|_| rng.byte()).collect();
                nst = ticket(rng.below(604_801) as u32, rng.byte() as u32 * 0x0101_0101, &nonce, &t);
                true
            }
            5 => {
                nst = ticket(7200, 0, &[], &[]);
                false
            }
            6 => {
                let ty = [1u8, 2, 5, 8, 11, 13, 15, 20, 254, 99][rng.below(10)];
                if rng.below(2) == 0 {
                    nst[0] = ty;
                } else {
                    ku[0] = ty;
                }
                false
            }
            7 => {
                let mut msgs = alloc::vec![nst, ku];
                mutate_message(rng, &mut msgs);
                ku = msgs.pop().unwrap_or_default();
                nst = msgs.pop().unwrap_or_default();
                false
            }
            _ => true,
        };
        counts.post[class] += 1;
        let mut st = Stream { frames: Vec::new(), fin: None, close: 0, aligned: alloc::vec![true] };
        st.frames.push(Frame { bytes: server.seal(content::APPLICATION_DATA, DATA_A), plain: false, data: DATA_A.to_vec() });
        st.aligned.push(true);
        let together = rng.below(2) == 0;
        if together {
            st.frames.push(Frame { bytes: server.seal(content::HANDSHAKE, &[&nst[..], &ku].concat()), plain: false, data: Vec::new() });
        } else {
            for m in [&nst, &ku] {
                st.frames.push(Frame { bytes: server.seal(content::HANDSHAKE, m), plain: false, data: Vec::new() });
            }
        }
        st.aligned.extend([true, true]);
        // The server rekeys as if it had sent the original KeyUpdate.
        server.update_write();
        st.frames.push(Frame { bytes: server.seal(content::APPLICATION_DATA, DATA_B), plain: false, data: DATA_B.to_vec() });
        st.close = st.frames.len();
        st.frames.push(Frame { bytes: server.seal(content::ALERT, &[1, 0]), plain: false, data: Vec::new() });
        st.aligned.push(true);
        let record_class = if class == 0 && rng.below(2) == 0 { Some(mutate_records(rng, &mut st)) } else { None };
        let bytes = st.bytes();
        let o = deliver(rng, &mut client, &bytes, false);
        let full = [DATA_A, DATA_B].concat();
        let alpn = if s.alpn { Alpn::Confirmed(b"http/1.1".to_vec()) } else { Alpn::NotConfirmed };
        let reference_ok = o.error.is_none() && o.closed && o.last == Ok(0) && o.data == full && o.output.is_empty() && o.alpn == Some(alpn);
        match (class, record_class) {
            (_, Some(Class::Harmful(k, name))) => {
                check_failed(&o, s, &m, &st.prefix(k), &format!("post-handshake harmful record mutation ({} at record {})", name, k), &bytes)?;
                counts.harmful += 1;
            }
            (_, Some(Class::Harmless(c))) => {
                if !reference_ok {
                    return Err(crate::fail(&format!("tls: post-handshake {} differs from the reference: {:?}", HARMLESS[c], o.error), &bytes));
                }
                counts.harmless[c] += 1;
            }
            (7, None) => {
                // A byte-level change: the reference, or a failure after exactly data A.
                if !reference_ok {
                    check_failed(&o, s, &m, DATA_A, "post-handshake byte-level mutation", &bytes)?;
                }
            }
            (_, None) if ok => {
                if !reference_ok {
                    return Err(crate::fail(&format!("tls: post-handshake {} not accepted: {:?}, closed {}, {} bytes", POST[class], o.error, o.closed, o.data.len()), &bytes));
                }
            }
            (_, None) => check_failed(&o, s, &m, DATA_A, POST[class], &bytes)?,
        }
    }
    Ok(())
}

/// Both families: `count` handshakes and `count / 4` post-handshake inputs.
pub fn run(rng: &mut Rng, count: usize) -> Result<Counts, Failure> {
    let mut counts = Counts::default();
    handshake_family(rng, count, &mut counts)?;
    post_handshake_family(rng, count / 4, &mut counts)?;
    counts.check(count)?;
    Ok(counts)
}
