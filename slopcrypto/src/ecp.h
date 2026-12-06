#ifndef SLOPCRYPTO_ECP_H
#define SLOPCRYPTO_ECP_H

#include <stddef.h>

#include "bignum.h"

/*
 * The NIST prime curves P-256 and P-384 (y^2 = x^3 - 3x + b over GF(p), prime order n,
 * cofactor 1), Stage 8 #13 part 2, D-098; internal to slopcrypto, used white-box by
 * slopcrypto-test. Points are in Jacobian coordinates (x = X/Z^2, y = Y/Z^3) with each
 * coordinate in Montgomery form; Z = 0 is the point at infinity.
 */

#define EC_MAX_LIMBS 6
#define EC_MAX_BYTES 48

enum ec_curve_id { EC_P256 = 1, EC_P384 = 2 };

struct ec_point {
    unsigned long x[EC_MAX_LIMBS], y[EC_MAX_LIMBS], z[EC_MAX_LIMBS];
};

struct ec_curve {
    size_t limbs;            /* 4 or 6 */
    size_t bytes;            /* 32 or 48: the length of p, n and an encoded coordinate */
    struct bn_mont p;        /* the field */
    struct bn_mont n;        /* the group order */
    unsigned long b[EC_MAX_LIMBS]; /* b in Montgomery form */
    struct ec_point g;       /* the base point, Montgomery form, Z = 1 */
};

/* Reasons an encoded public key is refused (ec_point_decode). */
enum ec_decode_result {
    EC_DECODE_OK = 0,
    EC_DECODE_FORMAT = -1,   /* wrong length or not the uncompressed form 0x04 || X || Y */
    EC_DECODE_RANGE = -2,    /* X or Y is p or more */
    EC_DECODE_NOT_ON_CURVE = -3,
};

/* Build the curve's constants from the published parameters (RFC 5903 section 3).
 * Returns 0, or -1 for an unknown id. */
int ec_curve_init(struct ec_curve *curve, enum ec_curve_id id);

/* SEC 1 section 2.3.4 for the uncompressed form only, plus the public-key validation
 * of SEC 1 section 3.2.2.1 (coordinates below p, on the curve; with cofactor 1 that
 * also makes the order n). The point at infinity has no uncompressed encoding.
 * Variable time: public keys are public. */
enum ec_decode_result ec_point_decode(const struct ec_curve *curve, struct ec_point *point,
                                      const unsigned char *in, size_t length);
/* The affine coordinates as big-endian bytes (curve->bytes each; either may be NULL).
 * Returns ~0 if the point is the point at infinity (the outputs are then zero), else 0.
 * Constant time in the point. */
unsigned long ec_point_affine(const struct ec_curve *curve, unsigned char *x,
                              unsigned char *y, const struct ec_point *point);

void ec_point_infinity(const struct ec_curve *curve, struct ec_point *r);
/* ~0 if the point is the point at infinity, else 0. */
unsigned long ec_point_is_infinity(const struct ec_curve *curve, const struct ec_point *p);
/* r = mask ? a : b. */
void ec_point_select(const struct ec_curve *curve, struct ec_point *r,
                     const struct ec_point *a, const struct ec_point *b,
                     unsigned long mask);
/* r = 2p and r = p + q, for every input including the point at infinity, p = q and
 * p = -q, without a branch on the coordinates (the doubling case and the infinity cases
 * are computed and selected with masks). r may be an input. */
void ec_point_double(const struct ec_curve *curve, struct ec_point *r,
                     const struct ec_point *p);
void ec_point_add(const struct ec_curve *curve, struct ec_point *r,
                  const struct ec_point *p, const struct ec_point *q);

/* r = k p for a big-endian scalar k of curve->bytes bytes (any value, including 0 and
 * values of n or more). Constant time in k and p: curve->bytes * 8 steps of
 * double, add and masked select. */
void ec_scalarmult(const struct ec_curve *curve, struct ec_point *r,
                   const unsigned char *k, const struct ec_point *p);
/* r = a g + b q for public big-endian scalars of curve->bytes bytes (interleaved
 * double-and-add; branches on the scalar bits). Used by ECDSA verification only. */
void ec_double_scalarmult_public(const struct ec_curve *curve, struct ec_point *r,
                                 const unsigned char *a, const unsigned char *b,
                                 const struct ec_point *q);

/* Reasons an ECDSA verification fails (ecdsa_verify_digest). */
enum ecdsa_result {
    ECDSA_VALID = 0,
    ECDSA_BAD_KEY_FORMAT = -1,
    ECDSA_BAD_KEY_RANGE = -2,
    ECDSA_BAD_KEY_NOT_ON_CURVE = -3,
    ECDSA_BAD_RANGE = -4,     /* r or s outside [1, n - 1] */
    ECDSA_INFINITY = -5,      /* u1 G + u2 Q is the point at infinity */
    ECDSA_MISMATCH = -6,      /* x(u1 G + u2 Q) mod n != r */
};

/* ECDSA verification (FIPS 186-5 section 6.4.2, SEC 1 section 4.1.4) of a digest of any
 * length: the leftmost min(8 digest_length, bit length of n) bits are used. `signature`
 * is r || s, each curve->bytes big-endian bytes. */
enum ecdsa_result ecdsa_verify_digest(enum ec_curve_id id, const unsigned char *public_key,
                                      size_t public_key_length, const unsigned char *digest,
                                      size_t digest_length,
                                      const unsigned char *signature);

#endif
