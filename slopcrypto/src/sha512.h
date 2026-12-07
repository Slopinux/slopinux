#ifndef SLOPCRYPTO_SHA512_H
#define SLOPCRYPTO_SHA512_H

#include <stddef.h>

/* Streaming SHA-512 and SHA-384 (FIPS 180-4), internal to slopcrypto. Both use this
 * context; final wipes it. Total input must be below 2^64 bytes. */
typedef struct {
    unsigned long state[8];
    unsigned long byte_length;
    size_t used;
    unsigned char block[128];
} slop_sha512_ctx;

void slop_sha512_init(slop_sha512_ctx *ctx);
void slop_sha512_update(slop_sha512_ctx *ctx, const void *data, size_t length);
void slop_sha512_final(slop_sha512_ctx *ctx, unsigned char out[64]);

/* SHA-384: init, then slop_sha512_update, then this final. */
void slop_sha384_init(slop_sha512_ctx *ctx);
void slop_sha384_final(slop_sha512_ctx *ctx, unsigned char out[48]);

#endif
