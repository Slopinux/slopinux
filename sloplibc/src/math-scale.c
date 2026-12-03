/*
 * Exact helpers: frexp, ldexp, scalbn, modf for float, double and long double (C17
 * 7.12.6.4, 7.12.6.6, 7.12.6.12, 7.12.6.13; D-018).
 *
 * Each is implemented once on the x87 long double. Every float and double is exactly
 * a long double, and frexp/modf results are representable in the argument's type, so
 * the narrower versions convert, call the long double version and convert back
 * exactly. scalbn rounds at most once (see scalbnl and the clamps below).
 *
 * x87 encodings with a non-zero exponent and a clear integer bit ("unnormals",
 * "pseudo-infinities", "pseudo-NaNs") are invalid operands to the x87 and are treated
 * as NaN: x + x turns them into the default NaN.
 */

#include <math.h>

#include "fpbits.h"

#define LD_SIGN 0x8000U

static int ld_is_invalid_encoding(struct slop_ld_parts p)
{
    unsigned int e = p.se & LD_EXP_MAX;

    return e != 0 && (p.mant & LD_INT_BIT) == 0;
}

long double frexpl(long double x, int *exp)
{
    struct slop_ld_parts p = ld_parts(x);
    unsigned int e = p.se & LD_EXP_MAX;
    unsigned int sign = p.se & LD_SIGN;

    *exp = 0;
    if (ld_is_invalid_encoding(p) || e == LD_EXP_MAX)
        return x + x; /* NaN (quieted) or infinity; *exp is unspecified, set to 0 */
    if (e == 0) {
        int shift;

        if (p.mant == 0)
            return x; /* signed zero */
        /* Subnormal (or pseudo-denormal with the integer bit set): value is
         * mant * 2^(-16382 - 63). Normalise so bit 63 is set. */
        shift = __builtin_clzl(p.mant);
        *exp = -16381 - shift;
        return ld_from_parts(p.mant << shift, sign | (LD_BIAS - 1));
    }
    *exp = (int)e - (LD_BIAS - 1);
    return ld_from_parts(p.mant, sign | (LD_BIAS - 1));
}

/*
 * x * 2^n with one rounding. A shift beyond the exponent range is split: for large n
 * the first factor 2^16383 is exact or overflows; for very negative n the first factor
 * 2^(-16382 + 64) keeps any x >= 2^-64 normal (exact), and when x < 2^-64 the exact
 * result is below half the smallest subnormal, so both paths give zero. Only the final
 * multiplication can round.
 */
long double scalbnl(long double x, int n)
{
    if (n > 16383) {
        x *= ld_pow2(16383);
        n -= 16383;
        if (n > 16383) {
            x *= ld_pow2(16383);
            n -= 16383;
            if (n > 16383)
                n = 16383;
        }
    } else if (n < -16382) {
        x *= ld_pow2(-16382 + 64);
        n += 16382 - 64;
        if (n < -16382) {
            x *= ld_pow2(-16382 + 64);
            n += 16382 - 64;
            if (n < -16382)
                n = -16382;
        }
    }
    return x * ld_pow2(n);
}

long double ldexpl(long double x, int n)
{
    return scalbnl(x, n);
}

long double modfl(long double x, long double *iptr)
{
    struct slop_ld_parts p = ld_parts(x);
    unsigned int e = p.se & LD_EXP_MAX;
    unsigned int sign = p.se & LD_SIGN;
    int unbiased;
    unsigned long frac_mask;
    long double ipart;
    long double frac;

    if (ld_is_invalid_encoding(p) || (e == LD_EXP_MAX && p.mant != LD_INT_BIT)) {
        *iptr = x + x; /* NaN */
        return x + x;
    }
    if (e == LD_EXP_MAX) { /* infinity: integral part inf, fraction signed zero */
        *iptr = x;
        return ld_from_parts(0, sign);
    }
    unbiased = (int)e - LD_BIAS;
    if (unbiased < 0) { /* |x| < 1, including zeros and subnormals */
        *iptr = ld_from_parts(0, sign);
        return x;
    }
    if (unbiased >= 63) { /* no fraction bits */
        *iptr = x;
        return ld_from_parts(0, sign);
    }
    frac_mask = (1UL << (63 - unbiased)) - 1;
    ipart = ld_from_parts(p.mant & ~frac_mask, p.se);
    *iptr = ipart;
    frac = x - ipart; /* exact: same sign, |frac| < 1, fits in x's precision */
    if (frac == 0.0L)
        return ld_from_parts(0, sign); /* the zero fraction keeps x's sign */
    return frac;
}

double frexp(double x, int *exp)
{
    return (double)frexpl((long double)x, exp);
}

float frexpf(float x, int *exp)
{
    return (float)frexpl((long double)x, exp);
}

/*
 * double: |n| beyond 2200 cannot change the result (2^-1074 * 2^2200 overflows and
 * DBL_MAX * 2^-2200 is below half the smallest subnormal), and within it the product
 * is exact in long double, so the only rounding is the conversion to double.
 */
double scalbn(double x, int n)
{
    if (n > 2200)
        n = 2200;
    else if (n < -2200)
        n = -2200;
    return (double)((long double)x * ld_pow2(n));
}

double ldexp(double x, int n)
{
    return scalbn(x, n);
}

/* float: the same argument with 400 (2^-149 * 2^400 overflows; FLT_MAX * 2^-400 is
 * below half of 2^-149). */
float scalbnf(float x, int n)
{
    if (n > 400)
        n = 400;
    else if (n < -400)
        n = -400;
    return (float)((long double)x * ld_pow2(n));
}

float ldexpf(float x, int n)
{
    return scalbnf(x, n);
}

double modf(double x, double *iptr)
{
    long double ip;
    double frac = (double)modfl((long double)x, &ip);

    *iptr = (double)ip;
    return frac;
}

float modff(float x, float *iptr)
{
    long double ip;
    float frac = (float)modfl((long double)x, &ip);

    *iptr = (float)ip;
    return frac;
}
