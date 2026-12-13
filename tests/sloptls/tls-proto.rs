//! The scripted test server's own copy of every TLS 1.3 protocol constant, and its own
//! key schedule and record protection (Stage 8 #13 part 4, D-117).
//!
//! Written from RFC 8446 (sections 4, 5.1 to 5.4, 7.1 to 7.3; appendix B.3) and RFC 7301,
//! independently of sloptls's `message`, `record`, `keyschedule`, `extension` and
//! `suite` modules, which the server does not use: a wrong constant or label in the
//! library is then not mirrored by the server, and the scripted-server tests catch it.
//! Only the primitives (SHA-256, HMAC and HKDF with SHA-256, AES-128-GCM,
//! ChaCha20-Poly1305) come from slopcrypto through `sloptls::crypto`; slopcrypto has
//! its own official test vectors. Each value below names the RFC section it is from.

#![allow(dead_code)]

use alloc::vec::Vec;

use sloptls::crypto::{self, Aead, Secret};
use sloptls::suite::{CipherSuite, NamedGroup};

/// ContentType (RFC 8446 5.1).
pub mod content {
    pub const CHANGE_CIPHER_SPEC: u8 = 20;
    pub const ALERT: u8 = 21;
    pub const HANDSHAKE: u8 = 22;
    pub const APPLICATION_DATA: u8 = 23;
}

/// HandshakeType (RFC 8446 4, B.3).
pub mod kind {
    pub const CLIENT_HELLO: u8 = 1;
    pub const SERVER_HELLO: u8 = 2;
    pub const NEW_SESSION_TICKET: u8 = 4;
    pub const END_OF_EARLY_DATA: u8 = 5;
    pub const ENCRYPTED_EXTENSIONS: u8 = 8;
    pub const CERTIFICATE: u8 = 11;
    pub const CERTIFICATE_REQUEST: u8 = 13;
    pub const CERTIFICATE_VERIFY: u8 = 15;
    pub const FINISHED: u8 = 20;
    pub const KEY_UPDATE: u8 = 24;
    pub const MESSAGE_HASH: u8 = 254;
}

/// ExtensionType (RFC 8446 4.2; RFC 6066 3 for server_name, RFC 7301 3.1 for ALPN,
/// RFC 8449 for record_size_limit).
pub mod ext {
    pub const SERVER_NAME: u16 = 0;
    pub const MAX_FRAGMENT_LENGTH: u16 = 1;
    pub const STATUS_REQUEST: u16 = 5;
    pub const SUPPORTED_GROUPS: u16 = 10;
    pub const SIGNATURE_ALGORITHMS: u16 = 13;
    pub const ALPN: u16 = 16;
    pub const RECORD_SIZE_LIMIT: u16 = 28;
    pub const PRE_SHARED_KEY: u16 = 41;
    pub const SUPPORTED_VERSIONS: u16 = 43;
    pub const COOKIE: u16 = 44;
    pub const SIGNATURE_ALGORITHMS_CERT: u16 = 50;
    pub const KEY_SHARE: u16 = 51;
}

/// ProtocolVersion values (RFC 8446 4.1.2, 4.2.1, 5.1).
pub const TLS13: u16 = 0x0304;
pub const LEGACY_VERSION: u16 = 0x0303;

/// CipherSuite values (RFC 8446 B.4).
pub const TLS_AES_128_GCM_SHA256: u16 = 0x1301;
pub const TLS_CHACHA20_POLY1305_SHA256: u16 = 0x1303;

/// NamedGroup values (RFC 8446 4.2.7).
pub const SECP256R1: u16 = 0x0017;
pub const X25519: u16 = 0x001d;

/// SignatureScheme ed25519 (RFC 8446 4.2.3).
pub const ED25519: u16 = 0x0807;

/// The ServerHello.random of a HelloRetryRequest: SHA-256 of "HelloRetryRequest"
/// (RFC 8446 4.1.3).
pub const HRR_RANDOM: [u8; 32] = [
    0xcf, 0x21, 0xad, 0x74, 0xe5, 0x9a, 0x61, 0x11, 0xbe, 0x1d, 0x8c, 0x02, 0x1e, 0x65, 0xb8, 0x91, 0xc2, 0xa2, 0x11, 0x16, 0x7a, 0xbb,
    0x8c, 0x5e, 0x07, 0x9e, 0x09, 0xe2, 0xc8, 0xa8, 0x33, 0x9c,
];

/// The last 8 bytes of a TLS 1.3 server's random when it negotiates TLS 1.2 or TLS 1.1
/// and below (RFC 8446 4.1.3: "DOWNGRD" and 01 or 00).
pub const DOWNGRADE_TLS12: [u8; 8] = [0x44, 0x4f, 0x57, 0x4e, 0x47, 0x52, 0x44, 0x01];
pub const DOWNGRADE_TLS11: [u8; 8] = [0x44, 0x4f, 0x57, 0x4e, 0x47, 0x52, 0x44, 0x00];

/// The context string of the server's CertificateVerify (RFC 8446 4.4.3).
pub const SERVER_CV_CONTEXT: &[u8] = b"TLS 1.3, server CertificateVerify";

/// The prefix of every HkdfLabel.label (RFC 8446 7.1).
const LABEL_PREFIX: &[u8] = b"tls13 ";

/// The wire code of a cipher suite and of a group (B.4, 4.2.7).
pub fn suite_code(s: CipherSuite) -> u16 {
    match s {
        CipherSuite::Aes128GcmSha256 => TLS_AES_128_GCM_SHA256,
        CipherSuite::ChaCha20Poly1305Sha256 => TLS_CHACHA20_POLY1305_SHA256,
    }
}

pub fn group_code(g: NamedGroup) -> u16 {
    match g {
        NamedGroup::X25519 => X25519,
        NamedGroup::Secp256r1 => SECP256R1,
    }
}

/// A Handshake structure: type, 24-bit length, body (RFC 8446 4).
pub fn handshake(kind: u8, body: &[u8]) -> Vec<u8> {
    let mut m = alloc::vec![kind, (body.len() >> 16) as u8, (body.len() >> 8) as u8, body.len() as u8];
    m.extend_from_slice(body);
    m
}

// ---------------------------------------------------------------- key schedule (7.1)

/// HKDF-Expand-Label(secret, label, context, length).
pub fn expand_label(secret: &[u8; 32], label: &[u8], context: &[u8], length: usize) -> Vec<u8> {
    let mut info = Vec::new();
    info.extend_from_slice(&(length as u16).to_be_bytes());
    info.push((LABEL_PREFIX.len() + label.len()) as u8);
    info.extend_from_slice(LABEL_PREFIX);
    info.extend_from_slice(label);
    info.push(context.len() as u8);
    info.extend_from_slice(context);
    let mut out = alloc::vec![0u8; length];
    crypto::hkdf_expand(secret, &info, &mut out).unwrap_or_else(|_| panic!("test server: HKDF-Expand"));
    out
}

fn to_secret(v: &[u8]) -> Secret<32> {
    Secret::from_slice(v)
}

/// Derive-Secret(secret, label, Messages), given Transcript-Hash(Messages).
pub fn derive_secret(secret: &Secret<32>, label: &[u8], transcript_hash: &[u8; 32]) -> Secret<32> {
    to_secret(&expand_label(&secret.0, label, transcript_hash, 32))
}

fn extract(salt: &[u8], ikm: &[u8]) -> Secret<32> {
    crypto::hkdf_extract(salt, ikm).unwrap_or_else(|_| panic!("test server: HKDF-Extract"))
}

/// The handshake secret for an (EC)DHE shared secret, without a PSK (7.1).
pub fn handshake_secret(shared: &[u8; 32]) -> Secret<32> {
    let early = extract(&[0; 32], &[0; 32]);
    let salt = derive_secret(&early, b"derived", &crypto::sha256(b""));
    extract(&salt.0, shared)
}

/// The master secret from the handshake secret (7.1).
pub fn master_secret(handshake: &Secret<32>) -> Secret<32> {
    let salt = derive_secret(handshake, b"derived", &crypto::sha256(b""));
    extract(&salt.0, &[0; 32])
}

/// application_traffic_secret_N+1 (7.2).
pub fn next_traffic_secret(secret: &Secret<32>) -> Secret<32> {
    to_secret(&expand_label(&secret.0, b"traffic upd", b"", 32))
}

/// Finished.verify_data (4.4.4).
pub fn verify_data(base: &Secret<32>, transcript_hash: &[u8; 32]) -> [u8; 32] {
    let key = expand_label(&base.0, b"finished", b"", 32);
    crypto::hmac_sha256(&key, transcript_hash)
}

// ---------------------------------------------------------------- records (5.2-5.4, 7.3)

/// One direction's record protection.
pub struct Keys {
    aead: Aead,
    key: [u8; 32],
    iv: [u8; 12],
    /// The next record's sequence number (5.3).
    pub seq: u64,
}

impl Keys {
    pub fn new(suite: CipherSuite, secret: &Secret<32>) -> Keys {
        let (aead, key_len) = match suite_code(suite) {
            TLS_AES_128_GCM_SHA256 => (Aead::Aes128Gcm, 16),
            _ => (Aead::ChaCha20Poly1305, 32),
        };
        let mut key = [0u8; 32];
        key[..key_len].copy_from_slice(&expand_label(&secret.0, b"key", b"", key_len));
        let mut iv = [0u8; 12];
        iv.copy_from_slice(&expand_label(&secret.0, b"iv", b"", 12));
        Keys { aead, key, iv, seq: 0 }
    }

    fn nonce(&self) -> [u8; 12] {
        let mut n = self.iv;
        for (i, b) in self.seq.to_be_bytes().iter().enumerate() {
            n[4 + i] ^= b;
        }
        n
    }

    /// A TLSCiphertext record: TLSInnerPlaintext(content, type, `padding` zeros), with
    /// legacy_record_version `version` in the header, which is the additional data.
    pub fn seal_with(&mut self, ty: u8, data: &[u8], padding: usize, version: u16) -> Vec<u8> {
        let mut text = data.to_vec();
        text.push(ty);
        text.resize(text.len() + padding, 0);
        let length = text.len() + 16;
        let v = version.to_be_bytes();
        let header = [content::APPLICATION_DATA, v[0], v[1], (length >> 8) as u8, length as u8];
        let mut tag = [0u8; 16];
        crypto::seal(self.aead, &self.key, &self.nonce(), &header, &mut text, &mut tag).unwrap_or_else(|_| panic!("test server: seal"));
        self.seq = self.seq.wrapping_add(1);
        let mut out = header.to_vec();
        out.extend_from_slice(&text);
        out.extend_from_slice(&tag);
        out
    }

    pub fn seal(&mut self, ty: u8, data: &[u8]) -> Vec<u8> {
        self.seal_with(ty, data, 0, LEGACY_VERSION)
    }

    /// Opens one record body with its header as additional data: (inner type, content).
    pub fn open(&mut self, header: &[u8; 5], body: &[u8]) -> Option<(u8, Vec<u8>)> {
        if body.len() < 17 {
            return None;
        }
        let mut text = body[..body.len() - 16].to_vec();
        let mut tag = [0u8; 16];
        tag.copy_from_slice(&body[body.len() - 16..]);
        crypto::open(self.aead, &self.key, &self.nonce(), header, &mut text, &tag).ok()?;
        self.seq = self.seq.wrapping_add(1);
        while text.last() == Some(&0) {
            text.pop();
        }
        let ty = text.pop()?;
        Some((ty, text))
    }
}
