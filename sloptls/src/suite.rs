//! The cipher suites and key exchange groups the client offers (owners' decisions,
//! D-094 1 and 2), in the order offered.

use crate::crypto::Aead;

/// A TLS 1.3 cipher suite (RFC 8446 B.4). Both use SHA-256 for HKDF and the transcript.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CipherSuite {
    /// TLS_CHACHA20_POLY1305_SHA256 (0x1303).
    ChaCha20Poly1305Sha256,
    /// TLS_AES_128_GCM_SHA256 (0x1301).
    Aes128GcmSha256,
}

/// The offered order: ChaCha20-Poly1305 first, because slopcrypto's table-free AES is
/// slow (owners' answer 1 of D-094).
pub const OFFERED_SUITES: [CipherSuite; 2] = [CipherSuite::ChaCha20Poly1305Sha256, CipherSuite::Aes128GcmSha256];

impl CipherSuite {
    pub fn to_u16(self) -> u16 {
        match self {
            CipherSuite::ChaCha20Poly1305Sha256 => 0x1303,
            CipherSuite::Aes128GcmSha256 => 0x1301,
        }
    }

    pub fn from_u16(v: u16) -> Option<CipherSuite> {
        match v {
            0x1303 => Some(CipherSuite::ChaCha20Poly1305Sha256),
            0x1301 => Some(CipherSuite::Aes128GcmSha256),
            _ => None,
        }
    }

    pub fn aead(self) -> Aead {
        match self {
            CipherSuite::ChaCha20Poly1305Sha256 => Aead::ChaCha20Poly1305,
            CipherSuite::Aes128GcmSha256 => Aead::Aes128Gcm,
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            CipherSuite::ChaCha20Poly1305Sha256 => "TLS_CHACHA20_POLY1305_SHA256",
            CipherSuite::Aes128GcmSha256 => "TLS_AES_128_GCM_SHA256",
        }
    }
}

/// A key exchange group (RFC 8446 4.2.7).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NamedGroup {
    /// x25519 (0x001d).
    X25519,
    /// secp256r1 (0x0017).
    Secp256r1,
}

/// The `supported_groups` list, in order of preference. The first ClientHello sends a
/// key share for X25519 only (D-117 open question O-19).
pub const OFFERED_GROUPS: [NamedGroup; 2] = [NamedGroup::X25519, NamedGroup::Secp256r1];

impl NamedGroup {
    pub fn to_u16(self) -> u16 {
        match self {
            NamedGroup::X25519 => 0x001d,
            NamedGroup::Secp256r1 => 0x0017,
        }
    }

    pub fn from_u16(v: u16) -> Option<NamedGroup> {
        match v {
            0x001d => Some(NamedGroup::X25519),
            0x0017 => Some(NamedGroup::Secp256r1),
            _ => None,
        }
    }

    /// The length of a key_exchange value: 32 bytes for X25519 (RFC 8446 4.2.8.2), 65
    /// for an uncompressed P-256 point.
    pub fn share_len(self) -> usize {
        match self {
            NamedGroup::X25519 => 32,
            NamedGroup::Secp256r1 => 65,
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            NamedGroup::X25519 => "x25519",
            NamedGroup::Secp256r1 => "secp256r1",
        }
    }
}
