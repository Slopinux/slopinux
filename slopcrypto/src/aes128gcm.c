/*
 * AES-128-GCM (NIST SP 800-38D; the GCM specification by McGrew and Viega), Stage 8
 * #13, D-094, with the parameters of TLS_AES_128_GCM_SHA256 (RFC 8446, RFC 5116
 * AEAD_AES_128_GCM): 96-bit nonces and 128-bit tags only.
 *
 * H = E(K, 0^128); J0 = nonce | 0^31 | 1; the text is encrypted in counter mode from
 * inc32(J0); tag = GHASH(H, A, C) XOR E(K, J0), where GHASH runs over A and C, each
 * padded with zeros to a whole block, then len(A) | len(C) in bits as two 64-bit
 * big-endian numbers.
 *
 * GHASH multiplies with the bit-serial method of the specification (Algorithm 1 of
 * SP 800-38D section 6.3), every step done unconditionally: the conditional XOR and
 * the conditional reduction are masks made from the bit, not branches. Tables of
 * multiples of H (the fast software methods) are not used, because their lookups
 * would be indexed by secret data. Opening verifies the tag with
 * slop_constant_time_equal before anything is decrypted; on a mismatch the output
 * buffer is zeroed.
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "aes128.h"

static unsigned long load_be64(const unsigned char *p)
{
    unsigned long value = 0;
    unsigned int i;

    for (i = 0; i < 8; i++)
        value = (value << 8) | p[i];
    return value;
}

static void store_be64(unsigned char *p, unsigned long value)
{
    unsigned int i;

    for (i = 0; i < 8; i++)
        p[i] = (unsigned char)(value >> (56U - 8U * i));
}

void slop_gf128_mul(unsigned long x[2], const unsigned long h[2])
{
    /* Z = X . H: for i = 0..127, if bit i of X (bit 0 is the leftmost) is set,
     * Z ^= V; then V = V . P, a right shift with R = 11100001 | 0^120 added when the
     * bit shifted out was set. V starts at H. */
    unsigned long z0 = 0, z1 = 0;
    unsigned long v0 = h[0], v1 = h[1];
    unsigned int i;

    for (i = 0; i < 128; i++) {
        unsigned long bit = (x[i >> 6] >> (63U - (i & 63U))) & 1UL;
        unsigned long take = 0UL - bit;
        unsigned long reduce = 0UL - (v1 & 1UL);

        z0 ^= v0 & take;
        z1 ^= v1 & take;
        v1 = (v1 >> 1) | (v0 << 63);
        v0 = (v0 >> 1) ^ (0xe100000000000000UL & reduce);
    }
    x[0] = z0;
    x[1] = z1;
}

/* GHASH state: the accumulator X and the hash key H. */
typedef struct {
    unsigned long x[2];
    unsigned long h[2];
} ghash_state;

/* X = (X ^ block) . H for each 16-byte block of data, the last one zero-padded. */
static void ghash_absorb(ghash_state *g, const unsigned char *data, size_t length)
{
    unsigned char block[16];

    while (length > 0) {
        size_t take = length < 16U ? length : 16U;

        memset(block, 0, sizeof block);
        memcpy(block, data, take);
        g->x[0] ^= load_be64(block);
        g->x[1] ^= load_be64(block + 8);
        slop_gf128_mul(g->x, g->h);
        data += take;
        length -= take;
    }
    slop_wipe(block, sizeof block);
}

/* The counter block's last 32 bits as a big-endian number, plus one mod 2^32. */
static void inc32(unsigned char counter[16])
{
    unsigned int value = ((unsigned int)counter[12] << 24) |
                         ((unsigned int)counter[13] << 16) |
                         ((unsigned int)counter[14] << 8) | (unsigned int)counter[15];

    value++;
    counter[12] = (unsigned char)(value >> 24);
    counter[13] = (unsigned char)(value >> 16);
    counter[14] = (unsigned char)(value >> 8);
    counter[15] = (unsigned char)value;
}

/* out = in XOR the keystream E(K, inc32(J0)), E(K, inc32(inc32(J0))), ... */
static void ctr(const slop_aes128_key *schedule, const unsigned char j0[16],
                const unsigned char *in, unsigned char *out, size_t length)
{
    unsigned char counter[16];
    unsigned char keystream[16];

    memcpy(counter, j0, sizeof counter);
    while (length > 0) {
        size_t take = length < 16U ? length : 16U;
        size_t i;

        inc32(counter);
        slop_aes128_encrypt(schedule, counter, keystream);
        for (i = 0; i < take; i++)
            out[i] = (unsigned char)(in[i] ^ keystream[i]);
        in += take;
        out += take;
        length -= take;
    }
    slop_wipe(counter, sizeof counter);
    slop_wipe(keystream, sizeof keystream);
}

/* Key schedule, H and J0 for one operation. */
typedef struct {
    slop_aes128_key schedule;
    ghash_state ghash;
    unsigned char j0[16];
} gcm_state;

static void setup(gcm_state *st, const unsigned char key[16], const unsigned char nonce[12])
{
    unsigned char h[16];

    slop_aes128_init(&st->schedule, key);
    memset(h, 0, sizeof h);
    slop_aes128_encrypt(&st->schedule, h, h);
    st->ghash.h[0] = load_be64(h);
    st->ghash.h[1] = load_be64(h + 8);
    st->ghash.x[0] = st->ghash.x[1] = 0;
    memcpy(st->j0, nonce, 12);
    st->j0[12] = st->j0[13] = st->j0[14] = 0;
    st->j0[15] = 1;
    slop_wipe(h, sizeof h);
}

/* tag = GHASH(H, A, C) XOR E(K, J0). */
static void compute_tag(gcm_state *st, const void *aad, size_t aad_length,
                        const void *ciphertext, size_t length, unsigned char tag[16])
{
    unsigned char block[16];
    unsigned int i;

    ghash_absorb(&st->ghash, aad, aad_length);
    ghash_absorb(&st->ghash, ciphertext, length);
    store_be64(block, (unsigned long)aad_length * 8UL);
    store_be64(block + 8, (unsigned long)length * 8UL);
    ghash_absorb(&st->ghash, block, sizeof block);
    slop_aes128_encrypt(&st->schedule, st->j0, block);
    store_be64(tag, st->ghash.x[0]);
    store_be64(tag + 8, st->ghash.x[1]);
    for (i = 0; i < 16; i++)
        tag[i] ^= block[i];
    slop_wipe(block, sizeof block);
}

/* The common argument checks: 0, or -1 with errno EINVAL. */
static int check(const unsigned char *key, const unsigned char *nonce, const void *aad,
                 size_t aad_length, const void *in, const void *out, size_t length,
                 const unsigned char *tag)
{
    if (key == NULL || nonce == NULL || tag == NULL ||
        (aad == NULL && aad_length != 0) ||
        ((in == NULL || out == NULL) && length != 0) ||
        length > SLOP_AES128_GCM_MAX_LENGTH ||
        aad_length > SLOP_AES128_GCM_MAX_AAD_LENGTH) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int slop_aes128_gcm_seal(const unsigned char key[16], const unsigned char nonce[12],
                         const void *aad, size_t aad_length, const void *plaintext,
                         size_t length, unsigned char *ciphertext, unsigned char tag[16])
{
    gcm_state st;

    if (check(key, nonce, aad, aad_length, plaintext, ciphertext, length, tag) != 0)
        return -1;
    setup(&st, key, nonce);
    ctr(&st.schedule, st.j0, plaintext, ciphertext, length);
    compute_tag(&st, aad, aad_length, ciphertext, length, tag);
    slop_wipe(&st, sizeof st);
    return 0;
}

int slop_aes128_gcm_open(const unsigned char key[16], const unsigned char nonce[12],
                         const void *aad, size_t aad_length, const void *ciphertext,
                         size_t length, const unsigned char tag[16],
                         unsigned char *plaintext)
{
    gcm_state st;
    unsigned char expected[16];
    int equal;

    if (check(key, nonce, aad, aad_length, ciphertext, plaintext, length, tag) != 0)
        return -1;
    setup(&st, key, nonce);
    compute_tag(&st, aad, aad_length, ciphertext, length, expected);
    equal = slop_constant_time_equal(expected, tag, sizeof expected);
    slop_wipe(expected, sizeof expected);
    if (!equal) {
        slop_wipe(&st, sizeof st);
        if (length != 0)
            memset(plaintext, 0, length);
        errno = EBADMSG;
        return -1;
    }
    ctr(&st.schedule, st.j0, ciphertext, plaintext, length);
    slop_wipe(&st, sizeof st);
    return 0;
}
