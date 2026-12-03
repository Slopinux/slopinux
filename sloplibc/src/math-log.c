/*
 * log, log2, log10, log1p in float, double and long double (C17 7.12.6.7-7.12.6.10,
 * 7.12.6.9, Annex F F.10.3.7-F.10.3.10; D-018).
 *
 * Core: y = 2^e * m with m in [sqrt(1/2), sqrt(2)), so that y near 1 has e = 0 and no
 * cancellation. With c = j/64 the nearest table point to m (c = 1 when m is near 1,
 * where log c is exactly 0):
 *     log m = log c + log(m/c) = log c + 2 atanh(s),  s = (m - c)/(m + c),
 * |s| < 0.0056, and 2 atanh(s) = 2s (1 + s^2/3 + s^4/5 + ...), 11 terms (the first
 * omitted one is below 2^-160 relative). m - c is exact (Sterbenz); the rest is in
 * extended pairs. log2 and log10 scale log m by a pair 1/ln 2 or 1/ln 10 and add e or
 * e * log10(2), so exact cases (log2 of a power of two) come out exact.
 */

#include <math.h>

#include "fpbits.h"
#include "math-consts.h"
#include "math-core.h"

#define ATANH_TERMS 11

/* 2 atanh(s) = log((1 + s)/(1 - s)) for a pair |s| < 0.0056. */
static xpair log_series(xpair s)
{
    xpair t = xp_mul(s, s);
    xpair p = slop_inv_odd[ATANH_TERMS - 1];
    int n;

    for (n = ATANH_TERMS - 2; n >= 0; n--)
        p = xp_add(xp_mul(p, t), slop_inv_odd[n]);
    return xp_mul(xp_scale(s, 2.0L), p);
}

/* log(y) = *e * ln 2 + result, for a pair y with y.hi positive, finite and normal. */
static xpair log_parts(xpair y, int *e)
{
    struct slop_ld_parts p = ld_parts(y.hi);
    int ex = (int)(p.se & LD_EXP_MAX) - LD_BIAS;
    xpair m;
    long j;
    long double c;
    xpair s;

    /* m.hi in [1, 2), exact. 2^-16383 is not a normal long double, so the top
     * binade is scaled in two steps (ld_pow2 takes -16382 .. 16383). */
    if (ex > 16382)
        m = xp_scale(xp_scale(y, ld_pow2(-16382)), ld_pow2(16382 - ex));
    else
        m = xp_scale(y, ld_pow2(-ex));
    if (m.hi >= 1.41421356237309504880L) {
        m = xp_scale(m, 0.5L);
        ex++;
    }
    *e = ex;
    j = slop_ld_nearest(m.hi * 64.0L);           /* 45 .. 91 */
    c = (long double)j / 64.0L;
    s = xp_div(xp_sub(m, xp_from(c)), xp_add(m, xp_from(c)));
    return xp_add(slop_log_tab[j - SLOP_LOG_J_MIN], log_series(s));
}

/* Shared argument checks; returns 1 and sets *special when the result is fixed. */
static int log_special(long double x, long double *special)
{
    if (x != x) {
        *special = x + x;
        return 1;
    }
    if (x < 0.0L) {                 /* including -inf: domain error */
        *special = __builtin_nanl("");
        return 1;
    }
    if (x == 0.0L) {                /* log(+-0) = -inf */
        *special = -__builtin_huge_vall();
        return 1;
    }
    if (x == __builtin_huge_vall()) {
        *special = x;
        return 1;
    }
    return 0;
}

/* log(x) = (*e) ln 2 + result for finite x > 0, subnormals included. */
static xpair log_of(long double x, int *e)
{
    int extra = 0;
    xpair l;

    if (x < ld_pow2(-16382)) {      /* subnormal: scale into the normal range */
        x *= ld_pow2(64);
        extra = -64;
    }
    l = log_parts(xp_from(x), e);
    *e += extra;
    return l;
}

xpair slop_log_pair(long double x)
{
    int e;
    xpair l = log_of(x, &e);

    return xp_add(xp_mul_ld(slop_ln2, (long double)e), l);
}

long double logl(long double x)
{
    long double r;

    if (log_special(x, &r))
        return r;
    return slop_log_pair(x).hi;
}

long double log2l(long double x)
{
    long double r;
    int e;
    xpair l;

    if (log_special(x, &r))
        return r;
    l = log_of(x, &e);
    return xp_add(xp_from((long double)e), xp_mul(l, slop_inv_ln2)).hi;
}

long double log10l(long double x)
{
    long double r;
    int e;
    xpair l;

    if (log_special(x, &r))
        return r;
    l = log_of(x, &e);
    return xp_add(xp_mul_ld(slop_log10_2, (long double)e), xp_mul(l, slop_inv_ln10)).hi;
}

long double log1pl(long double x)
{
    long double ax = x < 0 ? -x : x;
    int e;
    xpair l;

    if (x != x)
        return x + x;
    if (x == -1.0L)
        return -__builtin_huge_vall();
    if (x < -1.0L)                  /* including -inf */
        return __builtin_nanl("");
    if (x == __builtin_huge_vall())
        return x;
    if (ax <= ld_pow2(-70))         /* x - x^2/2 rounds to x; keeps -0 */
        return x;
    if (ax <= 1.0L / 128.0L)        /* log(1 + x) = 2 atanh(x / (2 + x)) */
        return log_series(xp_div(xp_from(x), xp_two_sum(2.0L, x))).hi;
    l = log_parts(xp_two_sum(1.0L, x), &e); /* 1 + x exactly, as a pair */
    return xp_add(xp_mul_ld(slop_ln2, (long double)e), l).hi;
}

double log(double x) { return (double)logl((long double)x); }
float logf(float x) { return (float)logl((long double)x); }
double log2(double x) { return (double)log2l((long double)x); }
float log2f(float x) { return (float)log2l((long double)x); }
double log10(double x) { return (double)log10l((long double)x); }
float log10f(float x) { return (float)log10l((long double)x); }
double log1p(double x) { return (double)log1pl((long double)x); }
float log1pf(float x) { return (float)log1pl((long double)x); }
