/*
 * Arithmetic in GF(2^255 - 19) for Ed25519 (RFC 8032 section 5.1, RFC 7748 section 4.1),
 * Stage 8 #2, D-066. Five 51-bit limbs in 64-bit words; products in unsigned __int128,
 * which GCC compiles to the x86_64 `mul` instruction (no compiler helper).
 *
 * A limb product with index i + j >= 5 stands for 2^(255 + 51 (i + j - 5)), and
 * 2^255 = 19 (mod p), so it is folded into limb i + j - 5 times 19.
 */

#include "ed25519-internal.h"

typedef unsigned __int128 u128;

#define MASK51 ((1UL << 51) - 1UL)

_Static_assert(sizeof(unsigned long) == 8, "fe25519 needs a 64-bit unsigned long");

/* Carry every limb into the next one, limb 4 into limb 0 times 19. Accepts limbs
 * below 2^63; returns limbs below 2^51, limb 1 below 2^51 + 2^13. */
static void carry(fe25519 *h)
{
    unsigned long *v = h->v;
    unsigned long c;

    c = v[0] >> 51; v[0] &= MASK51; v[1] += c;
    c = v[1] >> 51; v[1] &= MASK51; v[2] += c;
    c = v[2] >> 51; v[2] &= MASK51; v[3] += c;
    c = v[3] >> 51; v[3] &= MASK51; v[4] += c;
    c = v[4] >> 51; v[4] &= MASK51; v[0] += 19UL * c;
    c = v[0] >> 51; v[0] &= MASK51; v[1] += c;
}

void fe25519_from_int(fe25519 *h, unsigned long value)
{
    h->v[0] = value;
    h->v[1] = h->v[2] = h->v[3] = h->v[4] = 0;
    carry(h);
}

static unsigned long load_le64(const unsigned char *p)
{
    unsigned long value = 0;
    int i;

    for (i = 7; i >= 0; i--)
        value = (value << 8) | p[i];
    return value;
}

void fe25519_from_bytes(fe25519 *h, const unsigned char s[32])
{
    unsigned long w0 = load_le64(s);
    unsigned long w1 = load_le64(s + 8);
    unsigned long w2 = load_le64(s + 16);
    unsigned long w3 = load_le64(s + 24);

    h->v[0] = w0 & MASK51;
    h->v[1] = ((w0 >> 51) | (w1 << 13)) & MASK51;
    h->v[2] = ((w1 >> 38) | (w2 << 26)) & MASK51;
    h->v[3] = ((w2 >> 25) | (w3 << 39)) & MASK51;
    h->v[4] = (w3 >> 12) & MASK51;
}

void fe25519_to_bytes(unsigned char s[32], const fe25519 *f)
{
    fe25519 h = *f;
    unsigned long q;
    unsigned long w[4];
    int i, j;

    carry(&h);
    carry(&h);
    /* Now the value is below 2^255 + 2^13 < 2p. It is p or more exactly when
     * value + 19 reaches 2^255; q is that carry out of bit 255 (0 or 1). */
    q = (h.v[0] + 19UL) >> 51;
    q = (h.v[1] + q) >> 51;
    q = (h.v[2] + q) >> 51;
    q = (h.v[3] + q) >> 51;
    q = (h.v[4] + q) >> 51;
    /* Subtract q p: add 19 q and drop bit 255. */
    h.v[0] += 19UL * q;
    h.v[1] += h.v[0] >> 51; h.v[0] &= MASK51;
    h.v[2] += h.v[1] >> 51; h.v[1] &= MASK51;
    h.v[3] += h.v[2] >> 51; h.v[2] &= MASK51;
    h.v[4] += h.v[3] >> 51; h.v[3] &= MASK51;
    h.v[4] &= MASK51;

    w[0] = h.v[0] | (h.v[1] << 51);
    w[1] = (h.v[1] >> 13) | (h.v[2] << 38);
    w[2] = (h.v[2] >> 26) | (h.v[3] << 25);
    w[3] = (h.v[3] >> 39) | (h.v[4] << 12);
    for (i = 0; i < 4; i++)
        for (j = 0; j < 8; j++)
            s[8 * i + j] = (unsigned char)(w[i] >> (8 * j));
}

void fe25519_add(fe25519 *h, const fe25519 *f, const fe25519 *g)
{
    int i;

    for (i = 0; i < 5; i++)
        h->v[i] = f->v[i] + g->v[i];
    carry(h);
}

void fe25519_sub(fe25519 *h, const fe25519 *f, const fe25519 *g)
{
    /* f + 4p - g. The limbs of 4p are just below 2^53, and every element a function
     * here returns has limbs below 2^52, so no limb goes negative. Precondition: the
     * limbs of g are below 2^53 - 76 (true for any returned element). */
    static const unsigned long four_p[5] = {
        4UL * (MASK51 - 18UL), 4UL * MASK51, 4UL * MASK51, 4UL * MASK51, 4UL * MASK51
    };
    int i;

    for (i = 0; i < 5; i++)
        h->v[i] = f->v[i] + four_p[i] - g->v[i];
    carry(h);
}

void fe25519_neg(fe25519 *h, const fe25519 *f)
{
    fe25519 zero;

    fe25519_from_int(&zero, 0);
    fe25519_sub(h, &zero, f);
}

void fe25519_mul(fe25519 *h, const fe25519 *f, const fe25519 *g)
{
    const unsigned long *a = f->v;
    const unsigned long *b = g->v;
    /* With limbs below 2^54 each term is below 2^108 and 19 times it below 2^113;
     * five of them fit easily in 128 bits. */
    u128 r0 = (u128)a[0] * b[0] +
              (u128)19 * ((u128)a[1] * b[4] + (u128)a[2] * b[3] +
                          (u128)a[3] * b[2] + (u128)a[4] * b[1]);
    u128 r1 = (u128)a[0] * b[1] + (u128)a[1] * b[0] +
              (u128)19 * ((u128)a[2] * b[4] + (u128)a[3] * b[3] + (u128)a[4] * b[2]);
    u128 r2 = (u128)a[0] * b[2] + (u128)a[1] * b[1] + (u128)a[2] * b[0] +
              (u128)19 * ((u128)a[3] * b[4] + (u128)a[4] * b[3]);
    u128 r3 = (u128)a[0] * b[3] + (u128)a[1] * b[2] + (u128)a[2] * b[1] +
              (u128)a[3] * b[0] + (u128)19 * ((u128)a[4] * b[4]);
    u128 r4 = (u128)a[0] * b[4] + (u128)a[1] * b[3] + (u128)a[2] * b[2] +
              (u128)a[3] * b[1] + (u128)a[4] * b[0];

    r1 += r0 >> 51; r0 &= MASK51;
    r2 += r1 >> 51; r1 &= MASK51;
    r3 += r2 >> 51; r2 &= MASK51;
    r4 += r3 >> 51; r3 &= MASK51;
    r0 += (r4 >> 51) * 19U; r4 &= MASK51;
    r1 += r0 >> 51; r0 &= MASK51;

    h->v[0] = (unsigned long)r0;
    h->v[1] = (unsigned long)r1;
    h->v[2] = (unsigned long)r2;
    h->v[3] = (unsigned long)r3;
    h->v[4] = (unsigned long)r4;
}

void fe25519_square(fe25519 *h, const fe25519 *f)
{
    fe25519_mul(h, f, f);
}

/* h = f^e for a fixed, public 255-bit exponent (little-endian), by square and
 * multiply from the top bit. */
static void power(fe25519 *h, const fe25519 *f, const unsigned char e[32])
{
    fe25519 r;
    fe25519 base = *f;
    int bit;

    fe25519_from_int(&r, 1);
    for (bit = 254; bit >= 0; bit--) {
        fe25519_square(&r, &r);
        if ((e[bit >> 3] >> (bit & 7)) & 1)
            fe25519_mul(&r, &r, &base);
    }
    *h = r;
}

/* p - 2 and (p - 5) / 8, little-endian (computed from p = 2^255 - 19), and
 * (p - 1) / 4, used only by fe25519_sqrt_m1 to recompute the constant below in tests. */
static const unsigned char P_MINUS_2[32] = {
    0xeb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x7f
};
static const unsigned char P_MINUS_5_DIV_8[32] = {
    0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x0f
};
static const unsigned char P_MINUS_1_DIV_4[32] = {
    0xfb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x1f
};

void fe25519_invert(fe25519 *h, const fe25519 *f)
{
    power(h, f, P_MINUS_2);
}

void fe25519_pow_p58(fe25519 *h, const fe25519 *f)
{
    power(h, f, P_MINUS_5_DIV_8);
}

/* 2^((p-1)/4), as limbs computed with exact integers; slopcrypto-test checks it
 * against fe25519_sqrt_m1. */
const fe25519 fe25519_sqrt_m1_value = {{
    0x61b274a0ea0b0UL, 0x0d5a5fc8f189dUL, 0x7ef5e9cbd0c60UL, 0x78595a6804c9eUL,
    0x2b8324804fc1dUL
}};

void fe25519_sqrt_m1(fe25519 *h)
{
    fe25519 two;

    fe25519_from_int(&two, 2);
    power(h, &two, P_MINUS_1_DIV_4);
}

void fe25519_cmov(fe25519 *h, const fe25519 *g, unsigned int flag)
{
    /* Written out without a loop, so the compiled function has no conditional branch
     * at all; slopcrypto-test.sh checks that in the disassembly. */
    unsigned long mask = 0UL - (unsigned long)flag;

    h->v[0] ^= mask & (h->v[0] ^ g->v[0]);
    h->v[1] ^= mask & (h->v[1] ^ g->v[1]);
    h->v[2] ^= mask & (h->v[2] ^ g->v[2]);
    h->v[3] ^= mask & (h->v[3] ^ g->v[3]);
    h->v[4] ^= mask & (h->v[4] ^ g->v[4]);
}

int fe25519_is_zero(const fe25519 *f)
{
    unsigned char s[32];
    unsigned char bits = 0;
    int i;

    fe25519_to_bytes(s, f);
    for (i = 0; i < 32; i++)
        bits |= s[i];
    return bits == 0;
}

int fe25519_is_odd(const fe25519 *f)
{
    unsigned char s[32];

    fe25519_to_bytes(s, f);
    return s[0] & 1;
}

int fe25519_equal(const fe25519 *f, const fe25519 *g)
{
    fe25519 difference;

    fe25519_sub(&difference, f, g);
    return fe25519_is_zero(&difference);
}
