/*
 * Poly1305 (RFC 8439 section 2.5), Stage 8 #13, D-094. Written from the RFC text.
 *
 * The accumulator h and the clamped r are numbers modulo p = 2^130 - 5 held as five
 * 26-bit limbs, so every limb product fits in 64 bits with room for the sums: no
 * 128-bit arithmetic and no compiler helper. 2^130 = 5 (mod p), so a product term
 * with weight 2^(26 (i + j)), i + j >= 5, is folded into limb i + j - 5 times 5.
 *
 * Constant time: the per-block work is the same for every value; the final reduction
 * to [0, p) computes h - p unconditionally and keeps one of the two through a mask.
 * The message length decides the number of blocks; it is public.
 */

#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "poly1305.h"

#define MASK26 0x3ffffffUL

static unsigned long load_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

void slop_poly1305_init(slop_poly1305_ctx *ctx, const unsigned char key[32])
{
    unsigned long t0 = load_le32(key);
    unsigned long t1 = load_le32(key + 4);
    unsigned long t2 = load_le32(key + 8);
    unsigned long t3 = load_le32(key + 12);
    unsigned int i;

    /* r = key[0..15] little-endian, clamped (section 2.5): the top four bits of
     * bytes 3, 7, 11 and 15 and the bottom two bits of bytes 4, 8 and 12 cleared. */
    t0 &= 0x0fffffffUL;
    t1 &= 0x0ffffffcUL;
    t2 &= 0x0ffffffcUL;
    t3 &= 0x0ffffffcUL;
    ctx->r[0] = t0 & MASK26;
    ctx->r[1] = ((t0 >> 26) | (t1 << 6)) & MASK26;
    ctx->r[2] = ((t1 >> 20) | (t2 << 12)) & MASK26;
    ctx->r[3] = ((t2 >> 14) | (t3 << 18)) & MASK26;
    ctx->r[4] = t3 >> 8;
    for (i = 0; i < 5; i++)
        ctx->h[i] = 0;
    for (i = 0; i < 4; i++)
        ctx->s[i] = (unsigned int)load_le32(key + 16 + 4U * i);
    ctx->used = 0;
}

/* h = (h + n) * r mod p for one 16-byte block, where n is the block as a
 * little-endian number plus 2^(8 * 16) (`high` = 1) or the already padded last
 * partial block (`high` = 0; the 0x01 byte is inside the block). */
static void block(slop_poly1305_ctx *ctx, const unsigned char m[16], unsigned long high)
{
    unsigned long t0 = load_le32(m);
    unsigned long t1 = load_le32(m + 4);
    unsigned long t2 = load_le32(m + 8);
    unsigned long t3 = load_le32(m + 12);
    unsigned long *h = ctx->h;
    const unsigned long *r = ctx->r;
    unsigned long r5_1 = r[1] * 5UL, r5_2 = r[2] * 5UL, r5_3 = r[3] * 5UL;
    unsigned long r5_4 = r[4] * 5UL;
    unsigned long d0, d1, d2, d3, d4, c;

    /* Limbs below 2^26 (limb 1 below 2^26 + 2^11 after the last carry), plus the
     * block's limbs below 2^26: every limb is below 2^27 + 2^11. */
    h[0] += t0 & MASK26;
    h[1] += ((t0 >> 26) | (t1 << 6)) & MASK26;
    h[2] += ((t1 >> 20) | (t2 << 12)) & MASK26;
    h[3] += ((t2 >> 14) | (t3 << 18)) & MASK26;
    h[4] += (t3 >> 8) | (high << 24);

    /* r limbs are below 2^26, 5 r below 2^29, so each product is below 2^57 and the
     * five-term sums below 2^60. */
    d0 = h[0] * r[0] + h[1] * r5_4 + h[2] * r5_3 + h[3] * r5_2 + h[4] * r5_1;
    d1 = h[0] * r[1] + h[1] * r[0] + h[2] * r5_4 + h[3] * r5_3 + h[4] * r5_2;
    d2 = h[0] * r[2] + h[1] * r[1] + h[2] * r[0] + h[3] * r5_4 + h[4] * r5_3;
    d3 = h[0] * r[3] + h[1] * r[2] + h[2] * r[1] + h[3] * r[0] + h[4] * r5_4;
    d4 = h[0] * r[4] + h[1] * r[3] + h[2] * r[2] + h[3] * r[1] + h[4] * r[0];

    c = d0 >> 26; h[0] = d0 & MASK26; d1 += c;
    c = d1 >> 26; h[1] = d1 & MASK26; d2 += c;
    c = d2 >> 26; h[2] = d2 & MASK26; d3 += c;
    c = d3 >> 26; h[3] = d3 & MASK26; d4 += c;
    c = d4 >> 26; h[4] = d4 & MASK26;
    /* c is below 2^34, 5 c below 2^37; one more carry brings limb 0 below 2^26 and
     * leaves limb 1 below 2^26 + 2^11. */
    h[0] += c * 5UL;
    c = h[0] >> 26; h[0] &= MASK26; h[1] += c;
}

void slop_poly1305_update(slop_poly1305_ctx *ctx, const void *data, size_t length)
{
    const unsigned char *bytes = data;

    while (length > 0) {
        size_t take = 16U - ctx->used;

        if (take > length)
            take = length;
        memcpy(ctx->block + ctx->used, bytes, take);
        ctx->used += take;
        bytes += take;
        length -= take;
        if (ctx->used == 16U) {
            block(ctx, ctx->block, 1);
            ctx->used = 0;
        }
    }
}

/* One pass of carries through all limbs, limb 4's carry folded into limb 0 times 5. */
static void carry_all(unsigned long h[5])
{
    unsigned long c;

    c = h[0] >> 26; h[0] &= MASK26; h[1] += c;
    c = h[1] >> 26; h[1] &= MASK26; h[2] += c;
    c = h[2] >> 26; h[2] &= MASK26; h[3] += c;
    c = h[3] >> 26; h[3] &= MASK26; h[4] += c;
    c = h[4] >> 26; h[4] &= MASK26; h[0] += c * 5UL;
}

/* Store the low 32 bits of `w` little-endian. */
static void store_le32(unsigned char *p, unsigned long w)
{
    p[0] = (unsigned char)w;
    p[1] = (unsigned char)(w >> 8);
    p[2] = (unsigned char)(w >> 16);
    p[3] = (unsigned char)(w >> 24);
}

void slop_poly1305_final(slop_poly1305_ctx *ctx, unsigned char tag[16])
{
    unsigned long *h = ctx->h;
    unsigned long g[5];
    unsigned long c, mask, w0, w1, w2, w3, sum;

    /* The last partial block: append 0x01, pad with zeros, no 2^128 term. The block
     * count and the length are public; this is the function's only branch
     * (slopcrypto-test.sh). */
    if (ctx->used > 0) {
        ctx->block[ctx->used] = 1;
        memset(ctx->block + ctx->used + 1, 0, 16U - ctx->used - 1U);
        block(ctx, ctx->block, 0);
    }

    /* Two passes make every limb canonical (below 2^26): after the first, only
     * limb 0 can be 2^26 or more, by less than 5; in the second a carry out of limb 4
     * needs a carry out of limb 0, which leaves limb 0 below 5 before 5 is added. So
     * h is a 130-bit number below 2^130 < 2p. */
    carry_all(h);
    carry_all(h);

    /* g = h + 5 - 2^130 = h - p. If h >= p, adding 5 carries out of bit 130, and the
     * result is h - p; otherwise keep h. Written out without loops, so the compiled
     * select has no branch at all. */
    g[0] = h[0] + 5UL;
    c = g[0] >> 26; g[0] &= MASK26;
    g[1] = h[1] + c; c = g[1] >> 26; g[1] &= MASK26;
    g[2] = h[2] + c; c = g[2] >> 26; g[2] &= MASK26;
    g[3] = h[3] + c; c = g[3] >> 26; g[3] &= MASK26;
    g[4] = h[4] + c; c = g[4] >> 26; g[4] &= MASK26;
    mask = 0UL - c;
    h[0] = (h[0] & ~mask) | (g[0] & mask);
    h[1] = (h[1] & ~mask) | (g[1] & mask);
    h[2] = (h[2] & ~mask) | (g[2] & mask);
    h[3] = (h[3] & ~mask) | (g[3] & mask);
    h[4] = (h[4] & ~mask) | (g[4] & mask);

    /* tag = (h + s) mod 2^128, little-endian. */
    w0 = (h[0] | (h[1] << 26)) & 0xffffffffUL;
    w1 = ((h[1] >> 6) | (h[2] << 20)) & 0xffffffffUL;
    w2 = ((h[2] >> 12) | (h[3] << 14)) & 0xffffffffUL;
    w3 = ((h[3] >> 18) | (h[4] << 8)) & 0xffffffffUL;
    sum = w0 + ctx->s[0];
    w0 = sum & 0xffffffffUL;
    sum = w1 + ctx->s[1] + (sum >> 32);
    w1 = sum & 0xffffffffUL;
    sum = w2 + ctx->s[2] + (sum >> 32);
    w2 = sum & 0xffffffffUL;
    sum = w3 + ctx->s[3] + (sum >> 32);
    w3 = sum & 0xffffffffUL;
    store_le32(tag, w0);
    store_le32(tag + 4, w1);
    store_le32(tag + 8, w2);
    store_le32(tag + 12, w3);

    slop_wipe(g, sizeof g);
    slop_wipe(ctx, sizeof *ctx);
}

void slop_poly1305(const unsigned char key[32], const void *data, size_t length,
                   unsigned char tag[16])
{
    slop_poly1305_ctx ctx;

    slop_poly1305_init(&ctx, key);
    slop_poly1305_update(&ctx, data, length);
    slop_poly1305_final(&ctx, tag);
}
