/*
 * Exact double functions (C17 7.12), D-016. They work on the IEEE 754 binary64 bit
 * pattern: sign (1 bit), biased exponent (11), fraction (52). No libm and no
 * compiler runtime helpers are used.
 */

#include <math.h>
#include <stddef.h>

#define SIGN_BIT  0x8000000000000000UL
#define FRAC_MASK 0x000fffffffffffffUL
#define IMPLICIT  0x0010000000000000UL

/* Reading a union member other than the one last written reinterprets the bytes
 * (C17 6.5.2.3 footnote 97); this compiles to register moves, not memcpy calls. */
union slop_double_bits {
    double d;
    unsigned long u;
};

static unsigned long bits_of(double x)
{
    union slop_double_bits v;

    v.d = x;
    return v.u;
}

static double from_bits(unsigned long u)
{
    union slop_double_bits v;

    v.u = u;
    return v.d;
}

/* Unbiased exponent; 1024 for inf/NaN, -1023 for zero/subnormal. */
static int exponent_of(unsigned long u)
{
    return (int)((u >> 52) & 0x7ff) - 1023;
}

static int is_nan_bits(unsigned long u)
{
    return (u & ~SIGN_BIT) > 0x7ff0000000000000UL;
}

double fabs(double x)
{
    return from_bits(bits_of(x) & ~SIGN_BIT);
}

double copysign(double x, double y)
{
    return from_bits((bits_of(x) & ~SIGN_BIT) | (bits_of(y) & SIGN_BIT));
}

double trunc(double x)
{
    unsigned long u = bits_of(x);
    int e = exponent_of(u);

    if (e >= 52)
        return x; /* already an integer, or inf/NaN */
    if (e < 0)
        return from_bits(u & SIGN_BIT); /* |x| < 1: signed zero */
    return from_bits(u & ~(FRAC_MASK >> e));
}

double floor(double x)
{
    double t = trunc(x);

    /* t is an integer below 2^52 here, so t - 1 is exact. */
    if (t != x && x < 0)
        return t - 1.0;
    return t;
}

double ceil(double x)
{
    double t = trunc(x);

    if (t != x && x > 0)
        return t + 1.0;
    return t; /* keeps the sign of -0.5 -> -0.0 */
}

double round(double x)
{
    unsigned long u = bits_of(x);
    int e = exponent_of(u);
    unsigned long mask;

    if (e >= 52)
        return x;
    if (e < -1)
        return from_bits(u & SIGN_BIT); /* |x| < 0.5 */
    if (e == -1)
        return from_bits((u & SIGN_BIT) | 0x3ff0000000000000UL); /* 0.5 <= |x| < 1 */
    /* Add half a unit to the magnitude, then drop the fraction bits; a carry moves
     * into the exponent correctly (1.5 -> 2.0). */
    mask = FRAC_MASK >> e;
    u += (mask + 1) >> 1;
    return from_bits(u & ~mask);
}

/*
 * The exact remainder x - n*y, with n = trunc(x/y), by long division of the integer
 * mantissas. The result always fits in a double, so no rounding is involved.
 */
double fmod(double x, double y)
{
    unsigned long ux = bits_of(x);
    unsigned long uy = bits_of(y);
    unsigned long sign = ux & SIGN_BIT;
    unsigned long mx;
    unsigned long my;
    int ex;
    int ey;

    ux &= ~SIGN_BIT;
    uy &= ~SIGN_BIT;
    if (is_nan_bits(ux) || is_nan_bits(uy) || ux >= 0x7ff0000000000000UL || uy == 0)
        return __builtin_nan(""); /* NaN argument, x infinite, or y zero */
    if (ux < uy)
        return x; /* |x| < |y|, also covers y infinite */
    if (ux == uy)
        return from_bits(sign);

    /* value = m * 2^(e - 1075). y is normalised to m in [2^52, 2^53). x need not be:
     * the division below only needs mx < 2 * my at each step, which a subnormal
     * x (below 2^52) already satisfies. */
    ex = (int)(ux >> 52);
    ey = (int)(uy >> 52);
    if (ex == 0) {
        mx = ux;
        ex = 1;
    } else {
        mx = (ux & FRAC_MASK) | IMPLICIT;
    }
    if (ey == 0) {
        my = uy;
        ey = 1;
        while (my < IMPLICIT) {
            my <<= 1;
            ey--;
        }
    } else {
        my = (uy & FRAC_MASK) | IMPLICIT;
    }

    for (; ex > ey; ex--) {
        if (mx >= my)
            mx -= my;
        mx <<= 1; /* mx < 2 * my < 2^54: no overflow */
    }
    if (mx >= my)
        mx -= my;
    if (mx == 0)
        return from_bits(sign);
    while (mx < IMPLICIT) {
        mx <<= 1;
        ex--;
    }
    if (ex >= 1)
        return from_bits(sign | ((unsigned long)ex << 52) | (mx & FRAC_MASK));
    /* Subnormal result: the shifted-out bits are zero, since the result is a
     * multiple of y's smallest unit. */
    return from_bits(sign | (mx >> (1 - ex)));
}

/* IEEE 754 requires a correctly rounded square root; SSE2 sqrtsd provides it. */
double sqrt(double x)
{
    double r;

    __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x));
    return r;
}

/* Signaling NaN: a NaN whose quiet bit (the top fraction bit) is clear. */
static int is_snan(double x)
{
    unsigned long u = bits_of(x);

    return is_nan_bits(u) && !(u & 0x0008000000000000UL);
}

/*
 * A quiet NaN argument is ignored if the other is a number; a signaling NaN gives a
 * quiet NaN (IEEE 754-2008 minNum/maxNum, adopted by C's TS 18661-1). -0 counts as
 * less than +0, the behaviour C17 F.10.9.2 calls ideal. x + y quiets the NaN.
 */
double fmin(double x, double y)
{
    if (is_snan(x) || is_snan(y))
        return x + y;
    if (isnan(x))
        return y;
    if (isnan(y))
        return x;
    if (x == y)
        return signbit(x) ? x : y;
    return x < y ? x : y;
}

double fmax(double x, double y)
{
    if (is_snan(x) || is_snan(y))
        return x + y;
    if (isnan(x))
        return y;
    if (isnan(y))
        return x;
    if (x == y)
        return signbit(x) ? y : x;
    return x > y ? x : y;
}
