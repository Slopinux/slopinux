#ifndef SLOPCRYPTO_H
#define SLOPCRYPTO_H

#include <stddef.h>

/*
 * slopcrypto. Stage 6 #5a: SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256 and kernel
 * randomness. Stage 8 #1: SHA-512 and Ed25519 (D-061). These primitives are verified
 * against published vectors; they have not had an independent review.
 */

#define SLOP_SHA256_DIGEST_SIZE 32
#define SLOP_SHA256_BLOCK_SIZE 64
#define SLOP_PBKDF2_SALT_SIZE 16

void slop_sha256(const void *data, size_t length,
                 unsigned char out[SLOP_SHA256_DIGEST_SIZE]);

/* Streaming SHA-256: init, any number of updates, one final. */
typedef struct {
    unsigned int state[8];
    unsigned long bit_length;
    unsigned char block[SLOP_SHA256_BLOCK_SIZE];
    size_t used;
} slop_sha256_ctx;

void slop_sha256_init(slop_sha256_ctx *ctx);
void slop_sha256_update(slop_sha256_ctx *ctx, const void *data, size_t length);
void slop_sha256_final(slop_sha256_ctx *ctx, unsigned char out[SLOP_SHA256_DIGEST_SIZE]);

#define SLOP_SHA512_DIGEST_SIZE 64
#define SLOP_SHA512_BLOCK_SIZE 128

/*
 * SHA-512 (FIPS 180-4). The message length is counted in 64 bits, so one context
 * hashes at most 2^61-1 bytes; that is far beyond any input Slopinux feeds it.
 */
typedef struct {
    unsigned long state[8];
    unsigned long byte_length;
    unsigned char block[SLOP_SHA512_BLOCK_SIZE];
    size_t used;
} slop_sha512_ctx;

void slop_sha512_init(slop_sha512_ctx *ctx);
void slop_sha512_update(slop_sha512_ctx *ctx, const void *data, size_t length);
void slop_sha512_final(slop_sha512_ctx *ctx, unsigned char out[SLOP_SHA512_DIGEST_SIZE]);
void slop_sha512(const void *data, size_t length,
                 unsigned char out[SLOP_SHA512_DIGEST_SIZE]);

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

/* Fill `buffer` from getrandom(2), retrying EINTR. Returns 0 or -1 with errno. */
int slop_getrandom(void *buffer, size_t length);

/* Constant-time comparison: 1 if equal, 0 otherwise. */
int slop_constant_time_equal(const void *left, const void *right, size_t length);

/*
 * Ed25519 (RFC 8032 §5.1, D-061). A secret key is the 32-byte seed of RFC 8032; the
 * public key is derived from it, so signing cannot be given a mismatched public key.
 * Verification is strict: it returns 1 only when the signature, the public key and
 * the R half decode canonically, S < L, and [S]B = R + [k]A (cofactorless). Any other
 * input returns 0. Signing and key derivation run in constant time with respect to
 * the seed; verification handles only public data and is variable time.
 */
#define SLOP_ED25519_SEED_SIZE 32
#define SLOP_ED25519_PUBLIC_KEY_SIZE 32
#define SLOP_ED25519_SIGNATURE_SIZE 64

void slop_ed25519_public_key(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                             unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE]);
void slop_ed25519_sign(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                       const void *message, size_t length,
                       unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE]);
int slop_ed25519_verify(const unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE],
                        const void *message, size_t length,
                        const unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE]);

/* Overwrite `length` bytes with zeros in a way the compiler may not remove. */
void slop_wipe(void *buffer, size_t length);

#endif
