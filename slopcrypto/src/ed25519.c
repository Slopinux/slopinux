/*
 * Ed25519 (RFC 8032 §5.1), written from the RFC text (D-061).
 *
 * Field elements mod p = 2^255 - 19 use five 51-bit limbs; products use GCC's
 * unsigned __int128, which compiles to the x86_64 `mul` instruction (no libgcc
 * helper: only multiplication, addition, subtraction and shifts are used on it).
 * Points use extended homogeneous coordinates (X:Y:Z:T) with x = X/Z, y = Y/Z and
 * xy = T/Z and the addition and doubling formulas of RFC 8032 §5.1.4.
 *
 * The curve constants d, sqrt(-1) and the base point are not tables: they are derived
 * from their definitions (d = -121665/121666, sqrt(-1) = 2^((p-1)/4), B has y = 4/5
 * and even x) at the start of each call, which costs a few field inversions.
 *
 * Constant time: field arithmetic has no data-dependent branches or table lookups;
 * signing and key derivation use a double-and-add-always ladder with conditional
 * moves and a masked reduction mod L. Verification works on public data only and
 * may branch on it.
 */

#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"

typedef unsigned long u64;
__extension__ typedef unsigned __int128 u128;

_Static_assert(sizeof(u64) == 8, "Ed25519 needs a 64-bit unsigned long");

#define MASK51 ((1UL << 51) - 1UL)

typedef struct {
    u64 v[5];
} fe;

typedef struct {
    fe X, Y, Z, T;
} ge;

typedef struct {
    fe d;      /* -121665/121666 */
    fe d2;     /* 2d */
    fe sqrtm1; /* a square root of -1 */
    ge base;   /* B */
} curve;

/* Exponents as little-endian 256-bit numbers. */
static const unsigned char EXP_P_MINUS_2[32] = {
    0xeb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x7f
};
/* (p - 5) / 8 = 2^252 - 3 */
static const unsigned char EXP_P_MINUS_5_DIV_8[32] = {
    0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x0f
};
/* (p - 1) / 4 = 2^253 - 5 */
static const unsigned char EXP_P_MINUS_1_DIV_4[32] = {
    0xfb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0x1f
};

/* L = 2^252 + 27742317777372353535851937790883648493, as 64-bit limbs. */
static const u64 GROUP_ORDER[4] = {
    0x5812631a5cf5d3edUL, 0x14def9dea2f79cd6UL, 0x0000000000000000UL,
    0x1000000000000000UL
};

/* ---- field arithmetic --------------------------------------------------- */

static u64 load_le64(const unsigned char *p)
{
    u64 value = 0;
    unsigned int k;

    for (k = 0; k < 8; k++)
        value |= (u64)p[k] << (8U * k);
    return value;
}

static void store_le64(unsigned char *p, u64 value)
{
    unsigned int k;

    for (k = 0; k < 8; k++)
        p[k] = (unsigned char)(value >> (8U * k));
}

static void fe_small(fe *h, u64 n)
{
    h->v[0] = n;
    h->v[1] = h->v[2] = h->v[3] = h->v[4] = 0;
}

/* Propagate carries. Input limbs < 2^62; output limbs < 2^51 except v[0] < 2^52. */
static void fe_carry(fe *h)
{
    u64 c;

    c = h->v[0] >> 51;
    h->v[0] &= MASK51;
    h->v[1] += c;
    c = h->v[1] >> 51;
    h->v[1] &= MASK51;
    h->v[2] += c;
    c = h->v[2] >> 51;
    h->v[2] &= MASK51;
    h->v[3] += c;
    c = h->v[3] >> 51;
    h->v[3] &= MASK51;
    h->v[4] += c;
    c = h->v[4] >> 51;
    h->v[4] &= MASK51;
    h->v[0] += 19U * c;
}

static void fe_add(fe *h, const fe *f, const fe *g)
{
    unsigned int i;

    for (i = 0; i < 5; i++)
        h->v[i] = f->v[i] + g->v[i];
    fe_carry(h);
}

/* h = f - g, computed as f + 4p - g so no limb goes negative (inputs < 2^52). */
static void fe_sub(fe *h, const fe *f, const fe *g)
{
    h->v[0] = (f->v[0] + 0x1fffffffffffb4UL) - g->v[0];
    h->v[1] = (f->v[1] + 0x1ffffffffffffcUL) - g->v[1];
    h->v[2] = (f->v[2] + 0x1ffffffffffffcUL) - g->v[2];
    h->v[3] = (f->v[3] + 0x1ffffffffffffcUL) - g->v[3];
    h->v[4] = (f->v[4] + 0x1ffffffffffffcUL) - g->v[4];
    fe_carry(h);
}

static void fe_neg(fe *h, const fe *f)
{
    fe zero;

    fe_small(&zero, 0);
    fe_sub(h, &zero, f);
}

/*
 * h = f * g. Inputs have limbs < 2^52, so every partial product is < 2^109 even after
 * the factor 19 (2^255 = 19 mod p folds the high half back), and each column sum of
 * five is < 2^112.
 */
static void fe_mul(fe *h, const fe *f, const fe *g)
{
    u64 f0 = f->v[0], f1 = f->v[1], f2 = f->v[2], f3 = f->v[3], f4 = f->v[4];
    u64 g0 = g->v[0], g1 = g->v[1], g2 = g->v[2], g3 = g->v[3], g4 = g->v[4];
    u64 g1x = 19U * g1, g2x = 19U * g2, g3x = 19U * g3, g4x = 19U * g4;
    u128 r0, r1, r2, r3, r4, t;
    u64 c;

    r0 = (u128)f0 * g0 + (u128)f1 * g4x + (u128)f2 * g3x + (u128)f3 * g2x +
         (u128)f4 * g1x;
    r1 = (u128)f0 * g1 + (u128)f1 * g0 + (u128)f2 * g4x + (u128)f3 * g3x +
         (u128)f4 * g2x;
    r2 = (u128)f0 * g2 + (u128)f1 * g1 + (u128)f2 * g0 + (u128)f3 * g4x +
         (u128)f4 * g3x;
    r3 = (u128)f0 * g3 + (u128)f1 * g2 + (u128)f2 * g1 + (u128)f3 * g0 +
         (u128)f4 * g4x;
    r4 = (u128)f0 * g4 + (u128)f1 * g3 + (u128)f2 * g2 + (u128)f3 * g1 +
         (u128)f4 * g0;

    r1 += (u64)(r0 >> 51);
    r2 += (u64)(r1 >> 51);
    r3 += (u64)(r2 >> 51);
    r4 += (u64)(r3 >> 51);
    c = (u64)(r4 >> 51); /* < 2^62 */
    t = (u128)((u64)r0 & MASK51) + (u128)c * 19U;
    h->v[0] = (u64)t & MASK51;
    h->v[1] = ((u64)r1 & MASK51) + (u64)(t >> 51);
    h->v[2] = (u64)r2 & MASK51;
    h->v[3] = (u64)r3 & MASK51;
    h->v[4] = (u64)r4 & MASK51;
}

static void fe_sq(fe *h, const fe *f)
{
    fe_mul(h, f, f);
}

/* h = f^e for a public 255-bit exponent e (little-endian bytes). */
static void fe_pow(fe *h, const fe *f, const unsigned char e[32])
{
    fe r;
    fe base = *f;
    int bit;

    fe_small(&r, 1);
    for (bit = 254; bit >= 0; bit--) {
        fe_sq(&r, &r);
        if ((e[bit >> 3] >> (bit & 7)) & 1U)
            fe_mul(&r, &r, &base);
    }
    *h = r;
}

static void fe_invert(fe *h, const fe *f)
{
    fe_pow(h, f, EXP_P_MINUS_2);
}

/* Canonical little-endian encoding of f mod p (the top bit is 0). */
static void fe_tobytes(unsigned char out[32], const fe *f)
{
    fe t = *f;
    u64 q, c;

    fe_carry(&t);
    fe_carry(&t);
    /* Now t < 2^255 + 19 < 2p. q = 1 exactly when t >= p, i.e. t + 19 >= 2^255. */
    q = (t.v[0] + 19U) >> 51;
    q = (t.v[1] + q) >> 51;
    q = (t.v[2] + q) >> 51;
    q = (t.v[3] + q) >> 51;
    q = (t.v[4] + q) >> 51;
    t.v[0] += 19U * q;
    c = t.v[0] >> 51;
    t.v[0] &= MASK51;
    t.v[1] += c;
    c = t.v[1] >> 51;
    t.v[1] &= MASK51;
    t.v[2] += c;
    c = t.v[2] >> 51;
    t.v[2] &= MASK51;
    t.v[3] += c;
    c = t.v[3] >> 51;
    t.v[3] &= MASK51;
    t.v[4] += c;
    t.v[4] &= MASK51; /* drops the 2^255 that the +19q pushed out: t - q*p */

    store_le64(out, t.v[0] | (t.v[1] << 51));
    store_le64(out + 8, (t.v[1] >> 13) | (t.v[2] << 38));
    store_le64(out + 16, (t.v[2] >> 26) | (t.v[3] << 25));
    store_le64(out + 24, (t.v[3] >> 39) | (t.v[4] << 12));
}

/* Load 255 bits (bit 255 is ignored). The value may be >= p; ge_decode checks that. */
static void fe_frombytes(fe *h, const unsigned char s[32])
{
    u64 w0 = load_le64(s), w1 = load_le64(s + 8);
    u64 w2 = load_le64(s + 16), w3 = load_le64(s + 24);

    h->v[0] = w0 & MASK51;
    h->v[1] = ((w0 >> 51) | (w1 << 13)) & MASK51;
    h->v[2] = ((w1 >> 38) | (w2 << 26)) & MASK51;
    h->v[3] = ((w2 >> 25) | (w3 << 39)) & MASK51;
    h->v[4] = (w3 >> 12) & MASK51;
}

static int fe_isnegative(const fe *f)
{
    unsigned char s[32];

    fe_tobytes(s, f);
    return s[0] & 1;
}

static int fe_equal(const fe *f, const fe *g)
{
    unsigned char a[32], b[32];

    fe_tobytes(a, f);
    fe_tobytes(b, g);
    return memcmp(a, b, 32) == 0;
}

static int fe_iszero(const fe *f)
{
    fe zero;

    fe_small(&zero, 0);
    return fe_equal(f, &zero);
}

/* f = g if b == 1, unchanged if b == 0, without a branch on b. */
static void fe_cmov(fe *f, const fe *g, u64 b)
{
    u64 mask = (u64)0 - b;
    unsigned int i;

    for (i = 0; i < 5; i++)
        f->v[i] ^= mask & (f->v[i] ^ g->v[i]);
}

/* ---- group arithmetic --------------------------------------------------- */

static void ge_identity(ge *p)
{
    fe_small(&p->X, 0);
    fe_small(&p->Y, 1);
    fe_small(&p->Z, 1);
    fe_small(&p->T, 0);
}

/* RFC 8032 §5.1.4 addition (complete for a = -1). */
static void ge_add(ge *r, const ge *p, const ge *q, const curve *c)
{
    fe a, b, cc, d, e, f, g, h, t1, t2;

    fe_sub(&t1, &p->Y, &p->X);
    fe_sub(&t2, &q->Y, &q->X);
    fe_mul(&a, &t1, &t2);
    fe_add(&t1, &p->Y, &p->X);
    fe_add(&t2, &q->Y, &q->X);
    fe_mul(&b, &t1, &t2);
    fe_mul(&t1, &p->T, &q->T);
    fe_mul(&cc, &t1, &c->d2);
    fe_mul(&t1, &p->Z, &q->Z);
    fe_add(&d, &t1, &t1);
    fe_sub(&e, &b, &a);
    fe_sub(&f, &d, &cc);
    fe_add(&g, &d, &cc);
    fe_add(&h, &b, &a);
    fe_mul(&r->X, &e, &f);
    fe_mul(&r->Y, &g, &h);
    fe_mul(&r->T, &e, &h);
    fe_mul(&r->Z, &f, &g);
}

/* RFC 8032 §5.1.4 doubling. */
static void ge_double(ge *r, const ge *p)
{
    fe a, b, cc, e, f, g, h, t;

    fe_sq(&a, &p->X);
    fe_sq(&b, &p->Y);
    fe_sq(&t, &p->Z);
    fe_add(&cc, &t, &t);
    fe_add(&h, &a, &b);
    fe_add(&t, &p->X, &p->Y);
    fe_sq(&t, &t);
    fe_sub(&e, &h, &t);
    fe_sub(&g, &a, &b);
    fe_add(&f, &cc, &g);
    fe_mul(&r->X, &e, &f);
    fe_mul(&r->Y, &g, &h);
    fe_mul(&r->T, &e, &h);
    fe_mul(&r->Z, &f, &g);
}

static void ge_cmov(ge *p, const ge *q, u64 b)
{
    fe_cmov(&p->X, &q->X, b);
    fe_cmov(&p->Y, &q->Y, b);
    fe_cmov(&p->Z, &q->Z, b);
    fe_cmov(&p->T, &q->T, b);
}

static void ge_encode(unsigned char out[32], const ge *p)
{
    fe zinv, x, y;

    fe_invert(&zinv, &p->Z);
    fe_mul(&x, &p->X, &zinv);
    fe_mul(&y, &p->Y, &zinv);
    fe_tobytes(out, &y);
    out[31] |= (unsigned char)(fe_isnegative(&x) << 7);
}

/*
 * RFC 8032 §5.1.3 decoding. Returns 0, or -1 when y is not canonical (y >= p), x^2
 * has no square root, or x = 0 with the sign bit set.
 */
static int ge_decode(ge *p, const unsigned char s[32], const curve *c)
{
    unsigned char ybytes[32], check[32];
    unsigned int sign = s[31] >> 7;
    fe y, y2, u, v, v3, v7, x, t, vx2, one;

    memcpy(ybytes, s, 32);
    ybytes[31] &= 0x7f;
    fe_frombytes(&y, ybytes);
    fe_tobytes(check, &y);
    if (memcmp(check, ybytes, 32) != 0)
        return -1;

    fe_small(&one, 1);
    fe_sq(&y2, &y);
    fe_sub(&u, &y2, &one);
    fe_mul(&v, &c->d, &y2);
    fe_add(&v, &v, &one);

    fe_sq(&v3, &v);
    fe_mul(&v3, &v3, &v);       /* v^3 */
    fe_sq(&v7, &v3);
    fe_mul(&v7, &v7, &v);       /* v^7 */
    fe_mul(&t, &u, &v7);
    fe_pow(&t, &t, EXP_P_MINUS_5_DIV_8);
    fe_mul(&x, &u, &v3);
    fe_mul(&x, &x, &t);         /* candidate x = u v^3 (u v^7)^((p-5)/8) */

    fe_sq(&vx2, &x);
    fe_mul(&vx2, &vx2, &v);
    if (!fe_equal(&vx2, &u)) {
        fe_neg(&t, &u);
        if (!fe_equal(&vx2, &t))
            return -1;
        fe_mul(&x, &x, &c->sqrtm1);
    }
    if (fe_iszero(&x) && sign == 1U)
        return -1;
    if ((unsigned int)fe_isnegative(&x) != sign)
        fe_neg(&x, &x);

    p->X = x;
    p->Y = y;
    fe_small(&p->Z, 1);
    fe_mul(&p->T, &x, &y);
    return 0;
}

static void curve_init(curve *c)
{
    fe num, den, four, five, y;
    unsigned char enc[32];

    fe_small(&num, 121665);
    fe_neg(&num, &num);
    fe_small(&den, 121666);
    fe_invert(&den, &den);
    fe_mul(&c->d, &num, &den);
    fe_add(&c->d2, &c->d, &c->d);

    fe_small(&num, 2);
    fe_pow(&c->sqrtm1, &num, EXP_P_MINUS_1_DIV_4);

    fe_small(&four, 4);
    fe_small(&five, 5);
    fe_invert(&five, &five);
    fe_mul(&y, &four, &five);
    fe_tobytes(enc, &y); /* sign bit 0: B has an even x */
    /* B is on the curve by definition, so this cannot fail. */
    (void)ge_decode(&c->base, enc, c);
}

/* r = [scalar] p, constant time in the scalar (256 bits, little-endian). */
static void ge_scalarmult_ct(ge *r, const ge *p, const unsigned char scalar[32],
                             const curve *c)
{
    ge acc, sum;
    int bit;

    ge_identity(&acc);
    for (bit = 255; bit >= 0; bit--) {
        u64 b = (u64)((scalar[bit >> 3] >> (bit & 7)) & 1U);

        ge_double(&acc, &acc);
        ge_add(&sum, &acc, p, c);
        ge_cmov(&acc, &sum, b);
    }
    *r = acc;
    slop_wipe(&sum, sizeof sum);
    slop_wipe(&acc, sizeof acc);
}

/* r = [scalar] p for public scalars. */
static void ge_scalarmult_vartime(ge *r, const ge *p, const unsigned char scalar[32],
                                  const curve *c)
{
    ge acc;
    int bit;

    ge_identity(&acc);
    for (bit = 255; bit >= 0; bit--) {
        ge_double(&acc, &acc);
        if ((scalar[bit >> 3] >> (bit & 7)) & 1U)
            ge_add(&acc, &acc, p, c);
    }
    *r = acc;
}

/* ---- scalars mod L -------------------------------------------------------- */

static void load_le64s(u64 *out, const unsigned char *in, unsigned int words)
{
    unsigned int i;

    for (i = 0; i < words; i++)
        out[i] = load_le64(in + 8U * i);
}

static void store_le64s(unsigned char *out, const u64 *in, unsigned int words)
{
    unsigned int i;

    for (i = 0; i < words; i++)
        store_le64(out + 8U * i, in[i]);
}

/*
 * out = in mod L for a 512-bit little-endian input, by shifting the input in one
 * bit at a time and subtracting L whenever the remainder reaches it. The remainder
 * stays below L < 2^253, so after a shift it is below 2L and one masked subtraction
 * suffices. No branch depends on the data.
 */
static void sc_reduce(unsigned char out[32], const unsigned char in[64])
{
    u64 acc[4] = {0, 0, 0, 0};
    int bit;

    for (bit = 511; bit >= 0; bit--) {
        u64 inbit = (u64)((in[bit >> 3] >> (bit & 7)) & 1U);
        u64 diff[4];
        u64 borrow = 0, keep;
        unsigned int i;

        acc[3] = (acc[3] << 1) | (acc[2] >> 63);
        acc[2] = (acc[2] << 1) | (acc[1] >> 63);
        acc[1] = (acc[1] << 1) | (acc[0] >> 63);
        acc[0] = (acc[0] << 1) | inbit;
        for (i = 0; i < 4; i++) {
            u128 d = (u128)acc[i] - GROUP_ORDER[i] - borrow;

            diff[i] = (u64)d;
            borrow = (u64)(d >> 64) & 1U;
        }
        keep = borrow - 1U; /* all ones when acc >= L */
        for (i = 0; i < 4; i++)
            acc[i] = (acc[i] & ~keep) | (diff[i] & keep);
    }
    store_le64s(out, acc, 4);
    slop_wipe(acc, sizeof acc);
}

/* out = (a * b + c) mod L; a, b, c are 256-bit little-endian numbers. */
static void sc_muladd(unsigned char out[32], const unsigned char a[32],
                      const unsigned char b[32], const unsigned char c[32])
{
    u64 x[4], y[4], z[4], prod[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char wide[64];
    u64 carry;
    unsigned int i, j;

    load_le64s(x, a, 4);
    load_le64s(y, b, 4);
    load_le64s(z, c, 4);
    for (i = 0; i < 4; i++) {
        carry = 0;
        for (j = 0; j < 4; j++) {
            u128 t = (u128)x[i] * y[j] + prod[i + j] + carry;

            prod[i + j] = (u64)t;
            carry = (u64)(t >> 64);
        }
        prod[i + 4] = carry;
    }
    carry = 0;
    for (i = 0; i < 8; i++) {
        u128 t = (u128)prod[i] + (i < 4 ? z[i] : 0U) + carry;

        prod[i] = (u64)t;
        carry = (u64)(t >> 64);
    }
    /* Callers pass a < L, b < 2^255 and c < L, so the sum is below 2^509. */
    store_le64s(wide, prod, 8);
    sc_reduce(out, wide);
    slop_wipe(x, sizeof x);
    slop_wipe(prod, sizeof prod);
    slop_wipe(wide, sizeof wide);
}

/* 1 if the 256-bit little-endian s is < L. Public data only. */
static int sc_is_canonical(const unsigned char s[32])
{
    u64 v[4];
    int i;

    load_le64s(v, s, 4);
    for (i = 3; i >= 0; i--) {
        if (v[i] < GROUP_ORDER[i])
            return 1;
        if (v[i] > GROUP_ORDER[i])
            return 0;
    }
    return 0; /* equal to L */
}

/* ---- Ed25519 ---------------------------------------------------------------- */

/* RFC 8032 §5.1.5: h = SHA-512(seed); s = clamp(h[0..31]); A = [s]B. */
static void expand_seed(const unsigned char seed[32], unsigned char h[64],
                        unsigned char public_key[32], const curve *c)
{
    ge a;

    slop_sha512(seed, 32, h);
    h[0] &= 248;
    h[31] &= 127;
    h[31] |= 64;
    ge_scalarmult_ct(&a, &c->base, h, c);
    ge_encode(public_key, &a);
    slop_wipe(&a, sizeof a);
}

void slop_ed25519_public_key(const unsigned char seed[32], unsigned char public_key[32])
{
    curve c;
    unsigned char h[64];

    curve_init(&c);
    expand_seed(seed, h, public_key, &c);
    slop_wipe(h, sizeof h);
}

void slop_ed25519_sign(const unsigned char seed[32], const void *message, size_t length,
                       unsigned char signature[64])
{
    curve c;
    unsigned char h[64], public_key[32], digest[64], r[32], k[32];
    slop_sha512_ctx ctx;
    ge rpoint;

    curve_init(&c);
    expand_seed(seed, h, public_key, &c);

    /* r = SHA-512(prefix || M) mod L, R = [r]B. */
    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, h + 32, 32);
    slop_sha512_update(&ctx, message, length);
    slop_sha512_final(&ctx, digest);
    sc_reduce(r, digest);
    ge_scalarmult_ct(&rpoint, &c.base, r, &c);
    ge_encode(signature, &rpoint);

    /* k = SHA-512(R || A || M) mod L, S = (r + k s) mod L. */
    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, signature, 32);
    slop_sha512_update(&ctx, public_key, 32);
    slop_sha512_update(&ctx, message, length);
    slop_sha512_final(&ctx, digest);
    sc_reduce(k, digest);
    sc_muladd(signature + 32, k, h, r);

    slop_wipe(h, sizeof h);
    slop_wipe(digest, sizeof digest);
    slop_wipe(r, sizeof r);
    slop_wipe(&rpoint, sizeof rpoint);
}

int slop_ed25519_verify(const unsigned char public_key[32], const void *message,
                        size_t length, const unsigned char signature[64])
{
    curve c;
    ge a, r, sb, ka;
    unsigned char digest[64], k[32], check[32];
    slop_sha512_ctx ctx;

    if (!sc_is_canonical(signature + 32))
        return 0;
    curve_init(&c);
    if (ge_decode(&a, public_key, &c) != 0 || ge_decode(&r, signature, &c) != 0)
        return 0;

    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, signature, 32);
    slop_sha512_update(&ctx, public_key, 32);
    slop_sha512_update(&ctx, message, length);
    slop_sha512_final(&ctx, digest);
    sc_reduce(k, digest);

    /* [S]B - [k]A must encode to exactly the R bytes. */
    fe_neg(&a.X, &a.X);
    fe_neg(&a.T, &a.T);
    ge_scalarmult_vartime(&sb, &c.base, signature + 32, &c);
    ge_scalarmult_vartime(&ka, &a, k, &c);
    ge_add(&sb, &sb, &ka, &c);
    ge_encode(check, &sb);
    return memcmp(check, signature, 32) == 0;
}
