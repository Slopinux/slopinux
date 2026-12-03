/*
 * pow in float, double and long double (C17 7.12.7.4, Annex F F.10.4.4; D-018).
 *
 * Special cases follow F.10.4.4 exactly (see powl). Otherwise, for finite x != 0:
 *     |x|^y = e^z,  z = y * log|x|,
 * with log|x| as an extended pair (about 2^-114 absolute) and z formed exactly from it
 * (Dekker product), so z's absolute error stays near |z| * 2^-110 and e^z (through
 * the pair-argument exp core) is far below 1 ulp for every |z| that does not overflow
 * or underflow. A negative x needs an integer y; an odd y gives a negative result.
 * Results that are exactly representable (pow(2, 10), pow(9, 0.5), pow(x, 1)) come out
 * exact, because the pair is much closer to them than half an ulp.
 */

#include <math.h>

#include "fpbits.h"
#include "math-core.h"

enum int_kind { NOT_INTEGER, ODD_INTEGER, EVEN_INTEGER };

/* Integer classification of a finite y from its bits. */
static enum int_kind int_kind(long double y)
{
    struct slop_ld_parts p = ld_parts(y);
    int e = (int)(p.se & LD_EXP_MAX) - LD_BIAS;
    int frac_bits;

    if (y == 0.0L)
        return EVEN_INTEGER;
    if (e < 0)
        return NOT_INTEGER;
    if (e >= 64)                 /* the lowest significand bit is worth 2 or more */
        return EVEN_INTEGER;
    frac_bits = 63 - e;          /* significand bits below the units bit */
    if (frac_bits > 0 && (p.mant & ((1UL << frac_bits) - 1)) != 0)
        return NOT_INTEGER;
    return ((p.mant >> frac_bits) & 1) ? ODD_INTEGER : EVEN_INTEGER;
}

long double powl(long double x, long double y)
{
    long double inf = __builtin_huge_vall();
    long double ax = ld_fabs(x);
    enum int_kind kind;
    int neg;
    int m;
    long double r;
    xpair z;
    xpair v;

    if (y == 0.0L)                       /* pow(x, +-0) = 1, even for a NaN x */
        return 1.0L;
    if (x == 1.0L)                       /* pow(+1, y) = 1, even for a NaN y */
        return 1.0L;
    if (x != x || y != y)
        return x + y;
    if (ld_fabs(y) == inf) {
        if (ax == 1.0L)                  /* pow(-1, +-inf) = 1 */
            return 1.0L;
        return ((ax < 1.0L) == (y < 0)) ? inf : 0.0L;
    }
    kind = int_kind(y);
    if (x == 0.0L) {
        if (y < 0)                       /* pole: +-inf for odd y, else +inf */
            return kind == ODD_INTEGER ? (ld_parts(x).se & 0x8000U ? -inf : inf) : inf;
        return kind == ODD_INTEGER ? x : 0.0L;
    }
    if (ax == inf) {
        if (x > 0)
            return y < 0 ? 0.0L : inf;
        if (y < 0)
            return kind == ODD_INTEGER ? -0.0L : 0.0L;
        return kind == ODD_INTEGER ? -inf : inf;
    }
    if (x < 0 && kind == NOT_INTEGER)    /* domain error */
        return __builtin_nanl("");
    neg = x < 0 && kind == ODD_INTEGER;

    /* x = -1 (x = +1 returned above): every |y| > 2^64 is an even integer, and finite
     * integer y give +-1 exactly; the shortcut below must not see |x| == 1. */
    if (ax == 1.0L)
        return neg ? -1.0L : 1.0L;
    /* |y| > 2^16000 with |x| != 1: |y log|x|| is far beyond the range either way (and
     * would overflow the Veltkamp split below). */
    if (ld_fabs(y) > ld_pow2(16000)) {
        r = ((ax > 1.0L) == (y > 0)) ? inf : 0.0L;
        return neg ? -r : r;
    }
    z = xp_mul_ld(slop_log_pair(ax), y);
    if (z.hi > 11357.0L)
        r = inf;
    else if (z.hi < -11500.0L)
        r = 0.0L;
    else {
        v = slop_exp_reduced_pair(z, &m); /* sets m: keep it out of the call below */
        r = slop_ld_scale_round(v, m);
    }
    return neg ? -r : r;
}

double pow(double x, double y)
{
    return (double)powl((long double)x, (long double)y);
}

float powf(float x, float y)
{
    return (float)powl((long double)x, (long double)y);
}
