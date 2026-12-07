#ifndef SLOPCRYPTO_ED25519_INTERNAL_H
#define SLOPCRYPTO_ED25519_INTERNAL_H

/*
 * Ed25519 internals (RFC 8032 section 5.1, Stage 8 #2, D-066): arithmetic in the
 * field GF(p), p = 2^255 - 19 (fe25519.c), on the twisted Edwards curve
 * -x^2 + y^2 = 1 + d x^2 y^2 (ge25519.c) and modulo the group order L (sc25519.c).
 *
 * Every function that can see secret data runs in time independent of it: no branch
 * and no memory index depends on a secret. Decoding, encoding comparisons and the
 * checks on public input may branch.
 *
 * Secret: the private key (seed), its SHA-512 expansion, the clamped scalar, the nonce
 * prefix and nonce, and every intermediate point of a scalar multiplication by them.
 * They are wiped after use. Public: the public key, R, S, the challenge k, messages
 * and the results of verification; they need not be wiped (slop_ed25519_sign still
 * wipes its local copy of R and S, which is cheap and leaves no copy of the signature).
 */

/* A field element: five limbs of 51 bits, value = sum v[i] * 2^(51 i). Every function
 * below returns limbs below 2^52, and accepts any element another one returned. */
typedef struct {
    unsigned long v[5];
} fe25519;

void fe25519_from_int(fe25519 *h, unsigned long value);
/* Bits 0..254 of s, little-endian; bit 255 is ignored. Any value below 2^255. */
void fe25519_from_bytes(fe25519 *h, const unsigned char s[32]);
/* The unique representative in [0, p), little-endian. */
void fe25519_to_bytes(unsigned char s[32], const fe25519 *f);
void fe25519_add(fe25519 *h, const fe25519 *f, const fe25519 *g);
void fe25519_sub(fe25519 *h, const fe25519 *f, const fe25519 *g);
void fe25519_neg(fe25519 *h, const fe25519 *f);
void fe25519_mul(fe25519 *h, const fe25519 *f, const fe25519 *g);
void fe25519_square(fe25519 *h, const fe25519 *f);
/* f^(p-2) = 1/f (0 for f = 0). */
void fe25519_invert(fe25519 *h, const fe25519 *f);
/* f^((p-5)/8), the exponent of the square root in RFC 8032 section 5.1.3. */
void fe25519_pow_p58(fe25519 *h, const fe25519 *f);
/* 2^((p-1)/4), a square root of -1, computed (slow; for tests), and as a constant. */
void fe25519_sqrt_m1(fe25519 *h);
extern const fe25519 fe25519_sqrt_m1_value;
/* h = g if flag is 1, unchanged if flag is 0; flag must be 0 or 1. */
void fe25519_cmov(fe25519 *h, const fe25519 *g, unsigned int flag);
int fe25519_is_zero(const fe25519 *f);
/* 1 if the canonical value is odd ("negative" in RFC 8032), 0 otherwise. */
int fe25519_is_odd(const fe25519 *f);
int fe25519_equal(const fe25519 *f, const fe25519 *g);

/* A point in extended coordinates: x = X/Z, y = Y/Z, x*y = T/Z (RFC 8032 5.1.4). */
typedef struct {
    fe25519 X, Y, Z, T;
} ge25519;

/* d, 2d and the base point B as constants (ge25519.c). */
extern const fe25519 ge25519_d;
extern const fe25519 ge25519_d2;
extern const ge25519 ge25519_base_point;

void ge25519_identity(ge25519 *r);
/* The base point B. */
void ge25519_base(ge25519 *r);
void ge25519_add(ge25519 *r, const ge25519 *p, const ge25519 *q);
void ge25519_double(ge25519 *r, const ge25519 *p);
void ge25519_neg(ge25519 *r, const ge25519 *p);
/* r = [scalar] p for a 256-bit little-endian scalar, in constant time. */
void ge25519_scalarmult(ge25519 *r, const ge25519 *p, const unsigned char scalar[32]);
/* RFC 8032 5.1.2. */
void ge25519_to_bytes(unsigned char s[32], const ge25519 *p);
/* RFC 8032 5.1.3, rejecting a y coordinate of p or more. Returns 0, or -1 for an
 * encoding that is not a canonical point of the curve. */
int ge25519_from_bytes(ge25519 *r, const unsigned char s[32]);
/* 1 if [8] p is the identity (p has order 1, 2, 4 or 8), 0 otherwise. */
int ge25519_is_small_order(const ge25519 *p);

/* The Montgomery ladder of X25519 (RFC 7748 section 5) for the decoded scalar k and
 * u-coordinate u, in projective form: the result is x_out / z_out. Constant time
 * (x25519.c, Stage 8 #13, D-094). */
void x25519_ladder(fe25519 *x_out, fe25519 *z_out, const unsigned char k[32],
                   const fe25519 *u);

/* Scalars modulo L = 2^252 + 27742317777372353535851937790883648493, little-endian. */
/* out = in mod L for an input of at most 68 bytes, in constant time; a longer input is
 * a programming error and aborts. */
void sc25519_reduce(unsigned char out[32], const unsigned char *in, unsigned int length);
/* out = (a * b + c) mod L, in constant time. */
void sc25519_muladd(unsigned char out[32], const unsigned char a[32],
                    const unsigned char b[32], const unsigned char c[32]);
/* 1 if s < L, 0 otherwise (public input only). */
int sc25519_is_canonical(const unsigned char s[32]);

#endif
