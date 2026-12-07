/*
 * AEAD_CHACHA20_POLY1305 (RFC 8439 section 2.8), Stage 8 #13, D-094.
 *
 * The Poly1305 one-time key is the first half of ChaCha20 block 0 (section 2.6); the
 * text is encrypted from block 1; the tag covers AAD | pad16 | ciphertext | pad16 |
 * len(AAD) | len(ciphertext), the lengths as 64-bit little-endian numbers.
 *
 * Opening verifies the tag with slop_constant_time_equal before anything is decrypted:
 * on a mismatch no plaintext is computed and the output buffer is zeroed.
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "chacha20.h"
#include "poly1305.h"

static void store_le64(unsigned char *p, unsigned long value)
{
    unsigned int i;

    for (i = 0; i < 8; i++)
        p[i] = (unsigned char)(value >> (8U * i));
}

static void compute_tag(const unsigned char key[32], const unsigned char nonce[12],
                        const void *aad, size_t aad_length, const void *ciphertext,
                        size_t length, unsigned char tag[16])
{
    static const unsigned char zeros[16];
    unsigned char block0[64];
    unsigned char lengths[16];
    slop_poly1305_ctx ctx;

    slop_chacha20_block(key, 0, nonce, block0);
    slop_poly1305_init(&ctx, block0);
    slop_poly1305_update(&ctx, aad, aad_length);
    slop_poly1305_update(&ctx, zeros, (16U - aad_length % 16U) % 16U);
    slop_poly1305_update(&ctx, ciphertext, length);
    slop_poly1305_update(&ctx, zeros, (16U - length % 16U) % 16U);
    store_le64(lengths, (unsigned long)aad_length);
    store_le64(lengths + 8, (unsigned long)length);
    slop_poly1305_update(&ctx, lengths, sizeof lengths);
    slop_poly1305_final(&ctx, tag);
    slop_wipe(block0, sizeof block0);
}

/* The common argument checks: 0, or -1 with errno EINVAL. */
static int check(const unsigned char *key, const unsigned char *nonce, const void *aad,
                 size_t aad_length, const void *in, const void *out, size_t length,
                 const unsigned char *tag)
{
    if (key == NULL || nonce == NULL || tag == NULL ||
        (aad == NULL && aad_length != 0) ||
        ((in == NULL || out == NULL) && length != 0) ||
        length > SLOP_CHACHA20_POLY1305_MAX_LENGTH) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int slop_chacha20_poly1305_seal(const unsigned char key[32], const unsigned char nonce[12],
                                const void *aad, size_t aad_length, const void *plaintext,
                                size_t length, unsigned char *ciphertext,
                                unsigned char tag[16])
{
    if (check(key, nonce, aad, aad_length, plaintext, ciphertext, length, tag) != 0)
        return -1;
    /* Cannot fail: the length check above keeps the counter within 32 bits. */
    if (slop_chacha20_xor(key, 1, nonce, plaintext, ciphertext, length) != 0)
        return -1;
    compute_tag(key, nonce, aad, aad_length, ciphertext, length, tag);
    return 0;
}

int slop_chacha20_poly1305_open(const unsigned char key[32], const unsigned char nonce[12],
                                const void *aad, size_t aad_length, const void *ciphertext,
                                size_t length, const unsigned char tag[16],
                                unsigned char *plaintext)
{
    unsigned char expected[16];
    int equal;

    if (check(key, nonce, aad, aad_length, ciphertext, plaintext, length, tag) != 0)
        return -1;
    compute_tag(key, nonce, aad, aad_length, ciphertext, length, expected);
    equal = slop_constant_time_equal(expected, tag, sizeof expected);
    slop_wipe(expected, sizeof expected);
    if (!equal) {
        if (length != 0)
            memset(plaintext, 0, length);
        errno = EBADMSG;
        return -1;
    }
    return slop_chacha20_xor(key, 1, nonce, ciphertext, plaintext, length);
}
