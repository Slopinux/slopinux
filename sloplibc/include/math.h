#ifndef SLOP_MATH_H
#define SLOP_MATH_H

/*
 * Slopinux <math.h>: the "basic maths" of Stage 2, for double (D-016). Every function
 * here has one exact result and returns it (correctly rounded, which for these
 * functions means exact, except sqrt, which the hardware rounds correctly). Errors are
 * reported through the return value only (NaN for a domain error); errno is never
 * set, as math_errhandling allows.
 *
 * Stage 2 #8 (D-018) adds the exact helpers below and, in progress, the transcendental
 * functions in double, float and long double with errors below 1 ulp. Only the
 * functions declared here exist; the D-016 basics have no float/long double variants.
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

/* Exact helpers in all three types (D-018). FLT_RADIX is 2, so ldexp == scalbn. */
double frexp(double x, int *exp);
float frexpf(float x, int *exp);
long double frexpl(long double x, int *exp);
double ldexp(double x, int n);
float ldexpf(float x, int n);
long double ldexpl(long double x, int n);
double scalbn(double x, int n);
float scalbnf(float x, int n);
long double scalbnl(long double x, int n);
double modf(double x, double *iptr);
float modff(float x, float *iptr);
long double modfl(long double x, long double *iptr);

/* Exponentials, error below 1 ulp (D-018). */
double exp(double x);
float expf(float x);
long double expl(long double x);
double exp2(double x);
float exp2f(float x);
long double exp2l(long double x);
double expm1(double x);
float expm1f(float x);
long double expm1l(long double x);

/* Logarithms, error below 1 ulp (D-018). */
double log(double x);
float logf(float x);
long double logl(long double x);
double log2(double x);
float log2f(float x);
long double log2l(long double x);
double log10(double x);
float log10f(float x);
long double log10l(long double x);
double log1p(double x);
float log1pf(float x);
long double log1pl(long double x);

/* Power, error below 1 ulp (D-018). */
double pow(double x, double y);
float powf(float x, float y);
long double powl(long double x, long double y);

/* Trigonometric functions, error below 1 ulp for every argument (D-018). */
double sin(double x);
float sinf(float x);
long double sinl(long double x);
double cos(double x);
float cosf(float x);
long double cosl(long double x);
double tan(double x);
float tanf(float x);
long double tanl(long double x);

/* Inverse trigonometric functions, error below 1 ulp (D-018). */
double asin(double x);
float asinf(float x);
long double asinl(long double x);
double acos(double x);
float acosf(float x);
long double acosl(long double x);
double atan(double x);
float atanf(float x);
long double atanl(long double x);
double atan2(double y, double x);
float atan2f(float y, float x);
long double atan2l(long double y, long double x);

/* Hyperbolic functions, error below 1 ulp (D-018). */
double sinh(double x);
float sinhf(float x);
long double sinhl(long double x);
double cosh(double x);
float coshf(float x);
long double coshl(long double x);
double tanh(double x);
float tanhf(float x);
long double tanhl(long double x);

/* hypot and cbrt, error below 1 ulp (D-018). */
double hypot(double x, double y);
float hypotf(float x, float y);
long double hypotl(long double x, long double y);
double cbrt(double x);
float cbrtf(float x);
long double cbrtl(long double x);

#endif
