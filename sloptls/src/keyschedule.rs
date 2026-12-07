//! The TLS 1.3 key schedule (RFC 8446 section 7) for the SHA-256 cipher suites.
//!
//! Without a PSK (no resumption, owners' decision) the schedule is:
//!
//! ```text
//! early      = HKDF-Extract(salt = 0, IKM = 0)                               7.1
//! handshake  = HKDF-Extract(Derive-Secret(early, "derived", ""), ECDHE)
//! c/s hs     = Derive-Secret(handshake, "c hs traffic"/"s hs traffic", CH..SH)
//! master     = HKDF-Extract(Derive-Secret(handshake, "derived", ""), 0)
//! c/s ap 0   = Derive-Secret(master, "c ap traffic"/"s ap traffic", CH..server Fin)
//! key, iv    = HKDF-Expand-Label(secret, "key"/"iv", "", 16 or 32 / 12)      7.3
//! finished   = HKDF-Expand-Label(secret, "finished", "", 32)                  4.4.4
//! next       = HKDF-Expand-Label(ap secret N, "traffic upd", "", 32)         7.2
//! ```
//!
//! "0" is 32 zero bytes. The exporter and resumption secrets are not derived (nothing
//! uses them). Every intermediate secret is a [`Secret`] and is wiped when dropped.

use crate::crypto::{self, CryptoFailure, Secret};

pub const HASH_LEN: usize = 32;

/// SHA-256 of the empty string, the "Messages" of `Derive-Secret(., "derived", "")`.
pub fn empty_hash() -> [u8; 32] {
    crypto::sha256(&[])
}

/// HKDF-Expand-Label(secret, label, context, out.len()) (RFC 8446 7.1): `label`
/// without the "tls13 " prefix, at most 32 bytes here; `context` at most 32 bytes.
pub fn expand_label(secret: &[u8; 32], label: &[u8], context: &[u8], out: &mut [u8]) -> Result<(), CryptoFailure> {
    // struct { uint16 length; opaque label<7..255>; opaque context<0..255>; }
    let mut info = [0u8; 2 + 1 + 6 + 32 + 1 + 32];
    if label.len() > 32 || context.len() > 32 || out.len() > usize::from(u16::MAX) {
        return Err(CryptoFailure);
    }
    let n = out.len() as u16;
    info[..2].copy_from_slice(&n.to_be_bytes());
    info[2] = (6 + label.len()) as u8;
    info[3..9].copy_from_slice(b"tls13 ");
    info[9..9 + label.len()].copy_from_slice(label);
    let at = 9 + label.len();
    info[at] = context.len() as u8;
    info[at + 1..at + 1 + context.len()].copy_from_slice(context);
    crypto::hkdf_expand(secret, &info[..at + 1 + context.len()], out)
}

/// Derive-Secret(secret, label, Messages) = HKDF-Expand-Label(secret, label,
/// Transcript-Hash(Messages), 32), given the transcript hash.
pub fn derive_secret(secret: &[u8; 32], label: &[u8], transcript_hash: &[u8; 32]) -> Result<Secret<32>, CryptoFailure> {
    let mut out = Secret::<32>::zero();
    expand_label(secret, label, transcript_hash, &mut out.0)?;
    Ok(out)
}

/// The early secret without a PSK: HKDF-Extract(0, 0).
pub fn early_secret() -> Result<Secret<32>, CryptoFailure> {
    crypto::hkdf_extract(&[0; 32], &[0; 32])
}

/// HKDF-Extract(Derive-Secret(previous, "derived", ""), ikm): the handshake secret
/// (ikm = the (EC)DHE shared secret) and the master secret (ikm = 0).
pub fn next_stage(previous: &Secret<32>, ikm: &[u8; 32]) -> Result<Secret<32>, CryptoFailure> {
    let salt = derive_secret(&previous.0, b"derived", &empty_hash())?;
    crypto::hkdf_extract(&salt.0, ikm)
}

/// The handshake secret for an (EC)DHE shared secret.
pub fn handshake_secret(shared: &Secret<32>) -> Result<Secret<32>, CryptoFailure> {
    let early = early_secret()?;
    next_stage(&early, &shared.0)
}

/// The master secret from the handshake secret.
pub fn master_secret(handshake: &Secret<32>) -> Result<Secret<32>, CryptoFailure> {
    next_stage(handshake, &[0; 32])
}

/// application_traffic_secret_N+1 (RFC 8446 7.2).
pub fn next_traffic_secret(secret: &Secret<32>) -> Result<Secret<32>, CryptoFailure> {
    let mut out = Secret::<32>::zero();
    expand_label(&secret.0, b"traffic upd", &[], &mut out.0)?;
    Ok(out)
}

/// finished_key = HKDF-Expand-Label(BaseKey, "finished", "", 32) (RFC 8446 4.4.4).
pub fn finished_key(base: &Secret<32>) -> Result<Secret<32>, CryptoFailure> {
    let mut out = Secret::<32>::zero();
    expand_label(&base.0, b"finished", &[], &mut out.0)?;
    Ok(out)
}

/// verify_data = HMAC(finished_key, Transcript-Hash(Handshake Context, Certificate*,
/// CertificateVerify*)).
pub fn verify_data(base: &Secret<32>, transcript_hash: &[u8; 32]) -> Result<[u8; 32], CryptoFailure> {
    let key = finished_key(base)?;
    Ok(crypto::hmac_sha256(&key.0, transcript_hash))
}

/// The write key (in the first `key_len` bytes) and IV of a traffic secret (7.3).
pub struct TrafficKeys {
    pub key: Secret<32>,
    pub iv: Secret<12>,
}

pub fn traffic_keys(secret: &Secret<32>, key_len: usize) -> Result<TrafficKeys, CryptoFailure> {
    let mut keys = TrafficKeys { key: Secret::zero(), iv: Secret::zero() };
    expand_label(&secret.0, b"key", &[], &mut keys.key.0[..key_len])?;
    expand_label(&secret.0, b"iv", &[], &mut keys.iv.0)?;
    Ok(keys)
}
