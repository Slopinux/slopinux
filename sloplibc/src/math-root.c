/*
 * hypot and cbrt in float, double and long double (C17 7.12.7.3, 7.12.7.1, Annex F
 * F.10.4.3, F.10.4.1; D-018).
 *
 * hypot: with a >= b the magnitudes, both are scaled by 2^-e so that a is in [1, 2)
 * (exact); a^2 + b^2 is formed exactly as a pair from two Dekker products, its square
 * root taken in pairs and scaled back with one rounding, so neither the squares nor
 * the result overflow or underflow early. When b < a 2^-70 the result rounds to a.
 *
 * cbrt: x = m * 2^(3k) with m in [1, 8); Newton's method in long double, then one
 * Newton step in extended pairs (y^3 formed exactly), so exact cubes come out exact.
 */

#include <math.h>

#include "fpbits.h"
#include "math-core.h"

static int ld_exponent(long double x)
{
    return (int)(ld_parts(x).se & LD_EXP_MAX) - LD_BIAS;
}

/* x * 2^k for a normal long double x and a result that stays normal. */
static long double ld_scale(long double x, int k)
{
    if (k < -16382)
        return x * ld_pow2(-16382) * ld_pow2(k + 16382);
    if (k > 16383)
        return x * ld_pow2(16383) * ld_pow2(k - 16383);
    return x * ld_pow2(k);
}

long double hypotl(long double x, long double y)
{
    long double inf = __builtin_huge_vall();
    long double a = ld_fabs(x);
    long double b = ld_fabs(y);
    long double t;
    int extra = 0;
    int e;
    xpair s;

    if (a == inf || b == inf)                   /* even if the other is a NaN */
        return inf;
    if (x != x || y != y)
        return x + y;
    if (a < b) {
        t = a;
        a = b;
        b = t;
    }
    if (b == 0.0L)
        return a;
    if (ld_exponent(a) - ld_exponent(b) > 70)   /* a sqrt(1 + t^2), t^2/2 < 2^-141 */
        return a;
    if (a < ld_pow2(-16382)) {                  /* both subnormal: scale up exactly */
        a *= ld_pow2(128);
        b *= ld_pow2(128);
        extra = -128;
    }
    e = ld_exponent(a);
    a = ld_scale(a, -e);
    b = ld_scale(b, -e);                        /* >= 2^-71: still normal */
    s = xp_add(xp_two_prod(a, a), xp_two_prod(b, b));
    return slop_ld_scale_round(xp_sqrt(s), e + extra);
}

long double cbrtl(long double x)
{
    long double ax = ld_fabs(x);
    long double m;
    long double y;
    int extra = 0;
    int e;
    int k;
    int i;
    xpair yp;
    xpair y3;

    if (x != x)
        return x + x;
    if (x == 0.0L || ax == __builtin_huge_vall())
        return x;
    if (ax < ld_pow2(-16382)) {                 /* subnormal: 2^192 = (2^64)^3 */
        ax *= ld_pow2(192);
        extra = -64;
    }
    e = ld_exponent(ax);
    k = e >= 0 ? e / 3 : -((-e + 2) / 3);       /* floor(e / 3) */
    m = ld_scale(ax, -3 * k);                   /* in [1, 8) */
    y = m < 2.0L ? 1.1L : (m < 4.0L ? 1.4L : 1.8L);
    for (i = 0; i < 8; i++)
        y -= (y * y * y - m) / (3.0L * y * y);
    yp = xp_from(y);
    y3 = xp_mul_ld(xp_two_prod(y, y), y);
    yp = xp_add(yp, xp_from((m - y3.hi - y3.lo) / (3.0L * y * y)));
    y = ld_scale(yp.hi, k + extra);             /* exact: the result is normal */
    return x < 0 ? -y : y;
}

double hypot(double x, double y)
{
    return (double)hypotl((long double)x, (long double)y);
}

float hypotf(float x, float y)
{
    return (float)hypotl((long double)x, (long double)y);
}

double cbrt(double x) { return (double)cbrtl((long double)x); }
float cbrtf(float x) { return (float)cbrtl((long double)x); }
