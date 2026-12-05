/*
 * HMAC-SHA256 (RFC 2104, RFC 4231).
 */

#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "hmac.h"
#include "sha256.h"

void slop_hmac_sha256_setkey(slop_hmac_sha256_key *key, const void *secret,
                             size_t secret_length)
{
    unsigned char block[64];
    size_t i;

    memset(block, 0, sizeof block);
    if (secret_length > sizeof block)
        slop_sha256(secret, secret_length, block);
    else if (secret_length > 0)
        memcpy(block, secret, secret_length);

    for (i = 0; i < sizeof block; i++)
        block[i] ^= 0x36U;
    slop_sha256_init(&key->inner);
    slop_sha256_update(&key->inner, block, sizeof block);

    for (i = 0; i < sizeof block; i++)
        block[i] ^= 0x36U ^ 0x5cU;
    slop_sha256_init(&key->outer);
    slop_sha256_update(&key->outer, block, sizeof block);

    slop_wipe(block, sizeof block);
}

void slop_hmac_sha256_mac(const slop_hmac_sha256_key *key, const void *data,
                          size_t length, unsigned char out[32])
{
    slop_sha256_ctx ctx;
    unsigned char inner[32];

    ctx = key->inner;
    slop_sha256_update(&ctx, data, length);
    slop_sha256_final(&ctx, inner);

    ctx = key->outer;
    slop_sha256_update(&ctx, inner, sizeof inner);
    /* `out` may alias `data`; it is written only after `data` was consumed. */
    slop_sha256_final(&ctx, out);

    slop_wipe(inner, sizeof inner);
    slop_wipe(&ctx, sizeof ctx);
}

void slop_hmac_sha256(const void *key, size_t key_length, const void *data,
                      size_t length, unsigned char out[32])
{
    slop_hmac_sha256_key keyed;

    slop_hmac_sha256_setkey(&keyed, key, key_length);
    slop_hmac_sha256_mac(&keyed, data, length, out);
    slop_wipe(&keyed, sizeof keyed);
}
