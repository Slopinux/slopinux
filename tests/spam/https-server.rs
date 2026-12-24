//! A scripted TLS 1.3 server that answers one HTTP request, for SPAM's HTTPS tests
//! (Stage 8 #13 part 5, D-119). Test code only.
//!
//! It is built from the sloptls test server's independent pieces only:
//! `sloptls/testing/tls-proto.rs` (every protocol constant, the key schedule and the
//! record protection written from RFC 8446, not sloptls's own modules) and the Ed25519
//! test chain of `sloptls/testing/tls-certs.rs` (DNS test.example and IP 192.0.2.1,
//! issued by CA). The client under test is the production sloptls `Client` with the
//! kernel's random bytes, so the server reads the real ClientHello and answers its
//! X25519 share. The server's behaviour after the handshake comes from a [`Script`]:
//! how the response is cut into records, what follows it, what is damaged.
//!
//! The server works on bytes: [`ScriptServer::input`] takes what the client sent,
//! [`ScriptServer::out`] holds what the client should receive next. It records what it
//! saw (the request, the client's alerts, any application data before the client's
//! Finished) for the tests to check.

#![allow(dead_code)]

use alloc::vec::Vec;

use slopcrypto::slop_ed25519_sign;
use sloptls::codec::{Reader, Writer};
use sloptls::crypto::{self, Secret, Sha256};
use sloptls::suite::CipherSuite;

#[path = "../../sloptls/testing/tls-certs.rs"]
pub mod certs;
#[path = "../../sloptls/testing/tls-proto.rs"]
pub mod proto;

use proto::{content, kind, Keys};

pub fn unhex(text: &str) -> Vec<u8> {
    let digit = |c: u8| match c {
        b'0'..=b'9' => c - b'0',
        b'a'..=b'f' => c - b'a' + 10,
        _ => 0,
    };
    text.as_bytes().chunks(2).map(|p| digit(p[0]) << 4 | digit(p[1])).collect()
}

/// The server's X25519 private key (any value; tests only).
const SERVER_X25519: [u8; 32] = [7; 32];

/// What follows the response.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Ending {
    /// close_notify, then the TCP close.
    CloseNotify,
    /// close_notify; the TCP connection stays open.
    CloseNotifyOpen,
    /// The TCP close without close_notify.
    Close,
    /// Nothing: the connection stays open and silent.
    Open,
    /// A record that fails authentication, then the TCP close.
    Garbage,
    /// A fatal alert with this description, then the TCP close.
    Alert(u8),
}

/// Where the server stops answering (it stays silent and open from there).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Stop {
    Never,
    /// Before ServerHello: nothing at all is sent.
    BeforeServerHello,
    /// After ServerHello (handshake keys exist on both sides).
    AfterServerHello,
    /// After EncryptedExtensions, Certificate and CertificateVerify, without Finished.
    BeforeFinished,
    /// After the handshake: the request is never answered.
    BeforeResponse,
}

/// The server's behaviour.
#[derive(Clone)]
pub struct Script {
    pub suite: CipherSuite,
    /// The HTTP response (plaintext).
    pub response: Vec<u8>,
    /// Send only the first this many bytes of the response.
    pub cut: Option<usize>,
    /// Record sizes of the response, used in turn (each 1 to 2^14).
    pub records: Vec<usize>,
    pub ending: Ending,
    /// Confirm ALPN "http/1.1" (otherwise no ALPN extension, which the client refuses
    /// with no_application_protocol, D-117 T-3).
    pub alpn: bool,
    /// The certificate chain (DER), leaf first.
    pub chain: Vec<Vec<u8>>,
    /// Damage this response record (counted from 0) after sealing.
    pub bad_record: Option<usize>,
    /// Empty application data records sent before the response.
    pub empty_records: usize,
    /// NewSessionTickets sent right after the handshake.
    pub tickets: usize,
    pub stop: Stop,
    /// Send the whole flight and the response records only when the request is
    /// complete (always); `split_flight`: one record per handshake message.
    pub split_flight: bool,
    /// Send the response with the handshake flight, right after the server's
    /// Finished and before the request (TLS 1.3 allows server application data then).
    pub early_response: bool,
    /// Answer the client's Finished with this fatal alert instead of waiting for the
    /// request (the test then resets the connection).
    pub alert_after_finished: Option<u8>,
}

impl Script {
    pub fn new(response: Vec<u8>) -> Script {
        Script {
            suite: CipherSuite::ChaCha20Poly1305Sha256,
            response,
            cut: None,
            records: alloc::vec![16384],
            ending: Ending::CloseNotify,
            alpn: true,
            chain: alloc::vec![unhex(certs::LEAF)],
            bad_record: None,
            empty_records: 0,
            tickets: 1,
            stop: Stop::Never,
            split_flight: false,
            early_response: false,
            alert_after_finished: None,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    Hello,
    Finished,
    Request,
    Answered,
    Silent,
}

pub struct ScriptServer {
    pub script: Script,
    state: State,
    input: Vec<u8>,
    transcript: Sha256,
    c_hs: Option<Secret<32>>,
    s_hs: Option<Secret<32>>,
    handshake: Option<Secret<32>>,
    c_ap: Option<Secret<32>>,
    s_ap: Option<Secret<32>>,
    read: Option<Keys>,
    write: Option<Keys>,
    /// Bytes for the client, in order.
    pub out: Vec<u8>,
    /// The server's TCP side ends once `out` is delivered.
    pub closed: bool,
    /// The decrypted request bytes.
    pub request: Vec<u8>,
    /// Application data the client sent before its Finished (must never happen).
    pub early_data: bool,
    /// The response was sent (it is sent once).
    answered: bool,
    /// Alerts the client sent: (level, description).
    pub alerts: Vec<(u8, u8)>,
    /// Something the client sent did not make sense to the server.
    pub broken: Option<&'static str>,
    /// For each response record: (end offset in the server's output, response bytes
    /// up to and including it).
    pub marks: Vec<(usize, usize)>,
    /// Bytes of `out` already handed out (offsets in `marks` count from the start).
    pub taken: usize,
    /// The client's Finished arrived and verified.
    pub finished: bool,
}

impl ScriptServer {
    pub fn new(script: Script) -> ScriptServer {
        ScriptServer {
            script,
            state: State::Hello,
            input: Vec::new(),
            transcript: Sha256::new(),
            c_hs: None,
            s_hs: None,
            handshake: None,
            c_ap: None,
            s_ap: None,
            read: None,
            write: None,
            out: Vec::new(),
            closed: false,
            request: Vec::new(),
            early_data: false,
            answered: false,
            alerts: Vec::new(),
            broken: None,
            marks: Vec::new(),
            taken: 0,
            finished: false,
        }
    }

    /// Takes up to `max` bytes of the output.
    pub fn take(&mut self, max: usize) -> Vec<u8> {
        let n = max.min(self.out.len());
        self.taken += n;
        self.out.drain(..n).collect()
    }

    /// How much of the response the client can have authenticated after receiving
    /// `received` bytes of the server's output (whole records only).
    pub fn authenticated_after(&self, received: usize) -> usize {
        self.marks.iter().filter(|(end, _)| *end <= received).map(|(_, n)| *n).max().unwrap_or(0)
    }

    /// The bytes the client sent.
    pub fn input(&mut self, bytes: &[u8]) {
        self.input.extend_from_slice(bytes);
        // Anything that is not a TLS record (plaintext HTTP, for example) is noticed at
        // its first byte, before a whole "record" of it could arrive.
        if self.input.first().is_some_and(|t| !(20..=23).contains(t)) {
            self.broken = Some("bytes that are not a TLS record");
            self.input.clear();
            return;
        }
        while self.input.len() >= 5 {
            let len = usize::from(self.input[3]) << 8 | usize::from(self.input[4]);
            if self.input.len() < 5 + len {
                return;
            }
            let record: Vec<u8> = self.input.drain(..5 + len).collect();
            self.record(&record);
        }
    }

    fn record(&mut self, record: &[u8]) {
        let ty = record[0];
        let body = &record[5..];
        if ty == content::ALERT && body.len() == 2 {
            self.alerts.push((body[0], body[1]));
            return;
        }
        if self.state == State::Hello {
            if ty == content::HANDSHAKE {
                self.client_hello(body);
            } else {
                self.broken = Some("record before ClientHello");
            }
            return;
        }
        if ty != content::APPLICATION_DATA {
            self.broken = Some("unprotected record after ClientHello");
            return;
        }
        let mut header = [0u8; 5];
        header.copy_from_slice(&record[..5]);
        let Some((inner, data)) = self.read.as_mut().and_then(|k| k.open(&header, body)) else {
            self.broken = Some("client record does not open");
            return;
        };
        match inner {
            content::ALERT if data.len() == 2 => self.alerts.push((data[0], data[1])),
            content::HANDSHAKE if self.state == State::Finished => self.client_finished(&data),
            content::APPLICATION_DATA if self.state == State::Finished => self.early_data = true,
            content::APPLICATION_DATA if self.state == State::Request => {
                self.request.extend_from_slice(&data);
                if self.request.windows(4).any(|w| w == b"\r\n\r\n") {
                    self.respond();
                }
            }
            content::APPLICATION_DATA => {}
            _ => self.broken = Some("unexpected client record"),
        }
    }

    fn client_hello(&mut self, msg: &[u8]) {
        let Some((session_id, share)) = parse_client_hello(msg) else {
            self.broken = Some("ClientHello does not parse");
            return;
        };
        if self.script.stop == Stop::BeforeServerHello {
            self.state = State::Silent;
            return;
        }
        self.transcript.update(msg);
        let suite = self.script.suite;
        let server_public = crypto::x25519_public(&Secret::from_slice(&SERVER_X25519)).unwrap_or([0; 32]);
        let mut exts = Vec::new();
        let mut w = Writer::new(&mut exts);
        ext(&mut w, proto::ext::SUPPORTED_VERSIONS, &proto::TLS13.to_be_bytes());
        let mut ks = proto::X25519.to_be_bytes().to_vec();
        ks.extend_from_slice(&32u16.to_be_bytes());
        ks.extend_from_slice(&server_public);
        ext(&mut w, proto::ext::KEY_SHARE, &ks);
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        w.u16(proto::LEGACY_VERSION);
        w.bytes(&[0x5a; 32]);
        let s = w.begin(1);
        w.bytes(&session_id);
        w.end(s).ok();
        w.u16(proto::suite_code(suite));
        w.u8(0);
        let s = w.begin(2);
        w.bytes(&exts);
        w.end(s).ok();
        let sh = proto::handshake(kind::SERVER_HELLO, &body);
        self.transcript.update(&sh);
        self.out.extend_from_slice(&plain(content::HANDSHAKE, &sh));
        let Ok(shared) = crypto::x25519(&Secret::from_slice(&SERVER_X25519), &share) else {
            self.broken = Some("client share");
            return;
        };
        let hash = self.transcript.current();
        let hs = proto::handshake_secret(&shared.0);
        let c = proto::derive_secret(&hs, b"c hs traffic", &hash);
        let s = proto::derive_secret(&hs, b"s hs traffic", &hash);
        self.write = Some(Keys::new(suite, &s));
        self.read = Some(Keys::new(suite, &c));
        self.c_hs = Some(c);
        self.s_hs = Some(s);
        self.handshake = Some(hs);
        if self.script.stop == Stop::AfterServerHello {
            self.state = State::Silent;
            return;
        }
        let mut flight = Vec::new();
        flight.push(self.encrypted_extensions());
        flight.push(self.certificate());
        for m in &flight {
            self.transcript.update(m);
        }
        let cv = self.certificate_verify();
        self.transcript.update(&cv);
        flight.push(cv);
        if self.script.stop != Stop::BeforeFinished {
            let hash = self.transcript.current();
            let v = self.s_hs.as_ref().map(|s| proto::verify_data(s, &hash)).unwrap_or([0; 32]);
            let fin = proto::handshake(kind::FINISHED, &v);
            self.transcript.update(&fin);
            flight.push(fin);
        }
        if self.script.split_flight {
            for m in &flight {
                let r = self.seal(content::HANDSHAKE, m);
                self.out.extend_from_slice(&r);
            }
        } else {
            let joined: Vec<u8> = flight.concat();
            let r = self.seal(content::HANDSHAKE, &joined);
            self.out.extend_from_slice(&r);
        }
        if self.script.stop == Stop::BeforeFinished {
            self.state = State::Silent;
            return;
        }
        // The application secrets come from the transcript up to the server's Finished.
        let hash = self.transcript.current();
        if let Some(hs) = self.handshake.as_ref() {
            let master = proto::master_secret(hs);
            self.c_ap = Some(proto::derive_secret(&master, b"c ap traffic", &hash));
            self.s_ap = Some(proto::derive_secret(&master, b"s ap traffic", &hash));
        }
        self.state = State::Finished;
        if self.script.early_response {
            let suite = self.script.suite;
            self.write = self.s_ap.as_ref().map(|s| Keys::new(suite, s));
            self.respond();
            // The client's Finished is still to come.
            self.state = State::Finished;
        }
    }

    fn encrypted_extensions(&self) -> Vec<u8> {
        let mut exts = Vec::new();
        let mut w = Writer::new(&mut exts);
        if self.script.alpn {
            ext(&mut w, proto::ext::ALPN, b"\x00\x09\x08http/1.1");
        }
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        let s = w.begin(2);
        w.bytes(&exts);
        w.end(s).ok();
        proto::handshake(kind::ENCRYPTED_EXTENSIONS, &body)
    }

    fn certificate(&self) -> Vec<u8> {
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        w.u8(0);
        let list = w.begin(3);
        for c in &self.script.chain {
            let e = w.begin(3);
            w.bytes(c);
            w.end(e).ok();
            w.u16(0);
        }
        w.end(list).ok();
        proto::handshake(kind::CERTIFICATE, &body)
    }

    fn certificate_verify(&self) -> Vec<u8> {
        let mut signed = alloc::vec![0x20u8; 64];
        signed.extend_from_slice(proto::SERVER_CV_CONTEXT);
        signed.push(0);
        signed.extend_from_slice(&self.transcript.current());
        let seed = unhex(certs::LEAF_SEED);
        let mut sig = [0u8; 64];
        // SAFETY: `seed` has 32 bytes and `sig` 64, as slopcrypto.h declares for
        // Ed25519; `signed` is valid for its length.
        unsafe { slop_ed25519_sign(seed.as_ptr(), signed.as_ptr().cast(), signed.len(), sig.as_mut_ptr()) };
        let mut body = proto::ED25519.to_be_bytes().to_vec();
        body.extend_from_slice(&[0, 64]);
        body.extend_from_slice(&sig);
        proto::handshake(kind::CERTIFICATE_VERIFY, &body)
    }

    fn seal(&mut self, ty: u8, data: &[u8]) -> Vec<u8> {
        self.write.as_mut().map(|w| w.seal(ty, data)).unwrap_or_default()
    }

    fn client_finished(&mut self, data: &[u8]) {
        let hash = self.transcript.current();
        let expect = self.c_hs.as_ref().map(|c| proto::handshake(kind::FINISHED, &proto::verify_data(c, &hash)));
        if expect.as_deref() != Some(data) {
            self.broken = Some("client Finished does not verify");
            return;
        }
        let suite = self.script.suite;
        self.read = self.c_ap.as_ref().map(|s| Keys::new(suite, s));
        if !self.answered {
            self.write = self.s_ap.as_ref().map(|s| Keys::new(suite, s));
        }
        for i in 0..self.script.tickets {
            // lifetime, age_add, nonce, ticket, no extensions (RFC 8446 4.6.1).
            let mut body = alloc::vec![0, 0, 0x0e, 0x10, 1, 2, 3, 4, 1, i as u8, 0, 4, 9, 9, 9, 9, 0, 0];
            body.truncate(18);
            let t = proto::handshake(kind::NEW_SESSION_TICKET, &body);
            let r = self.seal(content::HANDSHAKE, &t);
            self.out.extend_from_slice(&r);
        }
        self.finished = true;
        if let Some(code) = self.script.alert_after_finished {
            let r = self.seal(content::ALERT, &[2, code]);
            self.out.extend_from_slice(&r);
            self.state = State::Silent;
            return;
        }
        self.state = State::Request;
    }

    fn respond(&mut self) {
        self.state = State::Answered;
        if self.answered {
            return;
        }
        self.answered = true;
        if self.script.stop == Stop::BeforeResponse {
            return;
        }
        for _ in 0..self.script.empty_records {
            let r = self.seal(content::APPLICATION_DATA, &[]);
            self.out.extend_from_slice(&r);
        }
        let response = self.script.response.clone();
        let end = self.script.cut.unwrap_or(response.len()).min(response.len());
        let mut at = 0;
        let mut index = 0;
        while at < end {
            let size = self.script.records[index % self.script.records.len()].clamp(1, 16384);
            let n = size.min(end - at);
            let mut r = self.seal(content::APPLICATION_DATA, &response[at..at + n]);
            if self.script.bad_record == Some(index) {
                let last = r.len() - 1;
                r[last] ^= 1;
            }
            self.out.extend_from_slice(&r);
            at += n;
            if self.script.bad_record.is_none_or(|bad| index < bad) {
                self.marks.push((self.taken + self.out.len(), at));
            }
            index += 1;
        }
        match self.script.ending {
            Ending::CloseNotify | Ending::CloseNotifyOpen => {
                let r = self.seal(content::ALERT, &[1, 0]);
                self.out.extend_from_slice(&r);
                self.closed = self.script.ending == Ending::CloseNotify;
            }
            Ending::Close => self.closed = true,
            Ending::Open => {}
            Ending::Garbage => {
                let mut r = self.seal(content::APPLICATION_DATA, b"after the response");
                let last = r.len() - 1;
                r[last] ^= 0x80;
                self.out.extend_from_slice(&r);
                self.closed = true;
            }
            Ending::Alert(code) => {
                let r = self.seal(content::ALERT, &[2, code]);
                self.out.extend_from_slice(&r);
                self.closed = true;
            }
        }
    }
}

pub fn plain(ty: u8, body: &[u8]) -> Vec<u8> {
    let mut r = alloc::vec![ty, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
    r.extend_from_slice(body);
    r
}

fn ext(w: &mut Writer<'_>, ty: u16, data: &[u8]) {
    w.u16(ty);
    let s = w.begin(2);
    w.bytes(data);
    w.end(s).ok();
}

/// The session id and the X25519 key share of a ClientHello message.
fn parse_client_hello(msg: &[u8]) -> Option<(Vec<u8>, [u8; 32])> {
    let mut r = Reader::new(msg);
    if r.u8().ok()? != kind::CLIENT_HELLO {
        return None;
    }
    let mut b = Reader::new(r.vec24().ok()?);
    b.u16().ok()?;
    b.bytes(32).ok()?;
    let session_id = b.vec8().ok()?.to_vec();
    b.vec16().ok()?;
    b.vec8().ok()?;
    let mut e = Reader::new(b.vec16().ok()?);
    while !e.is_empty() {
        let ty = e.u16().ok()?;
        let data = e.vec16().ok()?;
        if ty == proto::ext::KEY_SHARE {
            let mut list = Reader::new(data);
            let mut shares = Reader::new(list.vec16().ok()?);
            while !shares.is_empty() {
                let group = shares.u16().ok()?;
                let key = shares.vec16().ok()?;
                if group == proto::X25519 && key.len() == 32 {
                    let mut k = [0u8; 32];
                    k.copy_from_slice(key);
                    return Some((session_id, k));
                }
            }
        }
    }
    None
}
