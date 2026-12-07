//! Signature algorithm identifiers and subject public keys.
//!
//! Signature algorithms (the `AlgorithmIdentifier` of RFC 5280 4.1.1.2), with the
//! parameter rules of the documents that define them:
//! - sha{256,384,512}WithRSAEncryption: parameters NULL or absent (RFC 4055 section 5:
//!   "MUST be NULL"; "implementations MUST accept the parameters being absent").
//! - id-RSASSA-PSS: parameters present (RFC 4055 section 3.1) and inside the owners'
//!   policy (D-110 answer 5): hashAlgorithm SHA-256/384/512 present, maskGenAlgorithm
//!   MGF1 with the same hash present, saltLength equal to the hash length, trailerField
//!   absent (its only value is the default, which DER omits).
//! - ecdsa-with-SHA256/384: parameters absent (RFC 5758 section 3.2).
//! - Ed25519: parameters absent (RFC 8410 section 3).
//! - SHA-1 in any form: [`ErrorKind::Sha1Signature`]; anything else:
//!   [`ErrorKind::UnsupportedSignatureAlgorithm`].
//!
//! Public keys (`SubjectPublicKeyInfo`):
//! - rsaEncryption with NULL parameters (RFC 4055 section 1.2) and an RSAPublicKey
//!   (RFC 8017 A.1.1) of positive minimal INTEGERs. Size and exponent are checked by
//!   [`PublicKey::check_policy`], not here, so a certificate with a small key still
//!   parses (RFC 8448's 1,024-bit key is needed by part 4's tests).
//! - id-ecPublicKey with a namedCurve of secp256r1 or secp384r1 (RFC 5480 2.1.1) and
//!   an uncompressed point of the curve's length.
//! - Ed25519 with absent parameters and a 32-byte key (RFC 8410 section 4).

use crate::der::{self, tag, Reader};
use crate::error::ErrorKind;
use crate::oid;

/// The hash functions certificate signatures may use.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Hash {
    Sha256,
    Sha384,
    Sha512,
}

impl Hash {
    pub fn length(self) -> usize {
        match self {
            Hash::Sha256 => 32,
            Hash::Sha384 => 48,
            Hash::Sha512 => 64,
        }
    }

    /// The `SLOP_HASH_*` value of slopcrypto.h.
    pub(crate) fn slop_id(self) -> i32 {
        match self {
            Hash::Sha256 => 1,
            Hash::Sha384 => 2,
            Hash::Sha512 => 3,
        }
    }
}

/// An accepted certificate signature algorithm.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SignatureAlgorithm {
    RsaPkcs1(Hash),
    RsaPss(Hash),
    /// ECDSA with SHA-256: only valid with a P-256 key.
    EcdsaSha256,
    /// ECDSA with SHA-384: only valid with a P-384 key.
    EcdsaSha384,
    Ed25519,
}

/// Splits an AlgorithmIdentifier (`SEQUENCE { OID, parameters ANY OPTIONAL }`, already
/// read as one TLV) into its OID and its optional parameters TLV.
fn split_algorithm(content: &[u8]) -> Result<(&[u8], Option<der::Tlv<'_>>), ErrorKind> {
    let mut r = Reader::new(content);
    let id = der::oid(r.content(tag::OID)?)?;
    let params = if r.is_empty() { None } else { Some(r.read_any()?) };
    r.finish()?;
    Ok((id, params))
}

fn is_null(params: &Option<der::Tlv<'_>>) -> bool {
    matches!(params, Some(t) if t.tag == tag::NULL && t.content.is_empty())
}

/// NULL or absent parameters; NULL with content is a DER error.
fn null_or_absent(params: &Option<der::Tlv<'_>>) -> Result<(), ErrorKind> {
    match params {
        None => Ok(()),
        Some(t) if t.tag == tag::NULL => Ok(der::null(t.content)?),
        Some(_) => Err(ErrorKind::Malformed("algorithm parameters")),
    }
}

fn absent(params: &Option<der::Tlv<'_>>) -> Result<(), ErrorKind> {
    match params {
        None => Ok(()),
        Some(_) => Err(ErrorKind::Malformed("algorithm parameters")),
    }
}

/// A hash AlgorithmIdentifier inside RSASSA-PSS parameters (RFC 4055 section 2.1:
/// parameters NULL or absent, both accepted).
fn pss_hash(content: &[u8]) -> Result<Hash, ErrorKind> {
    let (id, params) = split_algorithm(content)?;
    null_or_absent(&params)?;
    match id {
        oid::SHA256 => Ok(Hash::Sha256),
        oid::SHA384 => Ok(Hash::Sha384),
        oid::SHA512 => Ok(Hash::Sha512),
        oid::SHA1 => Err(ErrorKind::Sha1Signature),
        _ => Err(ErrorKind::PssParameters),
    }
}

/// RSASSA-PSS-params (RFC 8017 appendix A.2.3) within the owners' policy.
fn pss_params(params: &Option<der::Tlv<'_>>) -> Result<Hash, ErrorKind> {
    let Some(params) = params else {
        return Err(ErrorKind::Malformed("RSASSA-PSS parameters missing"));
    };
    if params.tag != tag::SEQUENCE {
        return Err(ErrorKind::Malformed("RSASSA-PSS parameters"));
    }
    let mut r = Reader::new(params.content);
    // hashAlgorithm [0] DEFAULT sha1: absent means SHA-1.
    let hash = match r.optional(tag::context_constructed(0))? {
        None => return Err(ErrorKind::Sha1Signature),
        Some(t) => pss_hash(der::single(t.content, tag::SEQUENCE)?.content)?,
    };
    // maskGenAlgorithm [1] DEFAULT mgf1SHA1: absent means MGF1 with SHA-1.
    match r.optional(tag::context_constructed(1))? {
        None => return Err(ErrorKind::PssParameters),
        Some(t) => {
            let mgf = der::single(t.content, tag::SEQUENCE)?;
            let (id, inner) = split_algorithm(mgf.content)?;
            if id != oid::MGF1 {
                return Err(ErrorKind::PssParameters);
            }
            let Some(inner) = inner else {
                return Err(ErrorKind::Malformed("MGF1 parameters missing"));
            };
            if inner.tag != tag::SEQUENCE {
                return Err(ErrorKind::Malformed("MGF1 parameters"));
            }
            if pss_hash(inner.content)? != hash {
                return Err(ErrorKind::PssParameters);
            }
        }
    }
    // saltLength [2] DEFAULT 20: no accepted hash is 20 bytes long.
    match r.optional(tag::context_constructed(2))? {
        None => return Err(ErrorKind::PssParameters),
        Some(t) => {
            let salt = der::small_unsigned(der::single(t.content, tag::INTEGER)?.content)?;
            if salt != hash.length() as u64 {
                return Err(ErrorKind::PssParameters);
            }
        }
    }
    // trailerField [3] DEFAULT trailerFieldBC(1): DER omits the default, and no other
    // value is defined, so any trailerField is refused.
    if r.optional(tag::context_constructed(3))?.is_some() {
        return Err(ErrorKind::PssParameters);
    }
    r.finish()?;
    Ok(hash)
}

/// Interprets a signature AlgorithmIdentifier given as its SEQUENCE contents.
pub fn signature_algorithm(content: &[u8]) -> Result<SignatureAlgorithm, ErrorKind> {
    let (id, params) = split_algorithm(content)?;
    match id {
        oid::SHA256_WITH_RSA => null_or_absent(&params).map(|_| SignatureAlgorithm::RsaPkcs1(Hash::Sha256)),
        oid::SHA384_WITH_RSA => null_or_absent(&params).map(|_| SignatureAlgorithm::RsaPkcs1(Hash::Sha384)),
        oid::SHA512_WITH_RSA => null_or_absent(&params).map(|_| SignatureAlgorithm::RsaPkcs1(Hash::Sha512)),
        oid::RSASSA_PSS => pss_params(&params).map(SignatureAlgorithm::RsaPss),
        oid::ECDSA_WITH_SHA256 => absent(&params).map(|_| SignatureAlgorithm::EcdsaSha256),
        oid::ECDSA_WITH_SHA384 => absent(&params).map(|_| SignatureAlgorithm::EcdsaSha384),
        oid::ED25519 => absent(&params).map(|_| SignatureAlgorithm::Ed25519),
        oid::SHA1_WITH_RSA | oid::ECDSA_WITH_SHA1 => Err(ErrorKind::Sha1Signature),
        _ => Err(ErrorKind::UnsupportedSignatureAlgorithm),
    }
}

/// A subject public key, borrowed from the certificate.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PublicKey<'a> {
    /// RSA: modulus and exponent, big-endian without DER's sign byte.
    Rsa { modulus: &'a [u8], exponent: &'a [u8] },
    /// P-256: the 65-byte uncompressed point 0x04 || X || Y.
    P256(&'a [u8]),
    /// P-384: the 97-byte uncompressed point.
    P384(&'a [u8]),
    /// Ed25519: the 32-byte public key.
    Ed25519(&'a [u8]),
}

/// The accepted RSA modulus sizes, in bits (D-110 answer 1).
pub const RSA_MIN_BITS: usize = 2048;
pub const RSA_MAX_BITS: usize = 4096;

/// The bit length of a big-endian magnitude without leading zero bytes.
pub fn bit_length(magnitude: &[u8]) -> usize {
    match magnitude.first() {
        None => 0,
        Some(&top) => (magnitude.len() - 1) * 8 + (8 - top.leading_zeros() as usize),
    }
}

impl PublicKey<'_> {
    /// The owners' key policy: RSA 2,048 to 4,096 bits with exponent 65537 (D-110
    /// answers 1 and 2; answer 2 of 2026-12-07). EC and Ed25519 keys were checked for
    /// form when parsed; slopcrypto checks the point itself when it is used.
    pub fn check_policy(&self) -> Result<(), ErrorKind> {
        if let PublicKey::Rsa { modulus, exponent } = self {
            let bits = bit_length(modulus);
            if bits < RSA_MIN_BITS {
                return Err(ErrorKind::RsaKeyTooSmall);
            }
            if bits > RSA_MAX_BITS {
                return Err(ErrorKind::RsaKeyTooLarge);
            }
            if *exponent != [0x01, 0x00, 0x01] {
                return Err(ErrorKind::RsaExponent);
            }
        }
        Ok(())
    }
}

/// The largest RSA modulus that is parsed at all (beyond the policy, so that the
/// refusal names the size): 16,384 bits.
const RSA_PARSE_MAX_BYTES: usize = 2048;

fn rsa_public_key(bits: &[u8]) -> Result<PublicKey<'_>, ErrorKind> {
    let seq = der::single(bits, tag::SEQUENCE).map_err(|_| ErrorKind::Malformed("RSA public key"))?;
    let mut r = Reader::new(seq.content);
    let modulus = der::unsigned_integer(r.content(tag::INTEGER)?)?;
    let exponent = der::unsigned_integer(r.content(tag::INTEGER)?)?;
    r.finish()?;
    if modulus == [0] || exponent == [0] {
        return Err(ErrorKind::Malformed("RSA public key"));
    }
    if modulus.len() > RSA_PARSE_MAX_BYTES {
        return Err(ErrorKind::RsaKeyTooLarge);
    }
    Ok(PublicKey::Rsa { modulus, exponent })
}

fn ec_point(bits: &[u8], length: usize) -> Result<&[u8], ErrorKind> {
    match bits.first() {
        Some(0x04) if bits.len() == length => Ok(bits),
        Some(0x02) | Some(0x03) => Err(ErrorKind::CompressedPoint),
        _ => Err(ErrorKind::Malformed("EC public key")),
    }
}

/// Interprets a SubjectPublicKeyInfo given as its SEQUENCE contents.
pub fn public_key(content: &[u8]) -> Result<PublicKey<'_>, ErrorKind> {
    let mut r = Reader::new(content);
    let algorithm = r.content(tag::SEQUENCE)?;
    let bits = der::octet_aligned_bits(r.content(tag::BIT_STRING)?)?;
    r.finish()?;
    let (id, params) = split_algorithm(algorithm)?;
    match id {
        oid::RSA_ENCRYPTION => {
            if !is_null(&params) {
                return Err(ErrorKind::Malformed("rsaEncryption parameters"));
            }
            rsa_public_key(bits)
        }
        oid::EC_PUBLIC_KEY => {
            let Some(params) = params else {
                return Err(ErrorKind::Malformed("EC parameters missing"));
            };
            if params.tag != tag::OID {
                // implicitCurve (NULL) or specifiedCurve (SEQUENCE): RFC 5480 2.1.1.
                return Err(ErrorKind::UnsupportedCurve);
            }
            match der::oid(params.content)? {
                oid::SECP256R1 => Ok(PublicKey::P256(ec_point(bits, 65)?)),
                oid::SECP384R1 => Ok(PublicKey::P384(ec_point(bits, 97)?)),
                _ => Err(ErrorKind::UnsupportedCurve),
            }
        }
        oid::ED25519 => {
            absent(&params)?;
            if bits.len() != 32 {
                return Err(ErrorKind::Malformed("Ed25519 public key"));
            }
            Ok(PublicKey::Ed25519(bits))
        }
        _ => Err(ErrorKind::UnsupportedKeyAlgorithm),
    }
}
