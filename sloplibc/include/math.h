#ifndef SLOP_MATH_H
#define SLOP_MATH_H

/*
 * Slopinux <math.h>: the "basic maths" of Stage 2, for double (D-016). Every function
 * here has one exact result and returns it (correctly rounded, which for these
 * functions means exact, except sqrt, which the hardware rounds correctly). Errors are
 * reported through the return value only (NaN for a domain error); errno is never
 * set, as math_errhandling allows. Transcendental functions (exp, log, pow, sin, ...)
 * and float/long double variants are not provided yet.
 */

#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling 0

/* Constants and classification map onto compiler builtins, which expand to inline
 * code with no runtime calls (the ELF audit would catch one). */
#define NAN (__builtin_nanf(""))
#define INFINITY (__builtin_inff())
#define HUGE_VAL (__builtin_huge_val())

#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4

#define fpclassify(x) \
    __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define isnormal(x) __builtin_isnormal(x)
#define signbit(x) __builtin_signbit(x)

double fabs(double x);
double copysign(double x, double y);
double floor(double x);
double ceil(double x);
double trunc(double x);
double round(double x);   /* halfway cases away from zero */
double fmod(double x, double y);
double sqrt(double x);
double fmin(double x, double y);
double fmax(double x, double y);

#endif
