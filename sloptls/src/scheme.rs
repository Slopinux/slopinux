//! TLS 1.3 signature schemes (RFC 8446 section 4.2.3) and the server's key.
//!
//! [`ServerKey`] is what a successful validation returns: the key of the server's
//! certificate, owned, with the schemes it may sign a CertificateVerify with and a
//! function that checks such a signature (part 4 builds the signed content of RFC 8446
//! section 4.4.3 and calls [`ServerKey::verify`]).

use alloc::vec::Vec;

use crate::algorithm::{Hash, PublicKey, SignatureAlgorithm};
use crate::error::ErrorKind;
use crate::verify;

/// The SignatureScheme values this library knows (RFC 8446 4.2.3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SignatureScheme {
    RsaPkcs1Sha256,
    RsaPkcs1Sha384,
    RsaPkcs1Sha512,
    EcdsaSecp256r1Sha256,
    EcdsaSecp384r1Sha384,
    RsaPssRsaeSha256,
    RsaPssRsaeSha384,
    RsaPssRsaeSha512,
    Ed25519,
}

impl SignatureScheme {
    pub fn to_u16(self) -> u16 {
        match self {
            SignatureScheme::RsaPkcs1Sha256 => 0x0401,
            SignatureScheme::RsaPkcs1Sha384 => 0x0501,
            SignatureScheme::RsaPkcs1Sha512 => 0x0601,
            SignatureScheme::EcdsaSecp256r1Sha256 => 0x0403,
            SignatureScheme::EcdsaSecp384r1Sha384 => 0x0503,
            SignatureScheme::RsaPssRsaeSha256 => 0x0804,
            SignatureScheme::RsaPssRsaeSha384 => 0x0805,
            SignatureScheme::RsaPssRsaeSha512 => 0x0806,
            SignatureScheme::Ed25519 => 0x0807,
        }
    }

    pub fn from_u16(value: u16) -> Option<SignatureScheme> {
        ALL.iter().copied().find(|s| s.to_u16() == value)
    }
}

const ALL: [SignatureScheme; 9] = [
    SignatureScheme::RsaPkcs1Sha256,
    SignatureScheme::RsaPkcs1Sha384,
    SignatureScheme::RsaPkcs1Sha512,
    SignatureScheme::EcdsaSecp256r1Sha256,
    SignatureScheme::EcdsaSecp384r1Sha384,
    SignatureScheme::RsaPssRsaeSha256,
    SignatureScheme::RsaPssRsaeSha384,
    SignatureScheme::RsaPssRsaeSha512,
    SignatureScheme::Ed25519,
];

/// Schemes for the ClientHello `signature_algorithms` extension: those a
/// CertificateVerify may use (RFC 8446 4.4.3 excludes RSASSA-PKCS1-v1_5). The
/// rsa_pss_pss_* schemes are absent because RSASSA-PSS keys are refused (D-115).
pub const CERTIFICATE_VERIFY_SCHEMES: &[SignatureScheme] = &[
    SignatureScheme::EcdsaSecp256r1Sha256,
    SignatureScheme::EcdsaSecp384r1Sha384,
    SignatureScheme::RsaPssRsaeSha256,
    SignatureScheme::RsaPssRsaeSha384,
    SignatureScheme::RsaPssRsaeSha512,
    SignatureScheme::Ed25519,
];

/// Schemes for `signature_algorithms_cert`: what certificate signatures may use.
/// RSA-PSS certificate signatures by rsaEncryption keys correspond to rsa_pss_rsae_*.
pub const CERTIFICATE_SIGNATURE_SCHEMES: &[SignatureScheme] = &ALL;

/// The server certificate's public key, owned.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum ServerKey {
    Rsa { modulus: Vec<u8>, exponent: Vec<u8> },
    P256([u8; 65]),
    P384([u8; 97]),
    Ed25519([u8; 32]),
}

impl ServerKey {
    pub(crate) fn from_key(key: &PublicKey<'_>) -> Result<ServerKey, ErrorKind> {
        let copy = |k: &[u8], out: &mut [u8]| -> Result<(), ErrorKind> {
            if k.len() != out.len() {
                return Err(ErrorKind::InvalidPublicKey);
            }
            out.copy_from_slice(k);
            Ok(())
        };
        Ok(match key {
            PublicKey::Rsa { modulus, exponent } => ServerKey::Rsa { modulus: Vec::from(*modulus), exponent: Vec::from(*exponent) },
            PublicKey::P256(k) => {
                let mut a = [0u8; 65];
                copy(k, &mut a)?;
                ServerKey::P256(a)
            }
            PublicKey::P384(k) => {
                let mut a = [0u8; 97];
                copy(k, &mut a)?;
                ServerKey::P384(a)
            }
            PublicKey::Ed25519(k) => {
                let mut a = [0u8; 32];
                copy(k, &mut a)?;
                ServerKey::Ed25519(a)
            }
        })
    }

    /// The key as the borrowed form the rest of the library uses.
    pub fn public_key(&self) -> PublicKey<'_> {
        match self {
            ServerKey::Rsa { modulus, exponent } => PublicKey::Rsa { modulus, exponent },
            ServerKey::P256(k) => PublicKey::P256(k),
            ServerKey::P384(k) => PublicKey::P384(k),
            ServerKey::Ed25519(k) => PublicKey::Ed25519(k),
        }
    }

    /// The CertificateVerify schemes this key can be used with (RFC 8446 4.2.3, 4.4.3):
    /// an RSA key the three rsa_pss_rsae schemes, an EC key the scheme of its curve, an
    /// Ed25519 key ed25519.
    pub fn schemes(&self) -> &'static [SignatureScheme] {
        match self {
            ServerKey::Rsa { .. } => &[SignatureScheme::RsaPssRsaeSha256, SignatureScheme::RsaPssRsaeSha384, SignatureScheme::RsaPssRsaeSha512],
            ServerKey::P256(_) => &[SignatureScheme::EcdsaSecp256r1Sha256],
            ServerKey::P384(_) => &[SignatureScheme::EcdsaSecp384r1Sha384],
            ServerKey::Ed25519(_) => &[SignatureScheme::Ed25519],
        }
    }

    /// Verifies a CertificateVerify signature: `message` is the content RFC 8446 4.4.3
    /// defines (64 spaces, context string, 0, transcript hash), `signature` the
    /// signature field (DER ECDSA-Sig-Value for ECDSA). A scheme outside
    /// [`ServerKey::schemes`] is [`ErrorKind::SchemeNotAllowed`]; a signature that
    /// does not verify is [`ErrorKind::BadHandshakeSignature`].
    pub fn verify(&self, scheme: SignatureScheme, message: &[u8], signature: &[u8]) -> Result<(), ErrorKind> {
        if !self.schemes().contains(&scheme) {
            return Err(ErrorKind::SchemeNotAllowed);
        }
        let algorithm = match scheme {
            SignatureScheme::EcdsaSecp256r1Sha256 => SignatureAlgorithm::EcdsaSha256,
            SignatureScheme::EcdsaSecp384r1Sha384 => SignatureAlgorithm::EcdsaSha384,
            SignatureScheme::RsaPssRsaeSha256 => SignatureAlgorithm::RsaPss(Hash::Sha256),
            SignatureScheme::RsaPssRsaeSha384 => SignatureAlgorithm::RsaPss(Hash::Sha384),
            SignatureScheme::RsaPssRsaeSha512 => SignatureAlgorithm::RsaPss(Hash::Sha512),
            SignatureScheme::Ed25519 => SignatureAlgorithm::Ed25519,
            _ => return Err(ErrorKind::SchemeNotAllowed),
        };
        verify::verify(algorithm, &self.public_key(), message, signature, ErrorKind::BadHandshakeSignature)
    }
}
