//! Signature verification through C slopcrypto, the only crypto sloptls uses (D-094).
//!
//! This module holds every `unsafe` block of the crate: the calls into slopcrypto,
//! declared in `slopcrypto/rust/lib.rs` to match `slopcrypto.h`. slopcrypto returns 0
//! or -1 with errno: EINVAL means the key (or an argument) is unusable, EBADMSG that
//! the signature does not verify (D-110). Those are kept apart: EINVAL becomes
//! [`ErrorKind::InvalidPublicKey`], EBADMSG the caller's bad-signature error, any other
//! errno [`ErrorKind::CryptoFailure`]. Ed25519 verification returns 1 or 0 (D-066)
//! and cannot tell a bad key from a bad signature.

use sloplibc::ffi;

use crate::algorithm::{Hash, PublicKey, SignatureAlgorithm};
use crate::der::{self, tag, Reader};
use crate::error::ErrorKind;

/// Converts a DER `ECDSA-Sig-Value ::= SEQUENCE { r INTEGER, s INTEGER }` (RFC 5480
/// section 2.2, RFC 8446 4.2.3) into the fixed-width r || s that slopcrypto takes:
/// strict DER, r and s non-negative and minimal, each at most `width` bytes after the
/// sign byte is removed, left-padded with zeros. Anything else is a bad signature.
pub fn ecdsa_signature(der_sig: &[u8], width: usize, out: &mut [u8]) -> Result<(), ErrorKind> {
    let bad = |_| ErrorKind::BadSignature;
    if out.len() != 2 * width {
        return Err(ErrorKind::CryptoFailure);
    }
    let seq = der::single(der_sig, tag::SEQUENCE).map_err(bad)?;
    let mut r = Reader::new(seq.content);
    for half in 0..2 {
        let value = der::unsigned_integer(r.content(tag::INTEGER).map_err(bad)?).map_err(bad)?;
        if value.len() > width {
            return Err(ErrorKind::BadSignature);
        }
        let slot = &mut out[half * width..(half + 1) * width];
        slot.fill(0);
        slot[width - value.len()..].copy_from_slice(value);
    }
    r.finish().map_err(bad)
}

fn result(status: i32, bad: ErrorKind) -> Result<(), ErrorKind> {
    if status == 0 {
        return Ok(());
    }
    match ffi::errno() {
        ffi::EINVAL => Err(ErrorKind::InvalidPublicKey),
        ffi::EBADMSG => Err(bad),
        _ => Err(ErrorKind::CryptoFailure),
    }
}

fn rsa(pss: bool, modulus: &[u8], exponent: &[u8], hash: Hash, message: &[u8], signature: &[u8], bad: ErrorKind) -> Result<(), ErrorKind> {
    let f = if pss { slopcrypto::slop_rsa_pss_verify } else { slopcrypto::slop_rsa_pkcs1_v15_verify };
    // SAFETY: every pointer comes from a live slice and is passed with that slice's
    // length; slopcrypto only reads them during the call (D-110: verification only
    // reads, inputs may overlap) and keeps no reference afterwards.
    let status = unsafe {
        f(
            modulus.as_ptr(),
            modulus.len(),
            exponent.as_ptr(),
            exponent.len(),
            hash.slop_id(),
            message.as_ptr().cast(),
            message.len(),
            signature.as_ptr(),
            signature.len(),
        )
    };
    result(status, bad)
}

fn ecdsa_p256(key: &[u8], message: &[u8], sig: &[u8; 64], bad: ErrorKind) -> Result<(), ErrorKind> {
    if key.len() != 65 {
        return Err(ErrorKind::InvalidPublicKey);
    }
    // SAFETY: `key` is 65 bytes and `sig` 64, the sizes slopcrypto.h declares
    // (SLOP_P256_PUBLIC_KEY_SIZE, SLOP_ECDSA_P256_SIGNATURE_SIZE); `message` is valid
    // for its length. slopcrypto only reads them during the call.
    let status = unsafe { slopcrypto::slop_ecdsa_p256_sha256_verify(key.as_ptr(), message.as_ptr().cast(), message.len(), sig.as_ptr()) };
    result(status, bad)
}

fn ecdsa_p384(key: &[u8], message: &[u8], sig: &[u8; 96], bad: ErrorKind) -> Result<(), ErrorKind> {
    if key.len() != 97 {
        return Err(ErrorKind::InvalidPublicKey);
    }
    // SAFETY: `key` is 97 bytes and `sig` 96 (SLOP_P384_PUBLIC_KEY_SIZE,
    // SLOP_ECDSA_P384_SIGNATURE_SIZE); `message` is valid for its length; read only.
    let status = unsafe { slopcrypto::slop_ecdsa_p384_sha384_verify(key.as_ptr(), message.as_ptr().cast(), message.len(), sig.as_ptr()) };
    result(status, bad)
}

fn ed25519(key: &[u8], message: &[u8], sig: &[u8], bad: ErrorKind) -> Result<(), ErrorKind> {
    if key.len() != 32 || sig.len() != 64 {
        return Err(bad);
    }
    // SAFETY: `key` is 32 bytes and `sig` 64 (SLOP_ED25519_PUBLIC_KEY_SIZE,
    // SLOP_ED25519_SIGNATURE_SIZE); `message` is valid for its length; read only.
    let valid = unsafe { slopcrypto::slop_ed25519_verify(key.as_ptr(), message.as_ptr().cast(), message.len(), sig.as_ptr()) };
    if valid == 1 {
        Ok(())
    } else {
        Err(bad)
    }
}

/// Verifies `signature` over `message` with `key` under `algorithm`, the algorithm of
/// a certificate signature (an X.509 signatureValue: ECDSA in DER). The algorithm must
/// fit the key: RSA algorithms an RSA key, ECDSA with SHA-256 a P-256 key and with
/// SHA-384 a P-384 key (D-110 answer 3), Ed25519 an Ed25519 key.
pub fn verify(algorithm: SignatureAlgorithm, key: &PublicKey<'_>, message: &[u8], signature: &[u8], bad: ErrorKind) -> Result<(), ErrorKind> {
    match (algorithm, key) {
        (SignatureAlgorithm::RsaPkcs1(h), PublicKey::Rsa { modulus, exponent }) => rsa(false, modulus, exponent, h, message, signature, bad),
        (SignatureAlgorithm::RsaPss(h), PublicKey::Rsa { modulus, exponent }) => rsa(true, modulus, exponent, h, message, signature, bad),
        (SignatureAlgorithm::EcdsaSha256, PublicKey::P256(k)) => {
            let mut sig = [0u8; 64];
            ecdsa_signature(signature, 32, &mut sig).map_err(|_| bad)?;
            ecdsa_p256(k, message, &sig, bad)
        }
        (SignatureAlgorithm::EcdsaSha384, PublicKey::P384(k)) => {
            let mut sig = [0u8; 96];
            ecdsa_signature(signature, 48, &mut sig).map_err(|_| bad)?;
            ecdsa_p384(k, message, &sig, bad)
        }
        (SignatureAlgorithm::Ed25519, PublicKey::Ed25519(k)) => ed25519(k, message, signature, bad),
        _ => Err(ErrorKind::AlgorithmKeyMismatch),
    }
}

/// Asks slopcrypto whether a key is usable, without any arithmetic on it. slopcrypto has
/// no key-check function, but its verification functions check the key before the
/// signature (D-110): an EC verification with r = s = 0 gives EINVAL for a malformed or
/// off-curve key and EBADMSG (r out of range) otherwise; an RSA verification with an
/// empty signature gives EINVAL for a key outside slopcrypto's rules (encoding, 2,048 to
/// 4,096 bits, odd modulus, exponent 65537) and EBADMSG (wrong signature length)
/// otherwise. The owners' size and exponent rules are also checked by
/// [`PublicKey::check_policy`] with their own error kinds; the even modulus is the case
/// only slopcrypto catches. Ed25519 keys cannot be checked apart from a signature.
pub fn check_key(key: &PublicKey<'_>) -> Result<(), ErrorKind> {
    let outcome = match key {
        PublicKey::P256(k) => ecdsa_p256(k, &[], &[0; 64], ErrorKind::BadSignature),
        PublicKey::P384(k) => ecdsa_p384(k, &[], &[0; 96], ErrorKind::BadSignature),
        PublicKey::Rsa { modulus, exponent } => rsa(true, modulus, exponent, Hash::Sha256, &[], &[], ErrorKind::BadSignature),
        PublicKey::Ed25519(_) => return Ok(()),
    };
    match outcome {
        Err(ErrorKind::BadSignature) => Ok(()),
        Ok(()) => Err(ErrorKind::CryptoFailure),
        Err(e) => Err(e),
    }
}
