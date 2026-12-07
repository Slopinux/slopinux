#ifndef SLOPCRYPTO_H
#define SLOPCRYPTO_H

#include <stddef.h>

/*
 * First slopcrypto increment (Stage 6 #5a): SHA-256, HMAC-SHA256,
 * PBKDF2-HMAC-SHA256 and kernel randomness. These primitives are verified against
 * published vectors; they have not had an independent review.
 */

#define SLOP_SHA256_DIGEST_SIZE 32
#define SLOP_SHA256_BLOCK_SIZE 64
#define SLOP_PBKDF2_SALT_SIZE 16

/* Streaming SHA-256. Total input length must be less than 2^61 bytes.
 * final consumes the context; init before reuse. */
typedef struct {
    unsigned int state[8];
    unsigned long bit_length;
    unsigned char block[64];
    size_t used;
} slop_sha256_ctx;

void slop_sha256_init(slop_sha256_ctx *ctx);
void slop_sha256_update(slop_sha256_ctx *ctx, const void *data, size_t length);
void slop_sha256_final(slop_sha256_ctx *ctx, unsigned char out[32]);


void slop_sha256(const void *data, size_t length,
                 unsigned char out[SLOP_SHA256_DIGEST_SIZE]);

void slop_hmac_sha256(const void *key, size_t key_length,
                     const void *data, size_t length,
                     unsigned char out[SLOP_SHA256_DIGEST_SIZE]);

/*
 * PBKDF2-HMAC-SHA256 (RFC 8018). Returns 0, or -1 with errno set to EINVAL for a
 * zero iteration count, a zero output length, NULL pointers with non-zero lengths, a
 * salt longer than 124 bytes, or an output longer than 2^32-1 blocks. The salt limit
 * keeps the internal concatenation buffer bounded; login uses 16 bytes. The caller
 * bounds the iteration count (login accepts at most 10,000,000).
 */
int slop_pbkdf2_sha256(const unsigned char *password, size_t password_length,
                       const unsigned char *salt, size_t salt_length,
                       unsigned long iterations, unsigned char *out,
                       size_t out_length);

/*
 * SHA-512 (FIPS 180-4) and Ed25519 (RFC 8032), Stage 8 #2 (D-066). Verified against the
 * FIPS 180-4 and RFC 8032 section 7.1 vectors; not independently reviewed.
 */
#define SLOP_SHA512_DIGEST_SIZE 64
#define SLOP_SHA512_BLOCK_SIZE 128
#define SLOP_ED25519_SEED_SIZE 32
#define SLOP_ED25519_PUBLIC_KEY_SIZE 32
#define SLOP_ED25519_SIGNATURE_SIZE 64

void slop_sha512(const void *data, size_t length,
                 unsigned char out[SLOP_SHA512_DIGEST_SIZE]);

/* The public key of a 32-byte private key ("seed", RFC 8032 5.1.5). Make a seed with
 * slop_getrandom. */
void slop_ed25519_public_key(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                             unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE]);

/* Sign `length` bytes of `message` (RFC 8032 5.1.6). Deterministic; the public key is
 * derived from the seed. `message` may be NULL when `length` is 0, and may overlap
 * `signature` (the signature is written only at the end). */
void slop_ed25519_sign(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                       const void *message, size_t length,
                       unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE]);

/* 1 if `signature` is a valid signature of the message under `public_key`, 0 otherwise
 * (RFC 8032 5.1.7, cofactorless). Also 0 for S >= L, a non-canonical public key or R,
 * and a public key or R of small order. */
int slop_ed25519_verify(const unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE],
                        const void *message, size_t length,
                        const unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE]);

/*
 * Primitives for the TLS 1.3 client (Stage 8 #13, D-094), verified against the official
 * vectors named in slopcrypto-test-tls.c; not independently reviewed and not to be
 * described as secure. Unless stated otherwise, a pointer may be NULL only when its
 * length is 0, and the functions that return int return 0 or -1 with errno set.
 */
#define SLOP_SHA384_DIGEST_SIZE 48

/* SHA-384 (FIPS 180-4): SHA-512 with its own initial value, truncated to 48 bytes.
 * `out` may overlap `data` (it is written after the last byte is read). */
void slop_sha384(const void *data, size_t length,
                 unsigned char out[SLOP_SHA384_DIGEST_SIZE]);

/* HKDF-Extract with HMAC-SHA256 (RFC 5869 section 2.2). An empty salt means 32 zero
 * bytes. EINVAL for a NULL `prk`, or a NULL salt or IKM with a non-zero length. `prk`
 * may overlap the salt, the IKM or both. */
int slop_hkdf_sha256_extract(const void *salt, size_t salt_length, const void *ikm,
                             size_t ikm_length,
                             unsigned char prk[SLOP_SHA256_DIGEST_SIZE]);

/* HKDF-Expand with HMAC-SHA256 (RFC 5869 section 2.3): `out_length` bytes of output
 * keying material. EINVAL for a PRK shorter than 32 bytes, an output length of 0 or
 * above 255 * 32 = 8160, or a NULL pointer. `out` may overlap `prk` but not `info`. */
int slop_hkdf_sha256_expand(const unsigned char *prk, size_t prk_length,
                            const void *info, size_t info_length, unsigned char *out,
                            size_t out_length);

/*
 * AEAD_CHACHA20_POLY1305 (RFC 8439 section 2.8): 32-byte key, 12-byte nonce, 16-byte
 * tag; the ciphertext is as long as the plaintext. A nonce must never repeat under one
 * key. EINVAL for a NULL pointer or a text longer than SLOP_CHACHA20_POLY1305_MAX_LENGTH
 * ((2^32 - 1) blocks of 64 bytes); then nothing is written.
 * Aliasing: the text output (`ciphertext` of seal, `plaintext` of open) may be exactly
 * the text input (in place) and must not overlap it otherwise; it must not overlap
 * `key`, `nonce`, `aad` or `tag` either. The `tag` that seal writes must not overlap any
 * other argument. (seal writes the ciphertext before it reads `aad` for the tag, so AAD
 * inside the output would be authenticated after being overwritten.) The inputs may
 * overlap each other, and the ciphertext and tag may be adjacent in one buffer.
 * open verifies the tag (constant-time comparison) before it decrypts: on a mismatch
 * it returns -1 with errno EBADMSG and the `length` bytes of `plaintext` are zeroed.
 */
#define SLOP_CHACHA20_POLY1305_KEY_SIZE 32
#define SLOP_CHACHA20_POLY1305_NONCE_SIZE 12
#define SLOP_CHACHA20_POLY1305_TAG_SIZE 16
#define SLOP_CHACHA20_POLY1305_MAX_LENGTH 274877906880UL

int slop_chacha20_poly1305_seal(const unsigned char key[32], const unsigned char nonce[12],
                                const void *aad, size_t aad_length, const void *plaintext,
                                size_t length, unsigned char *ciphertext,
                                unsigned char tag[16]);
int slop_chacha20_poly1305_open(const unsigned char key[32], const unsigned char nonce[12],
                                const void *aad, size_t aad_length, const void *ciphertext,
                                size_t length, const unsigned char tag[16],
                                unsigned char *plaintext);

/*
 * AES-128-GCM (NIST SP 800-38D) with a 12-byte nonce and a 16-byte tag, the AEAD of
 * TLS_AES_128_GCM_SHA256. The same rules as the ChaCha20-Poly1305 functions above
 * (aliasing and in-place use, NULL pointers, EBADMSG and a zeroed output on a
 * mismatch). Limits
 * (SP 800-38D section 5.2.1.1): a text of at most 2^36 - 32 bytes and AAD of at most
 * 2^61 - 1 bytes; longer gives EINVAL. Table-free and slow (D-094).
 */
#define SLOP_AES128_GCM_KEY_SIZE 16
#define SLOP_AES128_GCM_NONCE_SIZE 12
#define SLOP_AES128_GCM_TAG_SIZE 16
#define SLOP_AES128_GCM_MAX_LENGTH 68719476704UL
#define SLOP_AES128_GCM_MAX_AAD_LENGTH 2305843009213693951UL

int slop_aes128_gcm_seal(const unsigned char key[16], const unsigned char nonce[12],
                         const void *aad, size_t aad_length, const void *plaintext,
                         size_t length, unsigned char *ciphertext, unsigned char tag[16]);
int slop_aes128_gcm_open(const unsigned char key[16], const unsigned char nonce[12],
                         const void *aad, size_t aad_length, const void *ciphertext,
                         size_t length, const unsigned char tag[16],
                         unsigned char *plaintext);

/*
 * X25519 (RFC 7748 section 5). The scalar (private key) is 32 random bytes from
 * slop_getrandom; it is clamped here. The output may overlap the inputs. EINVAL for a
 * NULL pointer (nothing is written).
 * slop_x25519 computes the shared secret X25519(scalar, point). An all-zero result
 * means the peer's value has small order: RFC 8446 section 7.4.2 requires the
 * handshake to stop (an illegal_parameter alert), so it returns -1 with errno EBADMSG,
 * bad data from the peer as for an AEAD tag mismatch; `out` is then all zero.
 */
#define SLOP_X25519_SIZE 32

int slop_x25519(unsigned char out[SLOP_X25519_SIZE],
                const unsigned char scalar[SLOP_X25519_SIZE],
                const unsigned char point[SLOP_X25519_SIZE]);
/* public_key = X25519(scalar, 9), the value sent to the peer. */
int slop_x25519_public_key(unsigned char public_key[SLOP_X25519_SIZE],
                           const unsigned char scalar[SLOP_X25519_SIZE]);

/*
 * Public-key primitives for the TLS 1.3 client and X.509 (Stage 8 #13 part 2, D-110):
 * P-256 key pairs and ECDH, ECDSA verification over P-256/SHA-256 and P-384/SHA-384,
 * RSA PKCS#1 v1.5 and PSS verification. Verified against the vectors named in
 * slopcrypto-test-pubkey.c; not independently reviewed and not to be described as
 * secure. All return 0 or -1 with errno; pointers must not be NULL, except `message`
 * when `length` is 0 (EINVAL). Verification has no signing counterpart and never
 * touches a private key; its inputs are public and it is not constant time. The
 * verification functions only read their inputs, which may overlap each other in any
 * way. The internal arithmetic (bignum.h, ecp.h, rsa.h in slopcrypto/src) has external
 * linkage for the tests but is not part of this interface.
 * What is accepted is the owners' decision (D-110, 2026-12-07): EC public keys in
 * uncompressed form only (compressed points are refused); ECDSA only as P-256 with
 * SHA-256 and P-384 with SHA-384 (there is no function for another pair); RSA as below.
 */
#define SLOP_P256_PRIVATE_KEY_SIZE 32
#define SLOP_P256_PUBLIC_KEY_SIZE 65   /* 0x04 || X || Y (SEC 1 uncompressed form) */
#define SLOP_P256_SHARED_SIZE 32
#define SLOP_P384_PUBLIC_KEY_SIZE 97
#define SLOP_ECDSA_P256_SIGNATURE_SIZE 64 /* r || s, 32 big-endian bytes each */
#define SLOP_ECDSA_P384_SIGNATURE_SIZE 96 /* r || s, 48 big-endian bytes each */

/* The public key of a P-256 private key: 32 big-endian bytes, which must be in
 * [1, n - 1]. Make one with slop_getrandom; if this returns EINVAL for it (a chance
 * below 2^-32), draw new bytes. EINVAL also for a NULL pointer; on EINVAL for the key
 * `public_key` is zeroed. Constant time in the private key. `public_key` may overlap
 * the private key (it is written after the key is read). */
int slop_p256_public_key(unsigned char public_key[SLOP_P256_PUBLIC_KEY_SIZE],
                         const unsigned char private_key[SLOP_P256_PRIVATE_KEY_SIZE]);

/* P-256 ECDH (SEC 1 3.3.1; RFC 8446 7.4.2): `shared` = the x-coordinate of
 * private_key * peer_public_key. The peer's key must be the uncompressed form of a
 * point on the curve with coordinates below p: anything else is bad data from the peer
 * (a protocol error, RFC 8446 requires an illegal_parameter alert) and gives EBADMSG,
 * as does a result at infinity. A private key outside [1, n - 1] or a NULL pointer
 * gives EINVAL. On every error with valid pointers `shared` is zeroed. Constant time in
 * the private key. `shared` may overlap either input (it is written last). */
int slop_p256_ecdh(unsigned char shared[SLOP_P256_SHARED_SIZE],
                   const unsigned char private_key[SLOP_P256_PRIVATE_KEY_SIZE],
                   const unsigned char peer_public_key[SLOP_P256_PUBLIC_KEY_SIZE]);

/* ECDSA verification (FIPS 186-5 6.4.2) of `message` with an uncompressed public key
 * (a compressed one is refused with EINVAL), hashed with the curve's own hash.
 * 0 if the signature is valid; EINVAL if the public key is unusable (malformed, a
 * coordinate >= p, not on the curve) or a pointer is NULL; EBADMSG if r or s is
 * outside [1, n - 1] or the signature does not match. A key comes from a certificate,
 * so EINVAL here means "this key cannot be used", not only a programming error. */
int slop_ecdsa_p256_sha256_verify(const unsigned char public_key[SLOP_P256_PUBLIC_KEY_SIZE],
                                  const void *message, size_t length,
                                  const unsigned char signature[SLOP_ECDSA_P256_SIGNATURE_SIZE]);
int slop_ecdsa_p384_sha384_verify(const unsigned char public_key[SLOP_P384_PUBLIC_KEY_SIZE],
                                  const void *message, size_t length,
                                  const unsigned char signature[SLOP_ECDSA_P384_SIGNATURE_SIZE]);

/* RSA verification policy, the one place it is defined (the owners' answers in D-110):
 * moduli of 2048 to 4096 bits, public exponent 65537 only, these hashes; PKCS#1 v1.5
 * only with the DER DigestInfo that includes the NULL parameters; PSS only with MGF1 of
 * the message hash and a salt as long as the hash. Tests may use smaller keys (RFC
 * 8448's 1024-bit key) only through a test-only entry that libslopcrypto.a does not
 * contain (D-110). */
#define SLOP_RSA_MIN_MODULUS_BITS 2048
#define SLOP_RSA_MAX_MODULUS_BITS 4096
#define SLOP_RSA_PUBLIC_EXPONENT 65537
#define SLOP_HASH_SHA256 1
#define SLOP_HASH_SHA384 2
#define SLOP_HASH_SHA512 3

/* RSASSA-PKCS1-v1_5 and RSASSA-PSS verification (RFC 8017 8.2.2 and 8.1.2) of
 * `message`, hashed with `hash` (a SLOP_HASH_* value). The modulus and exponent are
 * big-endian with no leading zero byte; the signature must be exactly as long as the
 * modulus. PSS uses MGF1 with the same hash and a salt as long as the hash (as TLS 1.3
 * requires); any other salt length or MGF1 hash does not verify. 0 if valid; EINVAL for an unknown hash, a modulus that is even or not
 * 2048-4096 bits, or an exponent other than 65537 (01 00 01), or a NULL pointer (an
 * unusable key, as for ECDSA); EBADMSG for a signature of the wrong length, a
 * signature >= the modulus, or one that does not verify. */
int slop_rsa_pkcs1_v15_verify(const unsigned char *modulus, size_t modulus_length,
                              const unsigned char *exponent, size_t exponent_length,
                              int hash, const void *message, size_t length,
                              const unsigned char *signature, size_t signature_length);
int slop_rsa_pss_verify(const unsigned char *modulus, size_t modulus_length,
                        const unsigned char *exponent, size_t exponent_length, int hash,
                        const void *message, size_t length,
                        const unsigned char *signature, size_t signature_length);

/* Fill `buffer` from getrandom(2), retrying EINTR. Returns 0 or -1 with errno. */
int slop_getrandom(void *buffer, size_t length);

/* Constant-time comparison: 1 if equal, 0 otherwise. */
int slop_constant_time_equal(const void *left, const void *right, size_t length);

/* Overwrite `length` bytes with zeros through volatile stores, so a wipe of a dead
 * secret (password, key, derived hash) is not removed by the optimiser. */
void slop_wipe(void *buffer, size_t length);

#endif
