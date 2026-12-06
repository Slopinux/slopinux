/*
 * HKDF with HMAC-SHA256 (RFC 5869), for the TLS 1.3 key schedule (RFC 8446 section 7.1;
 * Stage 8 #13, D-094). HKDF-Expand-Label is TLS framing and belongs to the TLS library.
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "hmac.h"
#include "sha256.h"

int slop_hkdf_sha256_extract(const void *salt, size_t salt_length, const void *ikm,
                             size_t ikm_length, unsigned char prk[32])
{
    /* RFC 5869 section 2.2: a missing salt is HashLen zero bytes. HMAC pads a shorter
     * key with zeros anyway, so this only makes the rule explicit. */
    static const unsigned char zeros[SLOP_SHA256_DIGEST_SIZE];

    if (prk == NULL || (salt == NULL && salt_length != 0) ||
        (ikm == NULL && ikm_length != 0)) {
        errno = EINVAL;
        return -1;
    }
    if (salt_length == 0) {
        salt = zeros;
        salt_length = sizeof zeros;
    }
    /* HMAC absorbs the key first and writes `prk` last, so it may overlap both. */
    slop_hmac_sha256(salt, salt_length, ikm, ikm_length, prk);
    return 0;
}

int slop_hkdf_sha256_expand(const unsigned char *prk, size_t prk_length,
                            const void *info, size_t info_length, unsigned char *out,
                            size_t out_length)
{
    slop_hmac_sha256_key key;
    slop_sha256_ctx ctx;
    unsigned char block[SLOP_SHA256_DIGEST_SIZE];
    unsigned char inner[SLOP_SHA256_DIGEST_SIZE];
    unsigned char counter;
    size_t done = 0;

    /* RFC 5869 section 2.3: PRK is at least HashLen bytes and L at most 255 HashLen. */
    if (prk == NULL || prk_length < SLOP_SHA256_DIGEST_SIZE || out == NULL ||
        out_length == 0 || out_length > 255U * SLOP_SHA256_DIGEST_SIZE ||
        (info == NULL && info_length != 0)) {
        errno = EINVAL;
        return -1;
    }

    /* The key is absorbed before anything is written, so `out` may overlap `prk`. */
    slop_hmac_sha256_setkey(&key, prk, prk_length);
    for (counter = 1; done < out_length; counter++) {
        size_t take = out_length - done;

        /* T(n) = HMAC(PRK, T(n-1) | info | n), T(0) empty. */
        ctx = key.inner;
        if (counter > 1)
            slop_sha256_update(&ctx, block, sizeof block);
        slop_sha256_update(&ctx, info, info_length);
        slop_sha256_update(&ctx, &counter, 1);
        slop_sha256_final(&ctx, inner);
        ctx = key.outer;
        slop_sha256_update(&ctx, inner, sizeof inner);
        slop_sha256_final(&ctx, block);

        if (take > sizeof block)
            take = sizeof block;
        memcpy(out + done, block, take);
        done += take;
    }

    slop_wipe(&key, sizeof key);
    slop_wipe(&ctx, sizeof ctx);
    slop_wipe(block, sizeof block);
    slop_wipe(inner, sizeof inner);
    return 0;
}
