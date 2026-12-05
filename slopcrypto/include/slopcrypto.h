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

/* Fill `buffer` from getrandom(2), retrying EINTR. Returns 0 or -1 with errno. */
int slop_getrandom(void *buffer, size_t length);

/* Constant-time comparison: 1 if equal, 0 otherwise. */
int slop_constant_time_equal(const void *left, const void *right, size_t length);

/* Overwrite `length` bytes with zeros through volatile stores, so a wipe of a dead
 * secret (password, key, derived hash) is not removed by the optimiser. */
void slop_wipe(void *buffer, size_t length);

#endif
