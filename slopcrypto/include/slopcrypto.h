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
 * PBKDF2-HMAC-SHA256 (RFC 8018). Returns 0, or -1 with errno set (EINVAL for a zero
 * iteration count or an output longer than the PBKDF2 limit, EIO if getrandom or the
 * kernel fails). The output length may be any positive size up to 2^32-1 blocks.
 */
int slop_pbkdf2_sha256(const unsigned char *password, size_t password_length,
                       const unsigned char *salt, size_t salt_length,
                       unsigned long iterations, unsigned char *out,
                       size_t out_length);

/* Fill `buffer` from getrandom(2), retrying EINTR. Returns 0 or -1 with errno. */
int slop_getrandom(void *buffer, size_t length);

/* Constant-time comparison: 1 if equal, 0 otherwise. */
int slop_constant_time_equal(const void *left, const void *right, size_t length);

#endif
