/*
 * P-256 and P-384 point arithmetic (Stage 8 #13 part 2, D-110), written from SEC 1
 * section 2.2.1 (the group law in affine coordinates) and the curve definitions;
 * the Jacobian formulas below are derived from that group law, not copied.
 *
 * With x = X/Z^2 and y = Y/Z^3:
 * - Doubling (a = -3): lambda = (3x^2 - 3) / 2y. Put M = 3(X - Z^2)(X + Z^2)
 *   (= Z^4 (3x^2 - 3)), S = 4 X Y^2. Then X3 = M^2 - 2S, Y3 = M (S - X3) - 8 Y^4,
 *   Z3 = 2 Y Z.
 * - Addition: U1 = X1 Z2^2, U2 = X2 Z1^2, S1 = Y1 Z2^3, S2 = Y2 Z1^3, H = U2 - U1,
 *   R = S2 - S1 (H and R are the x and y differences scaled by Z1^2 Z2^2 and Z1^3 Z2^3).
 *   Then X3 = R^2 - H^3 - 2 U1 H^2, Y3 = R (U1 H^2 - X3) - S1 H^3, Z3 = Z1 Z2 H.
 *   When p = -q, H = 0 and R != 0, so Z3 = 0: the point at infinity, as it should be.
 *   When p = q, H = R = 0 and the formula fails (it gives Z3 = 0 too); and an input at
 *   infinity gives garbage. ec_point_add therefore always computes the doubling as
 *   well and picks the right one of {sum, 2p, q, p} with masks, so the instructions
 *   executed do not depend on the points.
 *
 * Constant time: the field arithmetic is bignum.c's (no branch on values); the
 * scalar multiplication always doubles and adds and keeps the sum through a mask.
 * Wiping: the scalar multiplication, the point addition and doubling and the affine
 * conversion wipe their temporaries with slop_wipe (as x25519.c's ladder does); the
 * bignum functions under them do not wipe their own limb buffers (D-110).
 * slopcrypto-test.sh checks the compiled ec_point_add and ec_point_double have no
 * conditional branch and ec_scalarmult only its loop. Inversion (to affine
 * coordinates) is Fermat's a^(p-2), whose exponent is public.
 *
 * The curve parameters are typed in from RFC 5903 sections 3.1 and 3.2 (the same
 * values as FIPS 186-4 appendix D.1.2.3/D.1.2.4 and SEC 2); slopcrypto-test checks p
 * against its defining formula, that G is on the curve and that n G is the point at
 * infinity.
 */

#include <stddef.h>

#include "../include/slopcrypto.h"
#include "ecp.h"

/* RFC 5903 section 3.1 (P-256) and section 3.2 (P-384), big-endian; converted from the
 * RFC's hex mechanically. */
static const unsigned char P256_p[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};
static const unsigned char P256_b[32] = {
    0x5a, 0xc6, 0x35, 0xd8, 0xaa, 0x3a, 0x93, 0xe7, 0xb3, 0xeb, 0xbd, 0x55,
    0x76, 0x98, 0x86, 0xbc, 0x65, 0x1d, 0x06, 0xb0, 0xcc, 0x53, 0xb0, 0xf6,
    0x3b, 0xce, 0x3c, 0x3e, 0x27, 0xd2, 0x60, 0x4b,
};
static const unsigned char P256_n[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84,
    0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51,
};
static const unsigned char P256_gx[32] = {
    0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5,
    0x63, 0xa4, 0x40, 0xf2, 0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0,
    0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96,
};
static const unsigned char P256_gy[32] = {
    0x4f, 0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f, 0x9b, 0x8e, 0xe7, 0xeb, 0x4a,
    0x7c, 0x0f, 0x9e, 0x16, 0x2b, 0xce, 0x33, 0x57, 0x6b, 0x31, 0x5e, 0xce,
    0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5,
};
static const unsigned char P384_p[48] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
};
static const unsigned char P384_b[48] = {
    0xb3, 0x31, 0x2f, 0xa7, 0xe2, 0x3e, 0xe7, 0xe4, 0x98, 0x8e, 0x05, 0x6b,
    0xe3, 0xf8, 0x2d, 0x19, 0x18, 0x1d, 0x9c, 0x6e, 0xfe, 0x81, 0x41, 0x12,
    0x03, 0x14, 0x08, 0x8f, 0x50, 0x13, 0x87, 0x5a, 0xc6, 0x56, 0x39, 0x8d,
    0x8a, 0x2e, 0xd1, 0x9d, 0x2a, 0x85, 0xc8, 0xed, 0xd3, 0xec, 0x2a, 0xef,
};
static const unsigned char P384_n[48] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xc7, 0x63, 0x4d, 0x81, 0xf4, 0x37, 0x2d, 0xdf, 0x58, 0x1a, 0x0d, 0xb2,
    0x48, 0xb0, 0xa7, 0x7a, 0xec, 0xec, 0x19, 0x6a, 0xcc, 0xc5, 0x29, 0x73,
};
static const unsigned char P384_gx[48] = {
    0xaa, 0x87, 0xca, 0x22, 0xbe, 0x8b, 0x05, 0x37, 0x8e, 0xb1, 0xc7, 0x1e,
    0xf3, 0x20, 0xad, 0x74, 0x6e, 0x1d, 0x3b, 0x62, 0x8b, 0xa7, 0x9b, 0x98,
    0x59, 0xf7, 0x41, 0xe0, 0x82, 0x54, 0x2a, 0x38, 0x55, 0x02, 0xf2, 0x5d,
    0xbf, 0x55, 0x29, 0x6c, 0x3a, 0x54, 0x5e, 0x38, 0x72, 0x76, 0x0a, 0xb7,
};
static const unsigned char P384_gy[48] = {
    0x36, 0x17, 0xde, 0x4a, 0x96, 0x26, 0x2c, 0x6f, 0x5d, 0x9e, 0x98, 0xbf,
    0x92, 0x92, 0xdc, 0x29, 0xf8, 0xf4, 0x1d, 0xbd, 0x28, 0x9a, 0x14, 0x7c,
    0xe9, 0xda, 0x31, 0x13, 0xb5, 0xf0, 0xb8, 0xc0, 0x0a, 0x60, 0xb1, 0xce,
    0x1d, 0x7e, 0x81, 0x9d, 0x7a, 0x43, 0x1d, 0x7c, 0x90, 0xea, 0x0e, 0x5f,
};

struct ec_params {
    size_t bytes;
    const unsigned char *p, *n, *b, *gx, *gy;
};

static const struct ec_params P256 = {32, P256_p, P256_n, P256_b, P256_gx, P256_gy};
static const struct ec_params P384 = {48, P384_p, P384_n, P384_b, P384_gx, P384_gy};

static void fmul(const struct ec_curve *c, unsigned long *r, const unsigned long *a,
                 const unsigned long *b)
{
    bn_mont_mul(r, a, b, &c->p);
}

static void fadd(const struct ec_curve *c, unsigned long *r, const unsigned long *a,
                 const unsigned long *b)
{
    bn_mod_add(r, a, b, &c->p);
}

static void fsub(const struct ec_curve *c, unsigned long *r, const unsigned long *a,
                 const unsigned long *b)
{
    bn_mod_sub(r, a, b, &c->p);
}

static void fcopy(const struct ec_curve *c, unsigned long *r, const unsigned long *a)
{
    size_t i;

    for (i = 0; i < c->limbs; i++)
        r[i] = a[i];
}

int ec_curve_init(struct ec_curve *curve, enum ec_curve_id id)
{
    const struct ec_params *params;
    unsigned long t[EC_MAX_LIMBS];
    size_t i;

    if (id == EC_P256)
        params = &P256;
    else if (id == EC_P384)
        params = &P384;
    else
        return -1;
    curve->bytes = params->bytes;
    curve->limbs = params->bytes / 8U;
    for (i = 0; i < EC_MAX_LIMBS; i++)
        curve->b[i] = curve->g.x[i] = curve->g.y[i] = curve->g.z[i] = 0;
    if (bn_from_bytes(t, curve->limbs, params->p, params->bytes) != 0 ||
        bn_mont_init(&curve->p, t, curve->limbs) != 0 ||
        bn_from_bytes(t, curve->limbs, params->n, params->bytes) != 0 ||
        bn_mont_init(&curve->n, t, curve->limbs) != 0)
        return -1;
    bn_from_bytes(t, curve->limbs, params->b, params->bytes);
    bn_mont_to(curve->b, t, &curve->p);
    bn_from_bytes(t, curve->limbs, params->gx, params->bytes);
    bn_mont_to(curve->g.x, t, &curve->p);
    bn_from_bytes(t, curve->limbs, params->gy, params->bytes);
    bn_mont_to(curve->g.y, t, &curve->p);
    fcopy(curve, curve->g.z, curve->p.one);
    return 0;
}

enum ec_decode_result ec_point_decode(const struct ec_curve *curve, struct ec_point *point,
                                      const unsigned char *in, size_t length)
{
    unsigned long x[EC_MAX_LIMBS], y[EC_MAX_LIMBS], lhs[EC_MAX_LIMBS],
        rhs[EC_MAX_LIMBS], t[EC_MAX_LIMBS];
    size_t bytes = curve->bytes;

    if (in == NULL || length != 1U + 2U * bytes || in[0] != 0x04)
        return EC_DECODE_FORMAT;
    bn_from_bytes(x, curve->limbs, in + 1, bytes);
    bn_from_bytes(y, curve->limbs, in + 1 + bytes, bytes);
    if (bn_less_than(x, curve->p.m, curve->limbs) == 0 ||
        bn_less_than(y, curve->p.m, curve->limbs) == 0)
        return EC_DECODE_RANGE;
    bn_mont_to(x, x, &curve->p);
    bn_mont_to(y, y, &curve->p);
    /* y^2 = x^3 - 3x + b, i.e. y^2 = (x^2 - 3) x + b. */
    fmul(curve, lhs, y, y);
    fmul(curve, rhs, x, x);
    fadd(curve, t, curve->p.one, curve->p.one);
    fadd(curve, t, t, curve->p.one);
    fsub(curve, rhs, rhs, t);
    fmul(curve, rhs, rhs, x);
    fadd(curve, rhs, rhs, curve->b);
    if (bn_equal(lhs, rhs, curve->limbs) == 0)
        return EC_DECODE_NOT_ON_CURVE;
    bn_select(point->x, x, x, ~0UL, curve->limbs);
    bn_select(point->y, y, y, ~0UL, curve->limbs);
    bn_select(point->z, curve->p.one, curve->p.one, ~0UL, curve->limbs);
    return EC_DECODE_OK;
}

unsigned long ec_point_affine(const struct ec_curve *curve, unsigned char *x,
                              unsigned char *y, const struct ec_point *point)
{
    unsigned long inverse[EC_MAX_LIMBS], inverse2[EC_MAX_LIMBS], t[EC_MAX_LIMBS];
    unsigned long infinity = ec_point_is_infinity(curve, point);

    /* The inverse of Z = 0 comes out as 0, so the point at infinity gives zero
     * coordinates without a branch. */
    bn_mont_invert_prime(inverse, point->z, &curve->p);
    fmul(curve, inverse2, inverse, inverse);
    if (x != NULL) {
        fmul(curve, t, point->x, inverse2);
        bn_mont_from(t, t, &curve->p);
        bn_to_bytes(x, curve->bytes, t, curve->limbs);
    }
    if (y != NULL) {
        fmul(curve, inverse, inverse, inverse2);
        fmul(curve, t, point->y, inverse);
        bn_mont_from(t, t, &curve->p);
        bn_to_bytes(y, curve->bytes, t, curve->limbs);
    }
    slop_wipe(inverse, sizeof inverse);
    slop_wipe(inverse2, sizeof inverse2);
    slop_wipe(t, sizeof t);
    return infinity;
}

void ec_point_infinity(const struct ec_curve *curve, struct ec_point *r)
{
    size_t i;

    fcopy(curve, r->x, curve->p.one);
    fcopy(curve, r->y, curve->p.one);
    for (i = 0; i < curve->limbs; i++)
        r->z[i] = 0;
}

unsigned long ec_point_is_infinity(const struct ec_curve *curve, const struct ec_point *p)
{
    return bn_is_zero(p->z, curve->limbs);
}

void ec_point_select(const struct ec_curve *curve, struct ec_point *r,
                     const struct ec_point *a, const struct ec_point *b,
                     unsigned long mask)
{
    bn_select(r->x, a->x, b->x, mask, curve->limbs);
    bn_select(r->y, a->y, b->y, mask, curve->limbs);
    bn_select(r->z, a->z, b->z, mask, curve->limbs);
}

void ec_point_double(const struct ec_curve *curve, struct ec_point *r,
                     const struct ec_point *p)
{
    unsigned long zz[EC_MAX_LIMBS], t[EC_MAX_LIMBS], m[EC_MAX_LIMBS], yy[EC_MAX_LIMBS],
        s[EC_MAX_LIMBS], x3[EC_MAX_LIMBS], y3[EC_MAX_LIMBS], z3[EC_MAX_LIMBS],
        y4[EC_MAX_LIMBS];

    /* M = 3 (X - Z^2)(X + Z^2) */
    fmul(curve, zz, p->z, p->z);
    fsub(curve, t, p->x, zz);
    fadd(curve, m, p->x, zz);
    fmul(curve, m, t, m);
    fadd(curve, t, m, m);
    fadd(curve, m, t, m);
    /* S = 4 X Y^2 */
    fmul(curve, yy, p->y, p->y);
    fmul(curve, s, p->x, yy);
    fadd(curve, s, s, s);
    fadd(curve, s, s, s);
    /* X3 = M^2 - 2S */
    fmul(curve, x3, m, m);
    fsub(curve, x3, x3, s);
    fsub(curve, x3, x3, s);
    /* Y3 = M (S - X3) - 8 Y^4 */
    fmul(curve, y4, yy, yy);
    fadd(curve, y4, y4, y4);
    fadd(curve, y4, y4, y4);
    fadd(curve, y4, y4, y4);
    fsub(curve, t, s, x3);
    fmul(curve, y3, m, t);
    fsub(curve, y3, y3, y4);
    /* Z3 = 2 Y Z (0 for the point at infinity, which stays at infinity) */
    fmul(curve, z3, p->y, p->z);
    fadd(curve, z3, z3, z3);

    /* Copied through bn_select (not a loop here) so that this function has no
     * conditional branch at all; slopcrypto-test.sh checks that. */
    bn_select(r->x, x3, x3, ~0UL, curve->limbs);
    bn_select(r->y, y3, y3, ~0UL, curve->limbs);
    bn_select(r->z, z3, z3, ~0UL, curve->limbs);

    /* Temporaries derived from the point (secret in ECDH), wiped as x25519.c does. */
    slop_wipe(zz, sizeof zz);
    slop_wipe(t, sizeof t);
    slop_wipe(m, sizeof m);
    slop_wipe(yy, sizeof yy);
    slop_wipe(s, sizeof s);
    slop_wipe(x3, sizeof x3);
    slop_wipe(y3, sizeof y3);
    slop_wipe(z3, sizeof z3);
    slop_wipe(y4, sizeof y4);
}

void ec_point_add(const struct ec_curve *curve, struct ec_point *r,
                  const struct ec_point *p, const struct ec_point *q)
{
    unsigned long z1z1[EC_MAX_LIMBS], z2z2[EC_MAX_LIMBS], u1[EC_MAX_LIMBS],
        u2[EC_MAX_LIMBS], s1[EC_MAX_LIMBS], s2[EC_MAX_LIMBS], h[EC_MAX_LIMBS],
        rr[EC_MAX_LIMBS], hh[EC_MAX_LIMBS], hhh[EC_MAX_LIMBS], v[EC_MAX_LIMBS],
        t[EC_MAX_LIMBS];
    struct ec_point sum, doubled;
    unsigned long same, p_infinity, q_infinity;

    fmul(curve, z1z1, p->z, p->z);
    fmul(curve, z2z2, q->z, q->z);
    fmul(curve, u1, p->x, z2z2);
    fmul(curve, u2, q->x, z1z1);
    fmul(curve, s1, p->y, q->z);
    fmul(curve, s1, s1, z2z2);
    fmul(curve, s2, q->y, p->z);
    fmul(curve, s2, s2, z1z1);
    fsub(curve, h, u2, u1);
    fsub(curve, rr, s2, s1);
    fmul(curve, hh, h, h);
    fmul(curve, hhh, hh, h);
    fmul(curve, v, u1, hh);
    /* X3 = R^2 - H^3 - 2 U1 H^2 */
    fmul(curve, sum.x, rr, rr);
    fsub(curve, sum.x, sum.x, hhh);
    fsub(curve, sum.x, sum.x, v);
    fsub(curve, sum.x, sum.x, v);
    /* Y3 = R (U1 H^2 - X3) - S1 H^3 */
    fsub(curve, t, v, sum.x);
    fmul(curve, sum.y, rr, t);
    fmul(curve, t, s1, hhh);
    fsub(curve, sum.y, sum.y, t);
    /* Z3 = Z1 Z2 H */
    fmul(curve, sum.z, p->z, q->z);
    fmul(curve, sum.z, sum.z, h);

    ec_point_double(curve, &doubled, p);
    same = bn_is_zero(h, curve->limbs) & bn_is_zero(rr, curve->limbs);
    p_infinity = ec_point_is_infinity(curve, p);
    q_infinity = ec_point_is_infinity(curve, q);
    ec_point_select(curve, &sum, &doubled, &sum, same);
    ec_point_select(curve, &sum, q, &sum, p_infinity);
    ec_point_select(curve, &sum, p, &sum, q_infinity);
    ec_point_select(curve, r, &sum, &sum, ~0UL);

    /* Temporaries derived from the points (secret in ECDH), wiped as x25519.c does. */
    slop_wipe(z1z1, sizeof z1z1);
    slop_wipe(z2z2, sizeof z2z2);
    slop_wipe(u1, sizeof u1);
    slop_wipe(u2, sizeof u2);
    slop_wipe(s1, sizeof s1);
    slop_wipe(s2, sizeof s2);
    slop_wipe(h, sizeof h);
    slop_wipe(rr, sizeof rr);
    slop_wipe(hh, sizeof hh);
    slop_wipe(hhh, sizeof hhh);
    slop_wipe(v, sizeof v);
    slop_wipe(t, sizeof t);
    slop_wipe(&sum, sizeof sum);
    slop_wipe(&doubled, sizeof doubled);
}

void ec_scalarmult(const struct ec_curve *curve, struct ec_point *r,
                   const unsigned char *k, const struct ec_point *p)
{
    struct ec_point base, acc, sum;
    size_t i;

    ec_point_select(curve, &base, p, p, ~0UL);
    ec_point_infinity(curve, &acc);
    for (i = 0; i < 8U * curve->bytes; i++) {
        unsigned long bit = (unsigned long)(k[i / 8U] >> (7U - i % 8U)) & 1UL;

        ec_point_double(curve, &acc, &acc);
        ec_point_add(curve, &sum, &acc, &base);
        ec_point_select(curve, &acc, &sum, &acc, 0UL - bit);
    }
    ec_point_select(curve, r, &acc, &acc, ~0UL);
    slop_wipe(&base, sizeof base);
    slop_wipe(&acc, sizeof acc);
    slop_wipe(&sum, sizeof sum);
}

void ec_double_scalarmult_public(const struct ec_curve *curve, struct ec_point *r,
                                 const unsigned char *a, const unsigned char *b,
                                 const struct ec_point *q)
{
    struct ec_point table[4], acc;
    size_t i;

    /* table[i] = (i & 1) G + (i >> 1) q */
    ec_point_infinity(curve, &table[0]);
    ec_point_select(curve, &table[1], &curve->g, &curve->g, ~0UL);
    ec_point_select(curve, &table[2], q, q, ~0UL);
    ec_point_add(curve, &table[3], &curve->g, q);
    ec_point_infinity(curve, &acc);
    for (i = 0; i < 8U * curve->bytes; i++) {
        unsigned int index = ((unsigned int)(a[i / 8U] >> (7U - i % 8U)) & 1U) |
                             (((unsigned int)(b[i / 8U] >> (7U - i % 8U)) & 1U) << 1);

        ec_point_double(curve, &acc, &acc);
        if (index != 0)
            ec_point_add(curve, &acc, &acc, &table[index]);
    }
    ec_point_select(curve, r, &acc, &acc, ~0UL);
}
