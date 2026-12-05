/*
 * The edwards25519 group for Ed25519 (RFC 8032 section 5.1, Stage 8 #2, D-066):
 * -x^2 + y^2 = 1 + d x^2 y^2 over GF(2^255 - 19) with d = -121665/121666, in the
 * extended coordinates and with the addition and doubling formulas of RFC 8032
 * section 5.1.4; encoding and decoding as in sections 5.1.2 and 5.1.3.
 */

#include <string.h>

#include "ed25519-internal.h"
#include "../include/slopcrypto.h"

/*
 * Constants as 51-bit limbs, computed with exact integers from their definitions
 * (d = -121665/121666; B = (x, 4/5) with x even, whose x is the decimal value RFC 8032
 * section 5.1 gives). slopcrypto-test recomputes each from its definition and decodes
 * B's encoding, and fails if they differ (review of #76: no lazily computed state, and
 * no silent fallback if a constant were wrong).
 */
const fe25519 ge25519_d = {{
    0x34dca135978a3UL, 0x1a8283b156ebdUL, 0x5e7a26001c029UL, 0x739c663a03cbbUL,
    0x52036cee2b6ffUL
}};
const fe25519 ge25519_d2 = {{
    0x69b9426b2f159UL, 0x35050762add7aUL, 0x3cf44c0038052UL, 0x6738cc7407977UL,
    0x2406d9dc56dffUL
}};
const ge25519 ge25519_base_point = {
    {{0x62d608f25d51aUL, 0x412a4b4f6592aUL, 0x75b7171a4b31dUL, 0x1ff60527118feUL,
      0x216936d3cd6e5UL}},
    {{0x6666666666658UL, 0x4ccccccccccccUL, 0x1999999999999UL, 0x3333333333333UL,
      0x6666666666666UL}},
    {{1, 0, 0, 0, 0}},
    {{0x68ab3a5b7dda3UL, 0x00eea2a5eadbbUL, 0x2af8df483c27eUL, 0x332b375274732UL,
      0x67875f0fd78b7UL}},
};

void ge25519_identity(ge25519 *r)
{
    fe25519_from_int(&r->X, 0);
    fe25519_from_int(&r->Y, 1);
    fe25519_from_int(&r->Z, 1);
    fe25519_from_int(&r->T, 0);
}

void ge25519_base(ge25519 *r)
{
    *r = ge25519_base_point;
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
    fe25519_mul(&c, &p->T, &ge25519_d2);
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
     * operations and memory accesses for every scalar. The scalar may be secret; the
     * intermediate points depend on it and are wiped. The result is the caller's. */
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
    slop_wipe(&acc, sizeof acc);
    slop_wipe(&sum, sizeof sum);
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
    fe25519 y, u, v, v3, x, vx2, t, one;

    /* Step 1: y is bits 0..254 and must be below p (canonical). */
    memcpy(y_bytes, s, 32);
    y_bytes[31] &= 0x7f;
    fe25519_from_bytes(&y, y_bytes);
    fe25519_to_bytes(check, &y);
    if (memcmp(check, y_bytes, 32) != 0)
        return -1;

    /* Step 2: x^2 = (y^2 - 1) / (d y^2 + 1) = u / v; candidate x = u v^3 (u v^7)^((p-5)/8). */
    fe25519_from_int(&one, 1);
    fe25519_square(&u, &y);
    fe25519_mul(&v, &u, &ge25519_d);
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
        fe25519_mul(&x, &x, &fe25519_sqrt_m1_value);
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
