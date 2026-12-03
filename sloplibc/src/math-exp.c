/*
 * exp, exp2, expm1 in float, double and long double (C17 7.12.6.1-7.12.6.3, Annex F
 * F.10.3.1-F.10.3.3; D-018).
 *
 * Core: e^x = 2^q * 2^(j/64) * e^r with k = round(x * 64/ln 2), j = k mod 64,
 * q = (k - j)/64 and r = x - k * ln(2)/64, |r| <= ln(2)/128 + tiny. ln(2)/64 is held as
 * c1 + c2 + c3 (c1 with 40 bits, so k * c1 is exact and x - k * c1 is exact by
 * Sterbenz's lemma); r is formed as an extended pair. e^r - 1 is a Taylor series with
 * 1/n! coefficients (17 terms: the first omitted term is below 2^-140 relative).
 * The long double result is the pair rounded once (slop_ld_scale_round); double and
 * float round that again, which stays below 1 ulp because the long double carries
 * 11 or 40 more bits.
 */

#include <math.h>

#include "fpbits.h"
#include "math-consts.h"
#include "math-core.h"

#define EXPM1_TERMS 17

long slop_ld_nearest(long double v)
{
    return (long)(v < 0 ? v - 0.5L : v + 0.5L);
}

xpair slop_expm1_series(xpair r)
{
    xpair s = slop_inv_fact[EXPM1_TERMS];
    int n;

    for (n = EXPM1_TERMS - 1; n >= 1; n--)
        s = xp_add(xp_mul(s, r), slop_inv_fact[n]);
    return xp_mul(s, r);
}

/* 2^(j/64) * e^r as a pair. */
static xpair scale_by_table(int j, xpair r)
{
    xpair t = slop_exp2_tab[j];

    return xp_add(t, xp_mul(t, slop_expm1_series(r)));
}

xpair slop_exp_reduced_pair(xpair z, int *m)
{
    long k = slop_ld_nearest(z.hi * slop_n_ln2);
    long double kf = (long double)k;
    int j = (int)(k & (SLOP_EXP_N - 1));
    xpair r;

    *m = (int)((k - j) / SLOP_EXP_N);
    r = xp_two_sum(z.hi - kf * slop_ln2_n_c1, z.lo); /* the difference is exact */
    r = xp_sub(r, xp_two_prod(kf, slop_ln2_n_c2));
    r = xp_sub(r, xp_from(kf * slop_ln2_n_c3));
    return scale_by_table(j, r);
}

xpair slop_exp_reduced(long double x, int *m)
{
    return slop_exp_reduced_pair(xp_from(x), m);
}

long double slop_ld_scale_round(xpair v, int m)
{
    long double hs;
    long double back;
    long double rem;
    long double half;
    int ms;

    if (m > 16383) /* the first factor is exact or overflows to infinity */
        return (v.hi * ld_pow2(16383)) * ld_pow2(m - 16383);
    if (m >= -16300) /* |result| >= 2^-16305: normal, the scaling is exact */
        return v.hi * ld_pow2(m);
    /* Subnormal range. Move the pair down exactly to just above it (lo stays normal),
     * round hi once, then correct by one unit of the subnormal grid when the
     * remainder including lo passes half a unit. */
    v = xp_scale(v, ld_pow2(-16000));
    ms = m + 16000;                           /* in [-1000, -300] */
    if (ms < -1000)
        return v.hi < 0 ? -0.0L : 0.0L;       /* far below half the least subnormal */
    hs = v.hi * ld_pow2(ms);                  /* rounds once */
    back = hs * ld_pow2(-ms);                 /* exact */
    rem = (v.hi - back) + v.lo;               /* v.hi - back is exact (Sterbenz) */
    half = ld_pow2(-16446 - ms);              /* half a subnormal unit, scaled up */
    if (rem > half)
        hs += ld_from_parts(1, 0);            /* + 2^-16445 */
    else if (rem < -half)
        hs -= ld_from_parts(1, 0);
    return hs;
}

long double expl(long double x)
{
    int m;
    xpair v;

    if (x != x)
        return x + x;
    if (x > 11357.0L) /* e^11357 > LDBL_MAX, and +inf */
        return __builtin_huge_vall();
    if (x < -11500.0L) /* below half the least subnormal, and -inf */
        return 0.0L;
    v = slop_exp_reduced(x, &m); /* sets m: keep it out of the call's arguments */
    return slop_ld_scale_round(v, m);
}

double exp(double x)
{
    return (double)expl((long double)x);
}

float expf(float x)
{
    return (float)expl((long double)x);
}

long double exp2l(long double x)
{
    long k;
    int j;
    xpair r;

    if (x != x)
        return x + x;
    if (x >= 16384.0L)
        return __builtin_huge_vall();
    if (x < -16500.0L)
        return 0.0L;
    k = slop_ld_nearest(x * SLOP_EXP_N);  /* x * 64 is exact */
    j = (int)(k & (SLOP_EXP_N - 1));
    /* r = x - k/64 is exact; e^(r ln 2) with r ln 2 as a pair. */
    r = xp_mul(xp_from(x - (long double)k / SLOP_EXP_N), slop_ln2);
    return slop_ld_scale_round(scale_by_table(j, r), (int)((k - j) / SLOP_EXP_N));
}

double exp2(double x)
{
    return (double)exp2l((long double)x);
}

float exp2f(float x)
{
    return (float)exp2l((long double)x);
}

long double expm1l(long double x)
{
    long double ax = x < 0 ? -x : x;
    int m;
    xpair v;

    if (x != x)
        return x + x;
    if (x > 11357.0L)
        return __builtin_huge_vall();
    if (x < -50.0L) /* e^x < 2^-72: the result rounds to -1, and -inf */
        return -1.0L;
    if (ax <= ld_pow2(-70)) /* x^2/2 is below half an ulp of x; keeps -0 */
        return x;
    if (ax <= 0.005L)
        return slop_expm1_series(xp_from(x)).hi;
    v = slop_exp_reduced(x, &m);
    if (x > 50.0L) /* the 1 is below 2^-72 of the result */
        return slop_ld_scale_round(v, m);
    /* m in [-73, 73]: scaling the pair is exact; |result| >= 0.005 keeps the
     * relative error of the subtraction tiny. */
    return xp_sub(xp_scale(v, ld_pow2(m)), xp_from(1.0L)).hi;
}

double expm1(double x)
{
    return (double)expm1l((long double)x);
}

float expm1f(float x)
{
    return (float)expm1l((long double)x);
}
