#ifndef SLOPCRYPTO_SHA256_H
#define SLOPCRYPTO_SHA256_H

#include <stddef.h>

/* Internal streaming context; the public API is one-shot. */
typedef struct {
    unsigned int state[8];
    unsigned long bit_length;
    unsigned char block[64];
    size_t used;
} slop_sha256_ctx;

void slop_sha256_init(slop_sha256_ctx *ctx);
void slop_sha256_update(slop_sha256_ctx *ctx, const void *data, size_t length);
void slop_sha256_final(slop_sha256_ctx *ctx, unsigned char out[32]);

#endif
