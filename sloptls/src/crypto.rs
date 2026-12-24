//! The slopcrypto primitives the TLS 1.3 protocol uses (D-094, D-110), through the
//! declarations in `slopcrypto/rust/lib.rs`. Together with `verify.rs` this module holds
//! every `unsafe` block of the crate; each has its SAFETY comment.
//!
//! - SHA-256 (streaming, for the transcript), HMAC-SHA256, HKDF-SHA256: the hash of
//!   both offered cipher suites (RFC 8446 B.4), so every secret is 32 bytes.
//! - AES-128-GCM and ChaCha20-Poly1305 with 96-bit nonces and 128-bit tags.
//! - X25519 and P-256 ECDH.
//! - `slop_constant_time_equal`, `slop_wipe` and `slop_getrandom`.
//!
//! Secrets live in [`Secret`], which wipes itself with `slop_wipe` when dropped. Rust
//! may still leave copies in registers or in stack slots of moved values; those are
//! not wiped (D-117).

use sloplibc::ffi;

/// A secret byte string that is wiped when dropped. Deliberately not `Clone`, `Copy`
/// or `Debug`.
pub struct Secret<const N: usize>(pub [u8; N]);

impl<const N: usize> Secret<N> {
    pub fn zero() -> Secret<N> {
        Secret([0; N])
    }

    pub fn from_slice(bytes: &[u8]) -> Secret<N> {
        let mut s = Secret::zero();
        s.0.copy_from_slice(bytes);
        s
    }
}

impl<const N: usize> Drop for Secret<N> {
    fn drop(&mut self) {
        wipe(&mut self.0);
    }
}

/// Overwrites `buffer` with zeros through slopcrypto's volatile stores.
pub fn wipe(buffer: &mut [u8]) {
    // SAFETY: the pointer and length describe the live, writable slice; slop_wipe
    // writes exactly that many bytes and keeps no reference.
    unsafe { slopcrypto::slop_wipe(buffer.as_mut_ptr().cast(), buffer.len()) }
}

/// Compares two byte strings in time that depends only on their length. Strings of
/// different lengths are unequal (lengths are public).
pub fn ct_equal(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    // SAFETY: both pointers are valid for `a.len()` bytes (the lengths are equal);
    // slop_constant_time_equal only reads them.
    unsafe { slopcrypto::slop_constant_time_equal(a.as_ptr().cast(), b.as_ptr().cast(), a.len()) == 1 }
}

/// Fills `out` from the kernel's getrandom(2) (slopcrypto's `slop_getrandom`, the only
/// random source in Slopinux, D-074). Returns the errno on failure.
pub fn getrandom(out: &mut [u8]) -> Result<(), i32> {
    // SAFETY: the pointer and length describe the live, writable slice.
    if unsafe { slopcrypto::slop_getrandom(out.as_mut_ptr().cast(), out.len()) } == 0 {
        Ok(())
    } else {
        Err(ffi::errno())
    }
}

/// A running SHA-256 (the transcript hash, RFC 8446 4.4.1).
#[derive(Clone, Copy)]
pub struct Sha256(slopcrypto::Sha256Ctx);

impl Sha256 {
    pub fn new() -> Sha256 {
        let mut ctx = slopcrypto::Sha256Ctx { state: [0; 8], bit_length: 0, block: [0; 64], used: 0 };
        // SAFETY: `ctx` is a valid, writable slop_sha256_ctx (layout asserted in slopcrypto).
        unsafe { slopcrypto::slop_sha256_init(&mut ctx) };
        Sha256(ctx)
    }

    pub fn update(&mut self, data: &[u8]) {
        // SAFETY: the context was initialised by slop_sha256_init; `data` is valid for
        // its length. The total input of a TLS transcript is far below 2^61 bytes.
        unsafe { slopcrypto::slop_sha256_update(&mut self.0, data.as_ptr().cast(), data.len()) }
    }

    /// The hash of everything so far; the running state is not changed.
    pub fn current(&self) -> [u8; 32] {
        let mut copy = self.0;
        let mut out = [0u8; 32];
        // SAFETY: `copy` is an initialised context; `out` has the 32 bytes it writes.
        unsafe { slopcrypto::slop_sha256_final(&mut copy, out.as_mut_ptr()) };
        out
    }
}

impl Default for Sha256 {
    fn default() -> Sha256 {
        Sha256::new()
    }
}

pub fn sha256(data: &[u8]) -> [u8; 32] {
    let mut out = [0u8; 32];
    // SAFETY: `data` is valid for its length; `out` has the 32 bytes slop_sha256 writes.
    unsafe { slopcrypto::slop_sha256(data.as_ptr().cast(), data.len(), out.as_mut_ptr()) };
    out
}

pub fn hmac_sha256(key: &[u8], data: &[u8]) -> [u8; 32] {
    let mut out = [0u8; 32];
    // SAFETY: `key` and `data` are valid for their lengths; `out` has 32 bytes.
    unsafe { slopcrypto::slop_hmac_sha256(key.as_ptr().cast(), key.len(), data.as_ptr().cast(), data.len(), out.as_mut_ptr()) };
    out
}

/// An unexpected failure inside slopcrypto: an argument this crate should never pass.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CryptoFailure;

/// HKDF-Extract (RFC 5869 2.2) with HMAC-SHA256.
pub fn hkdf_extract(salt: &[u8], ikm: &[u8]) -> Result<Secret<32>, CryptoFailure> {
    let mut prk = Secret::<32>::zero();
    // SAFETY: `salt` and `ikm` are valid for their lengths; `prk` has the 32 bytes
    // written.
    let status = unsafe { slopcrypto::slop_hkdf_sha256_extract(salt.as_ptr().cast(), salt.len(), ikm.as_ptr().cast(), ikm.len(), prk.0.as_mut_ptr()) };
    if status == 0 {
        Ok(prk)
    } else {
        Err(CryptoFailure)
    }
}

/// HKDF-Expand (RFC 5869 2.3) with HMAC-SHA256 into `out` (1 to 8160 bytes).
pub fn hkdf_expand(prk: &[u8; 32], info: &[u8], out: &mut [u8]) -> Result<(), CryptoFailure> {
    // SAFETY: `prk` has 32 bytes, `info` is valid for its length, `out` is writable for
    // its length and overlaps neither (distinct borrows).
    let status = unsafe { slopcrypto::slop_hkdf_sha256_expand(prk.as_ptr(), prk.len(), info.as_ptr().cast(), info.len(), out.as_mut_ptr(), out.len()) };
    if status == 0 {
        Ok(())
    } else {
        Err(CryptoFailure)
    }
}

/// The record protection algorithm of a cipher suite.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Aead {
    Aes128Gcm,
    ChaCha20Poly1305,
}

impl Aead {
    pub fn key_len(self) -> usize {
        match self {
            Aead::Aes128Gcm => 16,
            Aead::ChaCha20Poly1305 => 32,
        }
    }
}

pub const TAG_LEN: usize = 16;
pub const NONCE_LEN: usize = 12;

/// Encrypts `text` in place and writes the tag. `key` holds at least
/// `aead.key_len()` bytes; only that many are used.
pub fn seal(aead: Aead, key: &[u8; 32], nonce: &[u8; 12], aad: &[u8], text: &mut [u8], tag: &mut [u8; 16]) -> Result<(), CryptoFailure> {
    let p = text.as_mut_ptr();
    // SAFETY: `key` holds 32 bytes (at least the suite's key length), `nonce` 12,
    // `tag` 16; `aad` and `text` are valid for their lengths. The text output is
    // exactly the text input (in place, which slopcrypto.h allows); `aad`, `key`,
    // `nonce` and `tag` are distinct borrows that cannot overlap `text`.
    let status = unsafe {
        match aead {
            Aead::Aes128Gcm => slopcrypto::slop_aes128_gcm_seal(key.as_ptr(), nonce.as_ptr(), aad.as_ptr().cast(), aad.len(), p.cast_const().cast(), text.len(), p, tag.as_mut_ptr()),
            Aead::ChaCha20Poly1305 => slopcrypto::slop_chacha20_poly1305_seal(key.as_ptr(), nonce.as_ptr(), aad.as_ptr().cast(), aad.len(), p.cast_const().cast(), text.len(), p, tag.as_mut_ptr()),
        }
    };
    if status == 0 {
        Ok(())
    } else {
        Err(CryptoFailure)
    }
}

/// Why an AEAD open failed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OpenError {
    /// The tag does not match (EBADMSG); `text` has been zeroed by slopcrypto.
    BadTag,
    /// Any other failure.
    Failure,
}

/// Decrypts `text` in place after checking `tag` (slopcrypto computes the tag first
/// and compares in constant time, D-094).
pub fn open(aead: Aead, key: &[u8; 32], nonce: &[u8; 12], aad: &[u8], text: &mut [u8], tag: &[u8; 16]) -> Result<(), OpenError> {
    let p = text.as_mut_ptr();
    // SAFETY: as in `seal`: valid lengths, the text output is exactly the input (in
    // place), and `aad`, `key`, `nonce`, `tag` are distinct borrows.
    let status = unsafe {
        match aead {
            Aead::Aes128Gcm => slopcrypto::slop_aes128_gcm_open(key.as_ptr(), nonce.as_ptr(), aad.as_ptr().cast(), aad.len(), p.cast_const().cast(), text.len(), tag.as_ptr(), p),
            Aead::ChaCha20Poly1305 => slopcrypto::slop_chacha20_poly1305_open(key.as_ptr(), nonce.as_ptr(), aad.as_ptr().cast(), aad.len(), p.cast_const().cast(), text.len(), tag.as_ptr(), p),
        }
    };
    if status == 0 {
        Ok(())
    } else if ffi::errno() == ffi::EBADMSG {
        Err(OpenError::BadTag)
    } else {
        Err(OpenError::Failure)
    }
}

/// Why a key exchange failed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum KexError {
    /// The peer's value is unusable (EBADMSG: a low-order X25519 point giving an
    /// all-zero secret, a P-256 point not on the curve or not uncompressed).
    BadPeerKey,
    /// The private key is not usable (P-256: outside [1, n - 1]; EINVAL).
    BadPrivateKey,
    /// Any other failure.
    Failure,
}

fn kex_result(status: i32) -> Result<(), KexError> {
    if status == 0 {
        return Ok(());
    }
    match ffi::errno() {
        ffi::EBADMSG => Err(KexError::BadPeerKey),
        ffi::EINVAL => Err(KexError::BadPrivateKey),
        _ => Err(KexError::Failure),
    }
}

/// X25519(scalar, 9): the public value for a 32-byte private scalar (RFC 7748 6.1;
/// slopcrypto clamps).
pub fn x25519_public(scalar: &Secret<32>) -> Result<[u8; 32], KexError> {
    let mut out = [0u8; 32];
    // SAFETY: both arrays have the 32 bytes slopcrypto.h declares.
    kex_result(unsafe { slopcrypto::slop_x25519_public_key(out.as_mut_ptr(), scalar.0.as_ptr()) })?;
    Ok(out)
}

/// The X25519 shared secret; an all-zero result is refused by slopcrypto (RFC 8446
/// 7.4.2) as [`KexError::BadPeerKey`].
pub fn x25519(scalar: &Secret<32>, peer: &[u8; 32]) -> Result<Secret<32>, KexError> {
    let mut out = Secret::<32>::zero();
    // SAFETY: all three arrays have 32 bytes; the output may overlap the inputs, and
    // here it does not.
    kex_result(unsafe { slopcrypto::slop_x25519(out.0.as_mut_ptr(), scalar.0.as_ptr(), peer.as_ptr()) })?;
    Ok(out)
}

/// The uncompressed P-256 public key (65 bytes) of a private key in [1, n - 1].
pub fn p256_public(private: &Secret<32>) -> Result<[u8; 65], KexError> {
    let mut out = [0u8; 65];
    // SAFETY: `out` has 65 bytes (SLOP_P256_PUBLIC_KEY_SIZE), `private` 32.
    kex_result(unsafe { slopcrypto::slop_p256_public_key(out.as_mut_ptr(), private.0.as_ptr()) })?;
    Ok(out)
}

/// P-256 ECDH: the x-coordinate of private * peer (RFC 8446 7.4.2), 32 bytes.
pub fn p256_ecdh(private: &Secret<32>, peer: &[u8; 65]) -> Result<Secret<32>, KexError> {
    let mut out = Secret::<32>::zero();
    // SAFETY: `out` has 32 bytes, `private` 32 and `peer` 65, as slopcrypto.h declares.
    kex_result(unsafe { slopcrypto::slop_p256_ecdh(out.0.as_mut_ptr(), private.0.as_ptr(), peer.as_ptr()) })?;
    Ok(out)
}
