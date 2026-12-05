/*
 * HMAC-SHA256 (RFC 2104, RFC 4231).
 */

#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "sha256.h"

void slop_hmac_sha256(const void *key, size_t key_length, const void *data,
                      size_t length, unsigned char out[32])
{
    unsigned char block[64];
    unsigned char inner[32];
    unsigned char outer[32];
    slop_sha256_ctx ctx;
    size_t i;

    memset(block, 0, sizeof block);
    if (key_length > sizeof block) {
        unsigned char digest[32];

        slop_sha256(key, key_length, digest);
        memcpy(block, digest, sizeof digest);
    } else if (key_length > 0) {
        memcpy(block, key, key_length);
    }

    for (i = 0; i < sizeof block; i++)
        block[i] ^= 0x36U;
    slop_sha256_init(&ctx);
    slop_sha256_update(&ctx, block, sizeof block);
    slop_sha256_update(&ctx, data, length);
    slop_sha256_final(&ctx, inner);

    for (i = 0; i < sizeof block; i++)
        block[i] ^= 0x36U ^ 0x5cU;
    slop_sha256_init(&ctx);
    slop_sha256_update(&ctx, block, sizeof block);
    slop_sha256_update(&ctx, inner, sizeof inner);
    slop_sha256_final(&ctx, outer);

    memcpy(out, outer, sizeof outer);
}
