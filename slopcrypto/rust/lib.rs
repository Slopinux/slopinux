//! Declarations of the functions of C slopcrypto that Rust programs use (D-263).
//!
//! Written by hand from `slopcrypto/include/slopcrypto.h`, which describes each function; keep
//! each one identical to the header. The crate has no code and needs no other crate: a program
//! that uses it also links `libslopcrypto.a`. `errno`, which some of the
//! functions set, is read with the crate `sloplibc`.

#![no_std]

use core::ffi::{c_int, c_uint, c_void};

/// `slop_sha256_ctx`, the streaming SHA-256 context.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sha256Ctx {
    pub state: [c_uint; 8],
    pub bit_length: u64,
    pub block: [u8; 64],
    pub used: usize,
}

const _: () = assert!(core::mem::size_of::<Sha256Ctx>() == 112);
const _: () = assert!(core::mem::offset_of!(Sha256Ctx, bit_length) == 32);
const _: () = assert!(core::mem::offset_of!(Sha256Ctx, used) == 104);

extern "C" {
    pub fn slop_sha256(data: *const c_void, length: usize, out: *mut u8);
    pub fn slop_sha256_init(ctx: *mut Sha256Ctx);
    pub fn slop_sha256_update(ctx: *mut Sha256Ctx, data: *const c_void, length: usize);
    pub fn slop_sha256_final(ctx: *mut Sha256Ctx, out: *mut u8);
    pub fn slop_ed25519_public_key(seed: *const u8, key: *mut u8);
    pub fn slop_ed25519_sign(
        seed: *const u8,
        message: *const c_void,
        length: usize,
        signature: *mut u8,
    );
    pub fn slop_ed25519_verify(
        key: *const u8,
        message: *const c_void,
        length: usize,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_ecdsa_p256_sha256_verify(
        public_key: *const u8,
        message: *const c_void,
        length: usize,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_ecdsa_p384_sha384_verify(
        public_key: *const u8,
        message: *const c_void,
        length: usize,
        signature: *const u8,
    ) -> c_int;
    pub fn slop_rsa_pkcs1_v15_verify(
        modulus: *const u8,
        modulus_length: usize,
        exponent: *const u8,
        exponent_length: usize,
        hash: c_int,
        message: *const c_void,
        length: usize,
        signature: *const u8,
        signature_length: usize,
    ) -> c_int;
    pub fn slop_rsa_pss_verify(
        modulus: *const u8,
        modulus_length: usize,
        exponent: *const u8,
        exponent_length: usize,
        hash: c_int,
        message: *const c_void,
        length: usize,
        signature: *const u8,
        signature_length: usize,
    ) -> c_int;

    pub fn slop_hmac_sha256(
        key: *const c_void,
        key_length: usize,
        data: *const c_void,
        length: usize,
        out: *mut u8,
    );
    pub fn slop_hkdf_sha256_extract(
        salt: *const c_void,
        salt_length: usize,
        ikm: *const c_void,
        ikm_length: usize,
        prk: *mut u8,
    ) -> c_int;
    pub fn slop_hkdf_sha256_expand(
        prk: *const u8,
        prk_length: usize,
        info: *const c_void,
        info_length: usize,
        out: *mut u8,
        out_length: usize,
    ) -> c_int;
    pub fn slop_chacha20_poly1305_seal(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: usize,
        plaintext: *const c_void,
        length: usize,
        ciphertext: *mut u8,
        tag: *mut u8,
    ) -> c_int;
    pub fn slop_chacha20_poly1305_open(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: usize,
        ciphertext: *const c_void,
        length: usize,
        tag: *const u8,
        plaintext: *mut u8,
    ) -> c_int;
    pub fn slop_aes128_gcm_seal(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: usize,
        plaintext: *const c_void,
        length: usize,
        ciphertext: *mut u8,
        tag: *mut u8,
    ) -> c_int;
    pub fn slop_aes128_gcm_open(
        key: *const u8,
        nonce: *const u8,
        aad: *const c_void,
        aad_length: usize,
        ciphertext: *const c_void,
        length: usize,
        tag: *const u8,
        plaintext: *mut u8,
    ) -> c_int;
    pub fn slop_x25519(out: *mut u8, scalar: *const u8, point: *const u8) -> c_int;
    pub fn slop_x25519_public_key(public_key: *mut u8, scalar: *const u8) -> c_int;
    pub fn slop_p256_public_key(public_key: *mut u8, private_key: *const u8) -> c_int;
    pub fn slop_p256_ecdh(shared: *mut u8, private_key: *const u8, peer_public_key: *const u8) -> c_int;
    pub fn slop_constant_time_equal(left: *const c_void, right: *const c_void, length: usize) -> c_int;
    pub fn slop_wipe(buffer: *mut c_void, length: usize);
    pub fn slop_getrandom(buffer: *mut c_void, length: usize) -> c_int;
}
