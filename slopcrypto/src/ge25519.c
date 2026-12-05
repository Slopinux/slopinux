/*
 * The edwards25519 group for Ed25519 (RFC 8032 section 5.1, Stage 8 #2, D-066):
 * -x^2 + y^2 = 1 + d x^2 y^2 over GF(2^255 - 19) with d = -121665/121666, in the
 * extended coordinates and with the addition and doubling formulas of RFC 8032
 * section 5.1.4; encoding and decoding as in sections 5.1.2 and 5.1.3.
 */

#include <string.h>

#include "ed25519-internal.h"

/* The encoding of the base point B: y = 4/5 with an even x (RFC 8032 section 5.1). */
static const unsigned char BASE_ENCODING[32] = {
    0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66
};

/* d = -121665 / 121666, computed from its definition the first time it is needed.
 * Slopinux processes are single-threaded, so the cache needs no lock. */
static void curve_d(fe25519 *d)
{
    static fe25519 cached;
    static int ready;
    fe25519 numerator;
    fe25519 denominator;

    if (!ready) {
        fe25519_from_int(&numerator, 121665);
        fe25519_neg(&numerator, &numerator);
        fe25519_from_int(&denominator, 121666);
        fe25519_invert(&denominator, &denominator);
        fe25519_mul(&cached, &numerator, &denominator);
        ready = 1;
    }
    *d = cached;
}

void ge25519_identity(ge25519 *r)
{
    fe25519_from_int(&r->X, 0);
    fe25519_from_int(&r->Y, 1);
    fe25519_from_int(&r->Z, 1);
    fe25519_from_int(&r->T, 0);
}

void ge25519_base(ge25519 *r)
{
    /* The constant decodes: the Ed25519 vectors in slopcrypto-test depend on it. */
    if (ge25519_from_bytes(r, BASE_ENCODING) != 0)
        ge25519_identity(r);
}

void ge25519_add(ge25519 *r, const ge25519 *p, const ge25519 *q)
{
    fe25519 a, b, c, d, e, f, g, h, t;

    fe25519_sub(&a, &p->Y, &p->X);
    fe25519_sub(&t, &q->Y, &q->X);
    fe25519_mul(&a, &a, &t);                /* A = (Y1-X1)*(Y2-X2) */
    fe25519_add(&b, &p->Y, &p->X);
    fe25519_add(&t, &q->Y, &q->X);
    fe25519_mul(&b, &b, &t);                /* B = (Y1+X1)*(Y2+X2) */
    curve_d(&t);
    fe25519_add(&t, &t, &t);
    fe25519_mul(&c, &p->T, &t);
    fe25519_mul(&c, &c, &q->T);             /* C = T1*2*d*T2 */
    fe25519_mul(&d, &p->Z, &q->Z);
    fe25519_add(&d, &d, &d);                /* D = Z1*2*Z2 */
    fe25519_sub(&e, &b, &a);                /* E = B-A */
    fe25519_sub(&f, &d, &c);                /* F = D-C */
    fe25519_add(&g, &d, &c);                /* G = D+C */
    fe25519_add(&h, &b, &a);                /* H = B+A */
    fe25519_mul(&r->X, &e, &f);
    fe25519_mul(&r->Y, &g, &h);
    fe25519_mul(&r->T, &e, &h);
    fe25519_mul(&r->Z, &f, &g);
}

void ge25519_double(ge25519 *r, const ge25519 *p)
{
    fe25519 a, b, c, e, f, g, h, t;

    fe25519_square(&a, &p->X);              /* A = X1^2 */
    fe25519_square(&b, &p->Y);              /* B = Y1^2 */
    fe25519_square(&c, &p->Z);
    fe25519_add(&c, &c, &c);                /* C = 2*Z1^2 */
    fe25519_add(&h, &a, &b);                /* H = A+B */
    fe25519_add(&t, &p->X, &p->Y);
    fe25519_square(&t, &t);
    fe25519_sub(&e, &h, &t);                /* E = H-(X1+Y1)^2 */
    fe25519_sub(&g, &a, &b);                /* G = A-B */
    fe25519_add(&f, &c, &g);                /* F = C+G */
    fe25519_mul(&r->X, &e, &f);
    fe25519_mul(&r->Y, &g, &h);
    fe25519_mul(&r->T, &e, &h);
    fe25519_mul(&r->Z, &f, &g);
}

void ge25519_neg(ge25519 *r, const ge25519 *p)
{
    fe25519_neg(&r->X, &p->X);
    r->Y = p->Y;
    r->Z = p->Z;
    fe25519_neg(&r->T, &p->T);
}

static void cmov(ge25519 *r, const ge25519 *p, unsigned int flag)
{
    fe25519_cmov(&r->X, &p->X, flag);
    fe25519_cmov(&r->Y, &p->Y, flag);
    fe25519_cmov(&r->Z, &p->Z, flag);
    fe25519_cmov(&r->T, &p->T, flag);
}

void ge25519_scalarmult(ge25519 *r, const ge25519 *p, const unsigned char scalar[32])
{
    /* Double and always add, keeping the sum only when the bit is set: the same
     * operations and memory accesses for every scalar. */
    ge25519 acc;
    ge25519 sum;
    int bit;

    ge25519_identity(&acc);
    for (bit = 255; bit >= 0; bit--) {
        unsigned int set = (scalar[bit >> 3] >> (bit & 7)) & 1U;

        ge25519_double(&acc, &acc);
        ge25519_add(&sum, &acc, p);
        cmov(&acc, &sum, set);
    }
    *r = acc;
    memset(&sum, 0, sizeof sum);
}

void ge25519_to_bytes(unsigned char s[32], const ge25519 *p)
{
    fe25519 z_inverse, x, y;

    fe25519_invert(&z_inverse, &p->Z);
    fe25519_mul(&x, &p->X, &z_inverse);
    fe25519_mul(&y, &p->Y, &z_inverse);
    fe25519_to_bytes(s, &y);
    s[31] |= (unsigned char)(fe25519_is_odd(&x) << 7);
}

int ge25519_from_bytes(ge25519 *r, const unsigned char s[32])
{
    unsigned char y_bytes[32];
    unsigned char check[32];
    unsigned int x_odd = (unsigned int)(s[31] >> 7);
    fe25519 y, u, v, v3, x, vx2, t, one, d;

    /* Step 1: y is bits 0..254 and must be below p (canonical). */
    memcpy(y_bytes, s, 32);
    y_bytes[31] &= 0x7f;
    fe25519_from_bytes(&y, y_bytes);
    fe25519_to_bytes(check, &y);
    if (memcmp(check, y_bytes, 32) != 0)
        return -1;

    /* Step 2: x^2 = (y^2 - 1) / (d y^2 + 1) = u / v; candidate x = u v^3 (u v^7)^((p-5)/8). */
    fe25519_from_int(&one, 1);
    curve_d(&d);
    fe25519_square(&u, &y);
    fe25519_mul(&v, &u, &d);
    fe25519_sub(&u, &u, &one);
    fe25519_add(&v, &v, &one);
    fe25519_square(&v3, &v);
    fe25519_mul(&v3, &v3, &v);              /* v^3 */
    fe25519_square(&t, &v3);
    fe25519_mul(&t, &t, &v);                /* v^7 */
    fe25519_mul(&t, &t, &u);                /* u v^7 */
    fe25519_pow_p58(&t, &t);
    fe25519_mul(&x, &u, &v3);
    fe25519_mul(&x, &x, &t);

    /* Step 3: v x^2 = u, or v x^2 = -u (multiply x by sqrt(-1)), or no square root. */
    fe25519_square(&vx2, &x);
    fe25519_mul(&vx2, &vx2, &v);
    if (!fe25519_equal(&vx2, &u)) {
        fe25519_neg(&t, &u);
        if (!fe25519_equal(&vx2, &t))
            return -1;
        fe25519_sqrt_m1(&t);
        fe25519_mul(&x, &x, &t);
    }

    /* Step 4: x = 0 has no odd form; otherwise pick the root of the encoded parity. */
    if (fe25519_is_zero(&x) && x_odd)
        return -1;
    if ((unsigned int)fe25519_is_odd(&x) != x_odd)
        fe25519_neg(&x, &x);

    r->X = x;
    r->Y = y;
    fe25519_from_int(&r->Z, 1);
    fe25519_mul(&r->T, &x, &y);
    return 0;
}

int ge25519_is_small_order(const ge25519 *p)
{
    ge25519 q;

    ge25519_double(&q, p);
    ge25519_double(&q, &q);
    ge25519_double(&q, &q);
    /* The identity is (0 : Z : Z : 0). */
    return fe25519_is_zero(&q.X) && fe25519_equal(&q.Y, &q.Z);
}
