/*
 * Bounded multi-precision arithmetic for P-256/P-384 and RSA verification
 * (Stage 8 #13 part 2, D-110). Written from the definitions: schoolbook products of
 * 64-bit limbs, and Montgomery multiplication (P. L. Montgomery, "Modular
 * multiplication without trial division", 1985) interleaved limb by limb. Products are
 * unsigned __int128, which GCC compiles to the x86_64 `mul` instruction; there is no
 * division anywhere, so no compiler helper is needed.
 *
 * Constant time: the loops run over the public limb count n (or byte length) only;
 * conditional results are chosen with masks (bn_select), never with a branch on a limb
 * value. Branches on values exist only in bn_bit_length (and bn_mont_init, which uses
 * it and checks the modulus) and bn_mont_pow_public (on the exponent bits); bignum.h
 * lists them, and they are used on public values only.
 */

#include <stddef.h>

#include "bignum.h"

typedef unsigned __int128 u128;

_Static_assert(sizeof(unsigned long) == 8, "bignum needs a 64-bit unsigned long");

int bn_from_bytes(unsigned long *r, size_t n, const unsigned char *bytes, size_t length)
{
    unsigned char overflow = 0;
    size_t i;

    for (i = 0; i < n; i++)
        r[i] = 0;
    /* i counts bytes from the least significant (last) one. */
    for (i = 0; i < length; i++) {
        unsigned char byte = bytes[length - 1U - i];

        if (i / 8U >= n)
            overflow |= byte;
        else
            r[i / 8U] |= (unsigned long)byte << (8U * (i % 8U));
    }
    return overflow == 0 ? 0 : -1;
}

void bn_to_bytes(unsigned char *bytes, size_t length, const unsigned long *a, size_t n)
{
    size_t i;

    for (i = 0; i < length; i++) {
        unsigned long limb = i / 8U < n ? a[i / 8U] : 0;

        bytes[length - 1U - i] = (unsigned char)(limb >> (8U * (i % 8U)));
    }
}

unsigned long bn_sub(unsigned long *r, const unsigned long *a, const unsigned long *b,
                     size_t n)
{
    unsigned long borrow = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        u128 t = (u128)a[i] - b[i] - borrow;

        r[i] = (unsigned long)t;
        borrow = (unsigned long)(t >> 64) & 1UL;
    }
    return borrow;
}

unsigned long bn_add(unsigned long *r, const unsigned long *a, const unsigned long *b,
                     size_t n)
{
    unsigned long carry = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        u128 t = (u128)a[i] + b[i] + carry;

        r[i] = (unsigned long)t;
        carry = (unsigned long)(t >> 64);
    }
    return carry;
}

unsigned long bn_less_than(const unsigned long *a, const unsigned long *b, size_t n)
{
    unsigned long borrow = 0;
    size_t i;

    /* The borrow out of a - b, without storing the difference. */
    for (i = 0; i < n; i++) {
        u128 t = (u128)a[i] - b[i] - borrow;

        borrow = (unsigned long)(t >> 64) & 1UL;
    }
    return 0UL - borrow;
}

unsigned long bn_is_zero(const unsigned long *a, size_t n)
{
    unsigned long bits = 0;
    size_t i;

    for (i = 0; i < n; i++)
        bits |= a[i];
    /* (bits | -bits) has its top bit set exactly when bits != 0. */
    return ((bits | (0UL - bits)) >> 63) - 1UL;
}

unsigned long bn_equal(const unsigned long *a, const unsigned long *b, size_t n)
{
    unsigned long bits = 0;
    size_t i;

    for (i = 0; i < n; i++)
        bits |= a[i] ^ b[i];
    return ((bits | (0UL - bits)) >> 63) - 1UL;
}

void bn_select(unsigned long *r, const unsigned long *a, const unsigned long *b,
               unsigned long mask, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        r[i] = (a[i] & mask) | (b[i] & ~mask);
}

size_t bn_bit_length(const unsigned long *a, size_t n)
{
    size_t i = n;

    while (i > 0 && a[i - 1U] == 0)
        i--;
    if (i == 0)
        return 0;
    {
        unsigned long top = a[i - 1U];
        size_t bits = 64U * (i - 1U);

        while (top != 0) {
            bits++;
            top >>= 1;
        }
        return bits;
    }
}

/* r = a + b - m if a + b >= m, else a + b; needs a + b < 2m. `carry` is the carry out
 * of a + b already computed into r. */
static void reduce_once(unsigned long *r, unsigned long carry, const unsigned long *m,
                        size_t n)
{
    unsigned long d[BN_MAX_LIMBS];
    unsigned long borrow = bn_sub(d, r, m, n);
    /* r + carry 2^(64n) >= m exactly when there was a carry or no borrow. */
    unsigned long keep_difference = carry | (borrow ^ 1UL);

    bn_select(r, d, r, 0UL - keep_difference, n);
}

void bn_mod_add(unsigned long *r, const unsigned long *a, const unsigned long *b,
                const struct bn_mont *mont)
{
    unsigned long carry = bn_add(r, a, b, mont->n);

    reduce_once(r, carry, mont->m, mont->n);
}

void bn_mod_sub(unsigned long *r, const unsigned long *a, const unsigned long *b,
                const struct bn_mont *mont)
{
    unsigned long e[BN_MAX_LIMBS];
    unsigned long borrow = bn_sub(r, a, b, mont->n);

    /* A borrow means a < b: the result is a - b + m. */
    bn_add(e, r, mont->m, mont->n);
    bn_select(r, e, r, 0UL - borrow, mont->n);
}

void bn_mont_mul(unsigned long *r, const unsigned long *a, const unsigned long *b,
                 const struct bn_mont *mont)
{
    const unsigned long *m = mont->m;
    size_t n = mont->n;
    unsigned long t[BN_MAX_LIMBS + 2];
    size_t i, j;

    for (i = 0; i < n + 2U; i++)
        t[i] = 0;
    /*
     * For each limb b[i]: t = (t + a b[i] + u m) / 2^64 with u chosen so that the sum
     * is divisible by 2^64 (u = t[0] m0inv mod 2^64 after adding a b[i]). With a < m
     * and t < 2m before the step, the new t is below
     * (2m + (2^64 - 1) m + (2^64 - 1) m) / 2^64 < 2m, so t fits in n + 1 limbs between
     * steps and n + 2 during one. After n steps t = (a b + U m) / R < 2m (any b < R)
     * and t = a b R^-1 mod m.
     */
    for (i = 0; i < n; i++) {
        unsigned long carry = 0, u;
        u128 s;

        for (j = 0; j < n; j++) {
            s = (u128)a[j] * b[i] + t[j] + carry;
            t[j] = (unsigned long)s;
            carry = (unsigned long)(s >> 64);
        }
        s = (u128)t[n] + carry;
        t[n] = (unsigned long)s;
        t[n + 1U] = (unsigned long)(s >> 64);

        u = t[0] * mont->m0inv;
        s = (u128)u * m[0] + t[0];
        carry = (unsigned long)(s >> 64);
        for (j = 1; j < n; j++) {
            s = (u128)u * m[j] + t[j] + carry;
            t[j - 1U] = (unsigned long)s;
            carry = (unsigned long)(s >> 64);
        }
        s = (u128)t[n] + carry;
        t[n - 1U] = (unsigned long)s;
        t[n] = t[n + 1U] + (unsigned long)(s >> 64);
    }
    /* t < 2m: subtract m once if t >= m (t[n] is 0 or 1). */
    for (i = 0; i < n; i++)
        r[i] = t[i];
    reduce_once(r, t[n], m, n);
}

/* r = 2a mod m for a < m. */
static void mod_double(unsigned long *r, const unsigned long *a, const unsigned long *m,
                       size_t n)
{
    unsigned long carry = bn_add(r, a, a, n);

    reduce_once(r, carry, m, n);
}

int bn_mont_init(struct bn_mont *mont, const unsigned long *m, size_t n)
{
    unsigned long x, power[BN_MAX_LIMBS];
    size_t i, bits;
    int bit;

    if (n == 0 || n > BN_MAX_LIMBS || (m[0] & 1UL) == 0 || m[n - 1U] == 0 ||
        (n == 1 && m[0] == 1))
        return -1;
    mont->n = n;
    for (i = 0; i < n; i++)
        mont->m[i] = m[i];

    /* m0inv = -m^-1 mod 2^64 by Newton's iteration x = x (2 - m x): an odd x is its own
     * inverse mod 8, and every step doubles the number of correct low bits
     * (3, 6, 12, 24, 48, 96). */
    x = m[0];
    for (i = 0; i < 5; i++)
        x *= 2UL - m[0] * x;
    mont->m0inv = 0UL - x;

    /* one = R mod m: start from 2^(bits - 1) < m and double up to 2^(64 n). */
    bits = bn_bit_length(m, n);
    for (i = 0; i < n; i++)
        mont->one[i] = 0;
    mont->one[(bits - 1U) / 64U] = 1UL << ((bits - 1U) % 64U);
    for (i = bits - 1U; i < 64U * n; i++)
        mod_double(mont->one, mont->one, m, n);

    /* rr = R^2 mod m: power = 2^64 in Montgomery form (64 more doublings), then raise it
     * to the n-th power in Montgomery form: (2^64)^n R = R^2. The loop below reads the
     * eight bits of n. */
    _Static_assert(BN_MAX_LIMBS < 256, "bn_mont_init reads only 8 bits of the limb count");
    for (i = 0; i < n; i++)
        power[i] = mont->one[i];
    for (i = 0; i < 64; i++)
        mod_double(power, power, m, n);
    for (i = 0; i < n; i++)
        mont->rr[i] = mont->one[i];
    for (bit = 7; bit >= 0; bit--) {
        bn_mont_mul(mont->rr, mont->rr, mont->rr, mont);
        if (((n >> bit) & 1U) != 0)
            bn_mont_mul(mont->rr, mont->rr, power, mont);
    }
    return 0;
}

void bn_mont_to(unsigned long *r, const unsigned long *a, const struct bn_mont *mont)
{
    bn_mont_mul(r, a, mont->rr, mont);
}

void bn_mont_from(unsigned long *r, const unsigned long *a, const struct bn_mont *mont)
{
    unsigned long one[BN_MAX_LIMBS];
    size_t i;

    one[0] = 1;
    for (i = 1; i < mont->n; i++)
        one[i] = 0;
    bn_mont_mul(r, a, one, mont);
}

void bn_mont_pow_public(unsigned long *r, const unsigned long *a,
                        const unsigned char *e, size_t e_length,
                        const struct bn_mont *mont)
{
    unsigned long base[BN_MAX_LIMBS], acc[BN_MAX_LIMBS];
    size_t i;
    int bit;

    for (i = 0; i < mont->n; i++) {
        base[i] = a[i];
        acc[i] = mont->one[i];
    }
    for (i = 0; i < e_length; i++) {
        for (bit = 7; bit >= 0; bit--) {
            bn_mont_mul(acc, acc, acc, mont);
            if (((e[i] >> bit) & 1U) != 0)
                bn_mont_mul(acc, acc, base, mont);
        }
    }
    for (i = 0; i < mont->n; i++)
        r[i] = acc[i];
}

void bn_mont_invert_prime(unsigned long *r, const unsigned long *a,
                          const struct bn_mont *mont)
{
    unsigned long two[BN_MAX_LIMBS], exponent[BN_MAX_LIMBS];
    unsigned char bytes[8U * BN_MAX_LIMBS];
    size_t i;

    two[0] = 2;
    for (i = 1; i < mont->n; i++)
        two[i] = 0;
    bn_sub(exponent, mont->m, two, mont->n);
    bn_to_bytes(bytes, 8U * mont->n, exponent, mont->n);
    bn_mont_pow_public(r, a, bytes, 8U * mont->n, mont);
}
