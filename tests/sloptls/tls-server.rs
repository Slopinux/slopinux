//! A scripted TLS 1.3 server for the sloptls client tests (Stage 8 #13 part 4, D-117).
//!
//! It builds a correct server side of a handshake (RFC 8446) step by step, so that a
//! test can change any message or record before the client sees it: the server's
//! Finished and CertificateVerify are computed over the messages as built, so a test
//! that alters a message the transcript covers makes the client fail unless the client
//! rejects the message itself first. Its certificate is the Ed25519 chain of
//! `tls-certs.rs`; it signs CertificateVerify with slopcrypto's Ed25519.
//!
//! Every protocol constant, the key schedule and the record protection are the
//! server's own (`tls-proto.rs`, written from the RFC), not the library's: a wrong
//! constant in the client is not mirrored here. The client is created with the test
//! hooks (fixed random bytes, `sloptls::hooks`), so every handshake is reproducible.
//! More independence comes from the RFC 8448 vectors and the OpenSSL loopback test.

#![allow(dead_code)]

use alloc::rc::Rc;
use alloc::vec::Vec;

use slopcrypto::slop_ed25519_sign;
use sloptls::codec::{Reader, Writer};
use sloptls::crypto::{self, Secret, Sha256};
use sloptls::hooks::{Random, RandomFailure};
use sloptls::suite::{CipherSuite, NamedGroup};
use sloptls::{Client, Config, ServerName, TrustAnchors, UnixTime};

use crate::support::unhex;

#[path = "../../sloptls/testing/tls-certs.rs"]
pub mod certs;
#[path = "../../sloptls/testing/tls-proto.rs"]
pub mod proto;

use proto::{content, kind, Keys};

/// Deterministic "random" bytes: SHA-256 of a counter and a seed. Never used outside
/// tests.
pub struct FixedRandom {
    seed: u8,
    counter: u32,
}

impl FixedRandom {
    pub fn new(seed: u8) -> FixedRandom {
        FixedRandom { seed, counter: 0 }
    }
}

impl Random for FixedRandom {
    fn fill(&mut self, out: &mut [u8]) -> Result<(), RandomFailure> {
        for chunk in out.chunks_mut(32) {
            let mut input = [0u8; 5];
            input[..4].copy_from_slice(&self.counter.to_be_bytes());
            input[4] = self.seed;
            self.counter += 1;
            let h = crypto::sha256(&input);
            chunk.copy_from_slice(&h[..chunk.len()]);
        }
        Ok(())
    }
}

/// A time inside the test certificates' validity.
pub const NOW: i64 = certs::NOT_BEFORE + 86_400;

pub fn anchors(der: &str) -> Rc<TrustAnchors> {
    let ca = unhex(der);
    Rc::new(TrustAnchors::from_der(&[&ca]).unwrap_or_else(|_| panic!("test anchors do not parse")))
}

pub fn config(host: &str, anchor: &str, now: i64) -> Config {
    Config {
        server_name: ServerName::parse(host.as_bytes()).unwrap_or_else(|_| panic!("host")),
        anchors: anchors(anchor),
        now: UnixTime(now),
    }
}

/// A client for test.example with the test CA, and its first ClientHello message.
pub fn client(seed: u8) -> (Client, Vec<u8>) {
    let mut client = Client::with_random(config("test.example", certs::CA, NOW), &mut FixedRandom::new(seed)).unwrap_or_else(|_| panic!("client"));
    let hello = handshake_from_records(client.output());
    let n = client.output().len();
    client.consume_output(n);
    (client, hello)
}

/// Records of a byte stream: (type, body). Stops at an incomplete record.
pub fn records(mut data: &[u8]) -> Vec<(u8, Vec<u8>)> {
    let mut out = Vec::new();
    while data.len() >= 5 {
        let len = usize::from(data[3]) << 8 | usize::from(data[4]);
        if data.len() < 5 + len {
            break;
        }
        out.push((data[0], data[5..5 + len].to_vec()));
        data = &data[5 + len..];
    }
    out
}

/// The concatenated bodies of plaintext handshake records.
pub fn handshake_from_records(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    for (ty, body) in records(data) {
        if ty == content::HANDSHAKE {
            out.extend_from_slice(&body);
        }
    }
    out
}

pub fn plain(ty: u8, body: &[u8]) -> Vec<u8> {
    let mut r = alloc::vec![ty, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
    r.extend_from_slice(body);
    r
}

/// What a ClientHello offered (RFC 8446 4.1.2), as the test server reads it.
#[derive(Default)]
pub struct Hello {
    pub legacy_version: u16,
    pub random: Vec<u8>,
    pub session_id: Vec<u8>,
    pub suites: Vec<u16>,
    pub compression: Vec<u8>,
    /// (type, data) in order.
    pub extensions: Vec<(u16, Vec<u8>)>,
}

impl Hello {
    pub fn parse(msg: &[u8]) -> Option<Hello> {
        let mut r = Reader::new(msg);
        if r.u8().ok()? != kind::CLIENT_HELLO {
            return None;
        }
        let mut b = Reader::new(r.vec24().ok()?);
        r.finish().ok()?;
        let mut h = Hello { legacy_version: b.u16().ok()?, random: b.bytes(32).ok()?.to_vec(), ..Hello::default() };
        h.session_id = b.vec8().ok()?.to_vec();
        h.suites = b.vec16().ok()?.chunks(2).map(|c| u16::from(c[0]) << 8 | u16::from(c[1])).collect();
        h.compression = b.vec8().ok()?.to_vec();
        let mut e = Reader::new(b.vec16().ok()?);
        b.finish().ok()?;
        while !e.is_empty() {
            let ty = e.u16().ok()?;
            h.extensions.push((ty, e.vec16().ok()?.to_vec()));
        }
        Some(h)
    }

    pub fn ext(&self, ty: u16) -> Option<&[u8]> {
        self.extensions.iter().find(|e| e.0 == ty).map(|e| e.1.as_slice())
    }

    /// The (group, key_exchange) entries of key_share.
    pub fn shares(&self) -> Vec<(u16, Vec<u8>)> {
        let mut out = Vec::new();
        if let Some(data) = self.ext(51) {
            let mut r = Reader::new(data);
            if let Ok(list) = r.vec16() {
                let mut l = Reader::new(list);
                while let (Ok(g), Ok(k)) = (l.u16(), l.vec16()) {
                    out.push((g, k.to_vec()));
                }
            }
        }
        out
    }
}

pub fn ext(w: &mut Writer<'_>, ty: u16, data: &[u8]) {
    w.u16(ty);
    let s = w.begin(2);
    w.bytes(data);
    w.end(s).ok();
}

/// The server's behaviour.
pub struct Options {
    pub suite: CipherSuite,
    /// The group the server insists on; a HelloRetryRequest asks for it if the client
    /// sent no share for it.
    pub group: NamedGroup,
    pub cookie: Option<Vec<u8>>,
    pub alpn: Option<Vec<u8>>,
    pub request_certificate: bool,
    pub chain: Vec<Vec<u8>>,
    pub seed: Vec<u8>,
    pub scheme: u16,
    /// Whether EncryptedExtensions acknowledges server_name (RFC 6066 3).
    pub sni_ack: bool,
}

impl Default for Options {
    fn default() -> Options {
        Options {
            suite: CipherSuite::ChaCha20Poly1305Sha256,
            group: NamedGroup::X25519,
            cookie: None,
            alpn: Some(b"http/1.1".to_vec()),
            request_certificate: false,
            chain: alloc::vec![unhex(certs::LEAF)],
            seed: unhex(certs::LEAF_SEED),
            scheme: 0x0807,
            sni_ack: true,
        }
    }
}

pub const SERVER_X25519: [u8; 32] = [7; 32];
pub const SERVER_P256: [u8; 32] = [9; 32];

pub struct Server {
    pub opts: Options,
    pub transcript: Sha256,
    pub hello: Hello,
    pub hello_retry: bool,
    pub c_hs: Option<Secret<32>>,
    pub s_hs: Option<Secret<32>>,
    pub c_ap: Option<Secret<32>>,
    pub s_ap: Option<Secret<32>>,
    handshake: Option<Secret<32>>,
    /// Server to client.
    pub write: Option<Keys>,
    /// Client to server.
    pub read: Option<Keys>,
}

impl Server {
    pub fn new(opts: Options) -> Server {
        Server {
            opts,
            transcript: Sha256::new(),
            hello: Hello::default(),
            hello_retry: false,
            c_hs: None,
            s_hs: None,
            c_ap: None,
            s_ap: None,
            handshake: None,
            write: None,
            read: None,
        }
    }

    /// A ServerHello-shaped message: random, session id, suite, extensions.
    pub fn hello_message(random: &[u8], session_id: &[u8], suite: u16, extensions: &[u8]) -> Vec<u8> {
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        w.u16(proto::LEGACY_VERSION);
        w.bytes(random);
        let s = w.begin(1);
        w.bytes(session_id);
        w.end(s).ok();
        w.u16(suite);
        w.u8(0);
        let s = w.begin(2);
        w.bytes(extensions);
        w.end(s).ok();
        proto::handshake(kind::SERVER_HELLO, &body)
    }

    /// Reads a ClientHello. Returns a HelloRetryRequest if the client sent no share
    /// for the server's group (and none was sent yet), else `None`.
    pub fn client_hello(&mut self, msg: &[u8]) -> Option<Vec<u8>> {
        self.hello = Hello::parse(msg)?;
        self.transcript.update(msg);
        let group = proto::group_code(self.opts.group);
        if self.hello_retry || self.hello.shares().iter().any(|s| s.0 == group) {
            return None;
        }
        let mut exts = Vec::new();
        let mut w = Writer::new(&mut exts);
        ext(&mut w, 43, &[3, 4]);
        ext(&mut w, 51, &group.to_be_bytes());
        if let Some(c) = &self.opts.cookie {
            let mut v = alloc::vec![(c.len() >> 8) as u8, c.len() as u8];
            v.extend_from_slice(c);
            ext(&mut w, 44, &v);
        }
        let hrr = Self::hello_message(&proto::HRR_RANDOM, &self.hello.session_id, proto::suite_code(self.opts.suite), &exts);
        let h = self.transcript.current();
        self.transcript = Sha256::new();
        self.transcript.update(&[kind::MESSAGE_HASH, 0, 0, 32]);
        self.transcript.update(&h);
        self.transcript.update(&hrr);
        self.hello_retry = true;
        Some(hrr)
    }

    /// The server's key share for its group.
    pub fn public_share(&self) -> Vec<u8> {
        match self.opts.group {
            NamedGroup::X25519 => crypto::x25519_public(&Secret::from_slice(&SERVER_X25519)).map(|k| k.to_vec()).unwrap_or_default(),
            NamedGroup::Secp256r1 => crypto::p256_public(&Secret::from_slice(&SERVER_P256)).map(|k| k.to_vec()).unwrap_or_default(),
        }
    }

    /// The standard ServerHello extensions: supported_versions and the key share.
    pub fn server_hello_extensions(&self) -> Vec<u8> {
        let mut exts = Vec::new();
        let mut w = Writer::new(&mut exts);
        ext(&mut w, 43, &[3, 4]);
        let share = self.public_share();
        let mut ks = proto::group_code(self.opts.group).to_be_bytes().to_vec();
        ks.extend_from_slice(&(share.len() as u16).to_be_bytes());
        ks.extend_from_slice(&share);
        ext(&mut w, 51, &ks);
        exts
    }

    pub fn server_hello(&self) -> Vec<u8> {
        Self::hello_message(&[0x5a; 32], &self.hello.session_id, proto::suite_code(self.opts.suite), &self.server_hello_extensions())
    }

    /// Takes `sh` into the transcript and derives the handshake keys from the
    /// client's share for the server's group.
    pub fn accept_server_hello(&mut self, sh: &[u8]) {
        self.transcript.update(sh);
        let group = proto::group_code(self.opts.group);
        let share = self.hello.shares().into_iter().find(|s| s.0 == group).map(|s| s.1).unwrap_or_default();
        let shared = match self.opts.group {
            NamedGroup::X25519 => {
                let mut p = [0u8; 32];
                if share.len() == 32 {
                    p.copy_from_slice(&share);
                }
                crypto::x25519(&Secret::from_slice(&SERVER_X25519), &p)
            }
            NamedGroup::Secp256r1 => {
                let mut p = [0u8; 65];
                if share.len() == 65 {
                    p.copy_from_slice(&share);
                }
                crypto::p256_ecdh(&Secret::from_slice(&SERVER_P256), &p)
            }
        };
        let Ok(shared) = shared else { return };
        let hash = self.transcript.current();
        let hs = proto::handshake_secret(&shared.0);
        let c = proto::derive_secret(&hs, b"c hs traffic", &hash);
        let s = proto::derive_secret(&hs, b"s hs traffic", &hash);
        self.write = Some(Keys::new(self.opts.suite, &s));
        self.read = Some(Keys::new(self.opts.suite, &c));
        self.c_hs = Some(c);
        self.s_hs = Some(s);
        self.handshake = Some(hs);
    }

    pub fn encrypted_extensions(&self) -> Vec<u8> {
        let mut exts = Vec::new();
        let mut w = Writer::new(&mut exts);
        if let Some(a) = &self.opts.alpn {
            let mut v = Vec::new();
            v.extend_from_slice(&((a.len() + 1) as u16).to_be_bytes());
            v.push(a.len() as u8);
            v.extend_from_slice(a);
            ext(&mut w, proto::ext::ALPN, &v);
        }
        if self.opts.sni_ack {
            ext(&mut w, proto::ext::SERVER_NAME, &[]);
        }
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        let s = w.begin(2);
        w.bytes(&exts);
        w.end(s).ok();
        proto::handshake(kind::ENCRYPTED_EXTENSIONS, &body)
    }

    pub fn certificate_request(&self) -> Vec<u8> {
        // context empty; signature_algorithms { ed25519 }
        proto::handshake(kind::CERTIFICATE_REQUEST, &[0, 0, 8, 0, 13, 0, 4, 0, 2, 8, 7])
    }

    pub fn certificate(&self) -> Vec<u8> {
        let mut body = Vec::new();
        let mut w = Writer::new(&mut body);
        w.u8(0);
        let list = w.begin(3);
        for c in &self.opts.chain {
            let e = w.begin(3);
            w.bytes(c);
            w.end(e).ok();
            w.u16(0);
        }
        w.end(list).ok();
        proto::handshake(kind::CERTIFICATE, &body)
    }

    /// CertificateVerify over the current transcript (RFC 8446 4.4.3), Ed25519.
    pub fn certificate_verify(&self) -> Vec<u8> {
        let mut signed = alloc::vec![0x20u8; 64];
        signed.extend_from_slice(proto::SERVER_CV_CONTEXT);
        signed.push(0);
        signed.extend_from_slice(&self.transcript.current());
        let mut sig = [0u8; 64];
        let mut seed = [0u8; 32];
        seed.copy_from_slice(&self.opts.seed[..32]);
        // SAFETY: `seed` has 32 bytes and `sig` 64, as slopcrypto.h declares for
        // Ed25519; `signed` is valid for its length.
        unsafe { slop_ed25519_sign(seed.as_ptr(), signed.as_ptr().cast(), signed.len(), sig.as_mut_ptr()) };
        let mut body = self.opts.scheme.to_be_bytes().to_vec();
        body.extend_from_slice(&[0, 64]);
        body.extend_from_slice(&sig);
        proto::handshake(kind::CERTIFICATE_VERIFY, &body)
    }

    pub fn finished(&self) -> Vec<u8> {
        let hash = self.transcript.current();
        let v = self.s_hs.as_ref().map(|s| proto::verify_data(s, &hash)).unwrap_or([0; 32]);
        proto::handshake(kind::FINISHED, &v)
    }

    /// Adds a message the server sends to the transcript.
    pub fn sent(&mut self, msg: &[u8]) {
        self.transcript.update(msg);
    }

    /// The whole encrypted flight as messages, each added to the transcript in turn.
    pub fn flight(&mut self) -> Vec<Vec<u8>> {
        let mut out = Vec::new();
        let ee = self.encrypted_extensions();
        self.sent(&ee);
        out.push(ee);
        if self.opts.request_certificate {
            let cr = self.certificate_request();
            self.sent(&cr);
            out.push(cr);
        }
        let ct = self.certificate();
        self.sent(&ct);
        out.push(ct);
        let cv = self.certificate_verify();
        self.sent(&cv);
        out.push(cv);
        let fin = self.finished();
        self.sent(&fin);
        out.push(fin);
        out
    }

    /// After the server's Finished is in the transcript: the application secrets.
    pub fn derive_application(&mut self) {
        let hash = self.transcript.current();
        let Some(hs) = self.handshake.as_ref() else { return };
        let master = proto::master_secret(hs);
        self.c_ap = Some(proto::derive_secret(&master, b"c ap traffic", &hash));
        self.s_ap = Some(proto::derive_secret(&master, b"s ap traffic", &hash));
    }

    /// One encrypted record (server to client) with the current write key.
    pub fn seal(&mut self, ty: u8, data: &[u8]) -> Vec<u8> {
        self.write.as_mut().map(|w| w.seal(ty, data)).unwrap_or_default()
    }

    /// Switches the server's write key to the application key.
    pub fn write_application(&mut self) {
        let suite = self.opts.suite;
        self.write = self.s_ap.as_ref().map(|s| Keys::new(suite, s));
    }

    /// Moves the server's sending side to its next application traffic secret (after
    /// it sent a KeyUpdate, 4.6.3).
    pub fn update_write(&mut self) {
        let next = self.s_ap.as_ref().map(proto::next_traffic_secret);
        let suite = self.opts.suite;
        self.write = next.as_ref().map(|s| Keys::new(suite, s));
        self.s_ap = next;
    }

    /// Moves the server's receiving side to the client's next application traffic
    /// secret (after the client's KeyUpdate).
    pub fn update_read(&mut self) {
        let next = self.c_ap.as_ref().map(proto::next_traffic_secret);
        let suite = self.opts.suite;
        self.read = next.as_ref().map(|s| Keys::new(suite, s));
        self.c_ap = next;
    }

    /// Reads the client's second flight (handshake key): an empty Certificate if one
    /// was requested, then Finished, checked against the transcript. Switches the
    /// read key to the client application key. Returns false on any mismatch.
    pub fn client_finished(&mut self, output: &[u8]) -> bool {
        let mut data = Vec::new();
        for (ty, body) in records(output) {
            if ty != content::APPLICATION_DATA {
                return false;
            }
            let header = [content::APPLICATION_DATA, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
            let Some(read) = self.read.as_mut() else { return false };
            match read.open(&header, &body) {
                Some((content::HANDSHAKE, m)) => data.extend_from_slice(&m),
                _ => return false,
            }
        }
        let mut expect = Vec::new();
        if self.opts.request_certificate {
            let cert = proto::handshake(kind::CERTIFICATE, &[0, 0, 0, 0]);
            self.transcript.update(&cert);
            expect.extend_from_slice(&cert);
        }
        let hash = self.transcript.current();
        let Some(c_hs) = self.c_hs.as_ref() else { return false };
        let fin = proto::handshake(kind::FINISHED, &proto::verify_data(c_hs, &hash));
        self.transcript.update(&fin);
        expect.extend_from_slice(&fin);
        let suite = self.opts.suite;
        self.read = self.c_ap.as_ref().map(|s| Keys::new(suite, s));
        data == expect
    }

    /// Decrypts every record of `output` with the client's current key (application
    /// data and alerts), returning (inner type, content) pairs; `None` on a failure.
    pub fn open_client(&mut self, output: &[u8]) -> Option<Vec<(u8, Vec<u8>)>> {
        let mut out = Vec::new();
        for (ty, body) in records(output) {
            if ty != content::APPLICATION_DATA {
                out.push((ty, body));
                continue;
            }
            let header = [content::APPLICATION_DATA, 3, 3, (body.len() >> 8) as u8, body.len() as u8];
            out.push(self.read.as_mut()?.open(&header, &body)?);
        }
        Some(out)
    }
}

/// A complete handshake: the client connected, the server holds the application keys
/// (write: server application key; read: client application key).
pub fn connect(opts: Options, seed: u8) -> Option<(Client, Server)> {
    let (mut client, hello) = client(seed);
    let mut server = Server::new(opts);
    if let Some(hrr) = server.client_hello(&hello) {
        client.receive(&plain(content::HANDSHAKE, &hrr)).ok()?;
        let hello2 = handshake_from_records(client.output());
        let n = client.output().len();
        client.consume_output(n);
        if server.client_hello(&hello2).is_some() {
            return None;
        }
    }
    let sh = server.server_hello();
    server.accept_server_hello(&sh);
    client.receive(&plain(content::HANDSHAKE, &sh)).ok()?;
    let flight = server.flight();
    let mut joined = Vec::new();
    for m in &flight {
        joined.extend_from_slice(m);
    }
    let record = server.seal(content::HANDSHAKE, &joined);
    client.receive(&record).ok()?;
    server.derive_application();
    let out = client.output().to_vec();
    client.consume_output(out.len());
    if !server.client_finished(&out) {
        return None;
    }
    server.write_application();
    Some((client, server))
}
