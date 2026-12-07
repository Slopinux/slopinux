#ifndef SLOPCRYPTO_BIGNUM_H
#define SLOPCRYPTO_BIGNUM_H

#include <stddef.h>

/*
 * Bounded multi-precision integers for P-256/P-384 and RSA verification (Stage 8 #13
 * part 2, D-110), internal to slopcrypto. A number is an array of 64-bit limbs, least
 * significant first, of a length `n` given with every call (1 to BN_MAX_LIMBS).
 *
 * Timing: the loops depend only on `n` (and byte lengths), which are public (the size
 * of a curve or an RSA key); conditional results are chosen with masks. What does
 * depend on values, and is therefore used only on public values:
 * - bn_bit_length loops over the value (and bn_mont_init uses it on the modulus);
 * - bn_mont_pow_public branches on every bit of its exponent (callers pass public
 *   exponents: RSA's e and the p - 2 or n - 2 of bn_mont_invert_prime);
 * - bn_mont_init checks the modulus with branches.
 * The result of bn_from_bytes (fits or not) depends on the value, but it is computed
 * without a branch on a byte and only returned; callers decide what to do with it.
 *
 * Masks are 0 or all ones (~0UL).
 */

#define BN_MAX_LIMBS 64 /* 4096 bits */

/* The modulus of a Montgomery domain: m odd, m > 1, R = 2^(64 n).
 * m0inv = -m^-1 mod 2^64, rr = R^2 mod m, one = R mod m (1 in Montgomery form). */
struct bn_mont {
    size_t n;
    unsigned long m[BN_MAX_LIMBS];
    unsigned long m0inv;
    unsigned long rr[BN_MAX_LIMBS];
    unsigned long one[BN_MAX_LIMBS];
};

/* Big-endian bytes to limbs. 0 on success, -1 if the value does not fit in n limbs
 * (the length is public; the check looks only at which bytes are nonzero). */
int bn_from_bytes(unsigned long *r, size_t n, const unsigned char *bytes, size_t length);
/* Limbs to exactly `length` big-endian bytes; the caller makes sure the value fits
 * (higher bits are dropped). */
void bn_to_bytes(unsigned char *bytes, size_t length, const unsigned long *a, size_t n);

/* ~0 if a < b, else 0. */
unsigned long bn_less_than(const unsigned long *a, const unsigned long *b, size_t n);
/* ~0 if a == 0, else 0. */
unsigned long bn_is_zero(const unsigned long *a, size_t n);
/* ~0 if a == b, else 0. */
unsigned long bn_equal(const unsigned long *a, const unsigned long *b, size_t n);
/* r = mask ? a : b. r may be a or b. */
void bn_select(unsigned long *r, const unsigned long *a, const unsigned long *b,
               unsigned long mask, size_t n);
/* r = a + b mod 2^(64 n); returns the carry (0 or 1). */
unsigned long bn_add(unsigned long *r, const unsigned long *a, const unsigned long *b,
                     size_t n);
/* r = a - b mod 2^(64 n); returns the borrow (0 or 1). */
unsigned long bn_sub(unsigned long *r, const unsigned long *a, const unsigned long *b,
                     size_t n);
/* The number of significant bits of a (0 for zero). Variable time: public values only. */
size_t bn_bit_length(const unsigned long *a, size_t n);

/* Set up `mont` for an odd modulus m of n limbs (1 <= n <= BN_MAX_LIMBS, m > 1).
 * Returns -1 for an even modulus, a zero top limb or a bad n. */
int bn_mont_init(struct bn_mont *mont, const unsigned long *m, size_t n);

/* Modular operations in the domain of `mont`. Inputs must be below m; outputs are
 * below m. r may be the same array as any input. */
void bn_mod_add(unsigned long *r, const unsigned long *a, const unsigned long *b,
                const struct bn_mont *mont);
void bn_mod_sub(unsigned long *r, const unsigned long *a, const unsigned long *b,
                const struct bn_mont *mont);
/* r = a b R^-1 mod m (Montgomery multiplication). */
void bn_mont_mul(unsigned long *r, const unsigned long *a, const unsigned long *b,
                 const struct bn_mont *mont);
/* r = a R mod m (into Montgomery form) and r = a R^-1 mod m (out of it). */
void bn_mont_to(unsigned long *r, const unsigned long *a, const struct bn_mont *mont);
void bn_mont_from(unsigned long *r, const unsigned long *a, const struct bn_mont *mont);
/* r = a^e in Montgomery form (a in Montgomery form), e given as big-endian bytes.
 * Square-and-multiply, branching on the bits of e: e must be public. */
void bn_mont_pow_public(unsigned long *r, const unsigned long *a,
                        const unsigned char *e, size_t e_length,
                        const struct bn_mont *mont);
/* r = a^-1 mod m for a prime m, as a^(m-2) (Fermat); a and r in Montgomery form.
 * Constant time in a; 0 maps to 0. */
void bn_mont_invert_prime(unsigned long *r, const unsigned long *a,
                          const struct bn_mont *mont);

#endif
