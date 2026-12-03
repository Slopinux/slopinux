/*
 * sinh, cosh, tanh in float, double and long double (C17 7.12.5.4-7.12.5.6, Annex F
 * F.10.2.4-F.10.2.6; D-018).
 *
 * With E = e^|x| - 1 as an extended pair (no cancellation near 0):
 *     sinh|x| = (E + E/(E + 1)) / 2,   tanh|x| = E2 / (E2 + 2) with E2 = e^(2|x|) - 1,
 *     cosh x = (a + 1/a) / 2 with a = e^|x|.
 * Beyond |x| = 40, e^-|x| is below 2^-115 of the result: sinh and cosh are e^|x| / 2,
 * rounded once by slop_ld_scale_round (so the overflow edge is exact). Beyond |x| = 25,
 * tanh rounds to +-1 (1 - 2e^-50 is within 2^-71 of 1).
 */

#include <math.h>

#include "fpbits.h"
#include "math-core.h"

/* e^x - 1 as a pair for 0 <= x <= 50. */
static xpair expm1_pair(long double x)
{
    int m;
    xpair v;

    if (x <= 0.005L)
        return slop_expm1_series(xp_from(x));
    v = slop_exp_reduced(x, &m);                /* m in [0, 73]: exact scaling */
    return xp_sub(xp_scale(v, ld_pow2(m)), xp_from(1.0L));
}

/* e^ax / 2 rounded once, for 40 < ax <= 11400. */
static long double half_exp(long double ax)
{
    int m;
    xpair v = slop_exp_reduced(ax, &m);

    return slop_ld_scale_round(v, m - 1);
}

long double sinhl(long double x)
{
    long double ax = x < 0 ? -x : x;
    long double r;
    xpair e;

    if (x != x)
        return x + x;
    if (ax < ld_pow2(-70) || ax == __builtin_huge_vall())
        return x;                               /* keeps -0 and +-inf */
    if (ax > 11400.0L)
        r = __builtin_huge_vall();
    else if (ax > 40.0L)
        r = half_exp(ax);
    else {
        e = expm1_pair(ax);
        r = xp_scale(xp_add(e, xp_div(e, xp_add(e, xp_from(1.0L)))), 0.5L).hi;
    }
    return x < 0 ? -r : r;
}

long double coshl(long double x)
{
    long double ax = x < 0 ? -x : x;
    int m;
    xpair a;

    if (x != x)
        return x + x;
    if (ax == __builtin_huge_vall())
        return ax;
    if (ax < ld_pow2(-70))
        return 1.0L;
    if (ax > 11400.0L)
        return __builtin_huge_vall();
    if (ax > 40.0L)
        return half_exp(ax);
    a = slop_exp_reduced(ax, &m);
    a = xp_scale(a, ld_pow2(m));                /* m in [0, 58]: exact */
    return xp_scale(xp_add(a, xp_div(xp_from(1.0L), a)), 0.5L).hi;
}

long double tanhl(long double x)
{
    long double ax = x < 0 ? -x : x;
    long double r;
    xpair e;

    if (x != x)
        return x + x;
    if (ax < ld_pow2(-70))
        return x;                               /* keeps -0 */
    if (ax > 25.0L)                             /* including +-inf */
        r = 1.0L;
    else {
        e = expm1_pair(2.0L * ax);
        r = xp_div(e, xp_add(e, xp_from(2.0L))).hi;
    }
    return x < 0 ? -r : r;
}

double sinh(double x) { return (double)sinhl((long double)x); }
float sinhf(float x) { return (float)sinhl((long double)x); }
double cosh(double x) { return (double)coshl((long double)x); }
float coshf(float x) { return (float)coshl((long double)x); }
double tanh(double x) { return (double)tanhl((long double)x); }
float tanhf(float x) { return (float)tanhl((long double)x); }
