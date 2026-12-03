/*
 * sin, cos, tan in float, double and long double (C17 7.12.4.5-7.12.4.7, Annex F
 * F.10.1.5-F.10.1.7; D-018).
 *
 * Argument reduction (Payne & Hanek, 1983): for |x| >= pi/4, x = M * 2^E with a 64-bit
 * integer M. Only the digits of 2/pi near position E matter for x * 2/pi mod 4: earlier
 * digits contribute multiples of 4, later ones less than the precision kept. M is
 * multiplied exactly, in 64-bit limbs, by a 384-bit window of 2/pi's binary digits
 * starting at bit E - 1; the integer part mod 4 is the quadrant q and the fraction f
 * (taken in [-1/2, 1/2)) gives r = f * pi/2. At least 382 fraction bits are formed, so
 * f keeps 128 correct bits even when about 190 leading bits cancel (x very close to a
 * multiple of pi/2). Plain C, 32-bit partial products: no __int128 (D-015).
 *
 * Core: with t = j/64 the nearest table point to r and d = r - t (|d| <= 1/128 + tiny),
 *     sin r = sin t cos d + cos t sin d,   cos r = cos t cos d - sin t sin d,
 * where sin d and cos d are Taylor series up to d^15 and d^16 (the first omitted term
 * is below 2^-150). tan is sin/cos in extended pairs.
 */

#include <math.h>

#include "fpbits.h"
#include "math-consts.h"
#include "math-core.h"

#define WIN_LIMBS 6          /* 384-bit window of 2/pi */
#define PROD_LIMBS (WIN_LIMBS + 1)
#define SIN_TERMS 8          /* d, d^3, ..., d^15 */
#define COS_TERMS 9          /* 1, d^2, ..., d^16 */

/* a * b = hi * 2^64 + lo, from 32-bit halves. */
static void mul64(unsigned long a, unsigned long b, unsigned long *hi, unsigned long *lo)
{
    unsigned long a0 = a & 0xffffffffUL, a1 = a >> 32;
    unsigned long b0 = b & 0xffffffffUL, b1 = b >> 32;
    unsigned long p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    unsigned long mid = (p00 >> 32) + (p01 & 0xffffffffUL) + (p10 & 0xffffffffUL);

    *lo = (p00 & 0xffffffffUL) | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

/* 64 bits of 2/pi starting at digit i (1 = first digit after the binary point). */
static unsigned long two_over_pi_bits(int i)
{
    int idx = (i - 1) / 64;
    int off = (i - 1) % 64;
    unsigned long v = slop_two_over_pi[idx] << off;

    if (off != 0)
        v |= slop_two_over_pi[idx + 1] >> (64 - off);
    return v;
}

/* 64 bits of the little-endian number p[] starting at bit pos (bit 0 = LSB); bits
 * below 0 or above the top read as zero. */
static unsigned long bits_at(const unsigned long *p, int n, int pos)
{
    unsigned long v = 0;
    int k;

    for (k = 0; k < 64; k++) {
        int b = pos + k;

        if (b >= 0 && b < 64 * n && ((p[b / 64] >> (b % 64)) & 1))
            v |= 1UL << k;
    }
    return v;
}

/* The highest set bit below bit `limit` of p[], or -1. */
static int top_bit(const unsigned long *p, int limit)
{
    int b;

    for (b = limit - 1; b >= 0; b--)
        if ((p[b / 64] >> (b % 64)) & 1)
            return b;
    return -1;
}

/* A 64-bit integer v times 2^e as an exact long double (v != 0, result normal). */
static long double scaled_u64(unsigned long v, int e)
{
    int z = __builtin_clzl(v);

    return ld_from_parts(v << z, (unsigned int)(e + 63 - z + LD_BIAS));
}

/* x * 2/pi = q (mod 4) + f with f in [-1/2, 1/2); *r = f * pi/2. ax >= pi/4. */
static int reduce(long double ax, xpair *r)
{
    struct slop_ld_parts p = ld_parts(ax);
    int e2 = (int)(p.se & LD_EXP_MAX) - LD_BIAS - 63;   /* ax = mant * 2^e2 */
    int s = e2 - 1 > 1 ? e2 - 1 : 1;
    unsigned long win[WIN_LIMBS];
    unsigned long prod[PROD_LIMBS] = {0, 0, 0, 0, 0, 0, 0};
    int frac_bits;
    int q;
    int neg = 0;
    int t;
    int k;
    long double fhi;
    long double flo;
    unsigned long lo64;

    for (k = 0; k < WIN_LIMBS; k++)
        win[WIN_LIMBS - 1 - k] = two_over_pi_bits(s + 64 * k);
    for (k = 0; k < WIN_LIMBS; k++) {
        unsigned long hi, lo, carry;
        int i;

        mul64(p.mant, win[k], &hi, &lo);
        prod[k] += lo;
        carry = prod[k] < lo;
        hi += carry;                          /* hi <= 2^64 - 2: cannot wrap */
        prod[k + 1] += hi;
        carry = prod[k + 1] < hi;
        for (i = k + 2; carry && i < PROD_LIMBS; i++) {
            prod[i] += 1;
            carry = prod[i] == 0;
        }
    }
    /* The window's last digit is worth 2^(e2 - (s + 383)), so the product has
     * s + 383 - e2 fraction bits. */
    frac_bits = s + 64 * WIN_LIMBS - 1 - e2;
    q = (int)(bits_at(prod, PROD_LIMBS, frac_bits) & 3);
    if (frac_bits >= 1 && ((prod[(frac_bits - 1) / 64] >> ((frac_bits - 1) % 64)) & 1)) {
        /* f >= 1/2: use f - 1 (two's complement of the fraction) and the next q. */
        unsigned long borrow = 0;

        for (k = 0; k < PROD_LIMBS; k++) {
            unsigned long v = prod[k];

            prod[k] = 0 - v - borrow;
            borrow = (v != 0 || borrow) ? 1 : 0;
        }
        q = (q + 1) & 3;
        neg = 1;
    }
    /* Clear the integer part; prod now holds |f| * 2^frac_bits. */
    for (k = 0; k < PROD_LIMBS; k++) {
        int lo_bit = 64 * k;

        if (lo_bit >= frac_bits)
            prod[k] = 0;
        else if (lo_bit + 64 > frac_bits)
            prod[k] &= (1UL << (frac_bits - lo_bit)) - 1;
    }
    t = top_bit(prod, frac_bits);
    if (t < 0) {                              /* f == 0: x is a multiple of pi/2 */
        *r = xp_from(0.0L);                   /* (cannot happen for x != 0) */
        return q;
    }
    fhi = scaled_u64(bits_at(prod, PROD_LIMBS, t - 63), t - 63 - frac_bits);
    lo64 = bits_at(prod, PROD_LIMBS, t - 127);
    flo = lo64 ? scaled_u64(lo64, t - 127 - frac_bits) : 0.0L;
    *r = xp_mul(xp_fast_two_sum(fhi, flo), slop_pi_2);
    if (neg)
        *r = xp_neg(*r);
    return q;
}

/* (-1)^k / n! as a pair. */
static xpair signed_inv_fact(int n, int k)
{
    return (k & 1) ? xp_neg(slop_inv_fact[n]) : slop_inv_fact[n];
}

/* sin r and cos r for a pair |r| <= pi/4 + tiny. */
static void sincos_core(xpair r, xpair *sr, xpair *cr)
{
    long j = slop_ld_nearest(r.hi * 64.0L);          /* -50 .. 50 */
    long aj = j < 0 ? -j : j;
    xpair d = xp_sub(r, xp_from((long double)j / 64.0L));
    xpair d2 = xp_mul(d, d);
    xpair sd = signed_inv_fact(2 * SIN_TERMS - 1, SIN_TERMS - 1);
    xpair cd = signed_inv_fact(2 * COS_TERMS - 2, COS_TERMS - 1);
    xpair st = slop_sin_tab[aj];
    xpair ct = slop_cos_tab[aj];
    int k;

    for (k = SIN_TERMS - 2; k >= 0; k--)
        sd = xp_add(xp_mul(sd, d2), signed_inv_fact(2 * k + 1, k));
    sd = xp_mul(sd, d);
    for (k = COS_TERMS - 2; k >= 0; k--)
        cd = xp_add(xp_mul(cd, d2), signed_inv_fact(2 * k, k));
    if (j < 0)
        st = xp_neg(st);
    *sr = xp_add(xp_mul(st, cd), xp_mul(ct, sd));
    *cr = xp_sub(xp_mul(ct, cd), xp_mul(st, sd));
}

enum trig_fn { TRIG_SIN, TRIG_COS, TRIG_TAN };

static long double trig(long double x, enum trig_fn fn)
{
    long double ax = x < 0 ? -x : x;
    int neg = x < 0;
    int q = 0;
    xpair r;
    xpair s;
    xpair c;
    xpair v;

    if (x != x)
        return x + x;
    if (ax == __builtin_huge_vall())          /* domain error */
        return __builtin_nanl("");
    if (ax < ld_pow2(-70)) {                   /* sin x, tan x round to x; cos x to 1 */
        return fn == TRIG_COS ? 1.0L : x;
    }
    if (ax <= 0.78539816339744830961L)
        r = xp_from(ax);
    else
        q = reduce(ax, &r);
    sincos_core(r, &s, &c);
    switch (fn) {
    case TRIG_SIN:
        v = (q & 1) ? c : s;
        if (q >= 2)
            v = xp_neg(v);
        return (neg ? xp_neg(v) : v).hi;      /* sin is odd */
    case TRIG_COS:
        v = (q & 1) ? s : c;
        if (q == 1 || q == 2)
            v = xp_neg(v);
        return v.hi;                          /* cos is even */
    default:
        v = (q & 1) ? xp_neg(xp_div(c, s)) : xp_div(s, c);
        return (neg ? xp_neg(v) : v).hi;      /* tan is odd */
    }
}

long double sinl(long double x) { return trig(x, TRIG_SIN); }
long double cosl(long double x) { return trig(x, TRIG_COS); }
long double tanl(long double x) { return trig(x, TRIG_TAN); }
double sin(double x) { return (double)sinl((long double)x); }
double cos(double x) { return (double)cosl((long double)x); }
double tan(double x) { return (double)tanl((long double)x); }
float sinf(float x) { return (float)sinl((long double)x); }
float cosf(float x) { return (float)cosl((long double)x); }
float tanf(float x) { return (float)tanl((long double)x); }
