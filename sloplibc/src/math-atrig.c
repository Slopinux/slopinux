/*
 * atan, atan2, asin, acos in float, double and long double (C17 7.12.4.1-7.12.4.4,
 * Annex F F.10.1.1-F.10.1.4; D-018).
 *
 * Core: atan_ratio(n, d) = atan(n/d) for pairs n, d >= 0, not both zero. It divides the
 * smaller by the larger, so the argument t is in [0, 1] and nothing overflows; when
 * n > d it returns pi/2 - atan(d/n). For t, with c = j/64 the nearest table point,
 *     atan t = atan c + atan u,   u = (t - c)/(1 + t c),   |u| <= 2^-7,
 * and atan u = u - u^3/3 + ... (10 terms; the first omitted one is below 2^-150).
 * asin x = atan(|x| / sqrt(1 - x^2)) and acos x = atan2(sqrt(1 - x^2), x), with
 * 1 - x^2 = (1 - x)(1 + x) formed exactly, so neither cancels near |x| = 1.
 */

#include <math.h>

#include "fpbits.h"
#include "math-consts.h"
#include "math-core.h"

#define ATAN_TERMS 10

static long double ld_fsqrt(long double x)
{
    long double r;

    __asm__("fsqrt" : "=t"(r) : "0"(x)); /* correctly rounded x87 square root */
    return r;
}

/* sqrt(a) for a pair a >= 0: one Newton correction on the x87 square root. */
static xpair xp_sqrt(xpair a)
{
    long double s = ld_fsqrt(a.hi);
    xpair sq;
    long double rem;

    if (s == 0.0L)
        return xp_from(0.0L);
    sq = xp_two_prod(s, s);
    rem = ((a.hi - sq.hi) - sq.lo) + a.lo;
    return xp_fast_two_sum(s, rem / (2.0L * s));
}

/* atan(t) for a pair t in [0, 1]. */
static xpair atan_core(xpair t)
{
    long j = slop_ld_nearest(t.hi * 64.0L);          /* 0 .. 64 */
    long double c = (long double)j / 64.0L;
    xpair u = xp_div(xp_sub(t, xp_from(c)), xp_add(xp_from(1.0L), xp_mul_ld(t, c)));
    xpair u2 = xp_mul(u, u);
    xpair p = slop_inv_odd[ATAN_TERMS - 1];
    int n;

    if ((ATAN_TERMS - 1) & 1)
        p = xp_neg(p);
    for (n = ATAN_TERMS - 2; n >= 0; n--)
        p = xp_add(xp_mul(p, u2), (n & 1) ? xp_neg(slop_inv_odd[n]) : slop_inv_odd[n]);
    return xp_add(slop_atan_tab[j], xp_mul(u, p));
}

/* a * 2^k exactly, for any k that keeps a normal (two steps when k < -16382). */
static xpair xp_scale_pow2(xpair a, int k)
{
    if (k < -16382)
        return xp_scale(xp_scale(a, ld_pow2(-16382)), ld_pow2(k + 16382));
    return xp_scale(a, ld_pow2(k));
}

/* atan(n/d) for pairs n, d >= 0, not both zero. Both are first scaled by the same
 * power of two so that the larger is in [1, 2): the pair division's Veltkamp split
 * multiplies by 2^32 + 1 and must not overflow (atan(LDBL_MAX) would give NaN). */
static xpair atan_ratio(xpair n, xpair d)
{
    long double big = n.hi > d.hi ? n.hi : d.hi;
    int e = (int)(ld_parts(big).se & LD_EXP_MAX) - LD_BIAS;

    n = xp_scale_pow2(n, -e);
    d = xp_scale_pow2(d, -e);
    if (n.hi <= d.hi)
        return atan_core(xp_div(n, d));
    return xp_sub(slop_pi_2, atan_core(xp_div(d, n)));
}

static long double ld_abs(long double x)
{
    return x < 0 ? -x : x;
}

static int ld_signbit(long double x)
{
    return (ld_parts(x).se & 0x8000U) != 0;
}

long double atanl(long double x)
{
    long double ax = ld_abs(x);
    xpair a;

    if (x != x)
        return x + x;
    if (ax < ld_pow2(-70))                     /* atan x rounds to x; keeps -0 */
        return x;
    if (ax == __builtin_huge_vall())
        a = slop_pi_2;
    else
        a = atan_ratio(xp_from(ax), xp_from(1.0L));
    return (x < 0 ? xp_neg(a) : a).hi;
}

long double atan2l(long double y, long double x)
{
    long double inf = __builtin_huge_vall();
    long double ay = ld_abs(y);
    long double ax = ld_abs(x);
    int ny = ld_signbit(y);
    int nx = ld_signbit(x);
    xpair a;

    if (x != x || y != y)
        return x + y;
    if (y == 0.0L)                              /* +-0 or +-pi, by the sign of x */
        a = nx ? slop_pi : xp_from(0.0L);
    else if (x == 0.0L)
        a = slop_pi_2;
    else if (ay == inf)                          /* +-pi/4, +-pi/2, +-3pi/4 */
        a = ax == inf ? xp_mul_ld(slop_pi_2, nx ? 1.5L : 0.5L) : slop_pi_2;
    else if (ax == inf)
        a = nx ? slop_pi : xp_from(0.0L);
    else {
        /* Biased exponents (0 for subnormals, which only makes them smaller). */
        int ey = (int)(ld_parts(ay).se & LD_EXP_MAX);
        int ex = (int)(ld_parts(ax).se & LD_EXP_MAX);

        if (ey - ex < -16300) {
            /* |y/x| < 2^-16299: atan(t) = t - t^3/3 rounds as t does. One division
             * is correctly rounded, also into the subnormal range. */
            if (!nx)
                return ny ? -(ay / ax) : ay / ax;
            a = slop_pi;                         /* pi - tiny rounds to pi */
        } else if (ey - ex > 16300) {
            a = slop_pi_2;                       /* pi/2 -+ (less than 2^-16299) */
        } else {
            /* A subnormal operand: the other is below 2^-82 here, so scaling both by
             * 2^128 is exact and cannot overflow. */
            if (ey == 0 || ex == 0) {
                ay *= ld_pow2(128);
                ax *= ld_pow2(128);
            }
            a = atan_ratio(xp_from(ay), xp_from(ax));
            if (nx)
                a = xp_sub(slop_pi, a);
        }
    }
    return (ny ? xp_neg(a) : a).hi;
}

long double asinl(long double x)
{
    long double ax = ld_abs(x);
    xpair a;

    if (x != x)
        return x + x;
    if (ax > 1.0L)                              /* domain error, including inf */
        return __builtin_nanl("");
    if (ax < ld_pow2(-70))                      /* asin x rounds to x; keeps -0 */
        return x;
    /* 1 - x^2 = (1 - |x|)(1 + |x|): 1 - |x| is exact for |x| >= 1/2, and for smaller
     * |x| the pair sum keeps it exact too. */
    a = atan_ratio(xp_from(ax),
                   xp_sqrt(xp_mul(xp_two_sum(1.0L, -ax), xp_two_sum(1.0L, ax))));
    return (x < 0 ? xp_neg(a) : a).hi;
}

long double acosl(long double x)
{
    long double ax = ld_abs(x);
    xpair a;

    if (x != x)
        return x + x;
    if (ax > 1.0L)
        return __builtin_nanl("");
    if (x == 1.0L)
        return 0.0L;
    a = atan_ratio(xp_sqrt(xp_mul(xp_two_sum(1.0L, -ax), xp_two_sum(1.0L, ax))),
                   xp_from(ax));
    if (x < 0)
        a = xp_sub(slop_pi, a);
    return a.hi;
}

double atan(double x) { return (double)atanl((long double)x); }
float atanf(float x) { return (float)atanl((long double)x); }
double asin(double x) { return (double)asinl((long double)x); }
float asinf(float x) { return (float)asinl((long double)x); }
double acos(double x) { return (double)acosl((long double)x); }
float acosf(float x) { return (float)acosl((long double)x); }

double atan2(double y, double x)
{
    return (double)atan2l((long double)y, (long double)x);
}

float atan2f(float y, float x)
{
    return (float)atan2l((long double)y, (long double)x);
}
