#ifndef SLOP_MATH_CORE_H
#define SLOP_MATH_CORE_H

/*
 * Shared cores of the Stage 2 #8 maths functions (internal to sloplibc; D-018).
 * All work in extended pairs (xpair.h); the public float/double/long double functions
 * round their results.
 */

#include "xpair.h"

/* e^r - 1 for a pair |r| <= 0.0055 (the exp reduction interval), to about 2^-126
 * relative. */
xpair slop_expm1_series(xpair r);

/* e^x = result * 2^*m for |x| <= 11500, result in about [0.99, 2.02). */
xpair slop_exp_reduced(long double x, int *m);

/* The same for a pair argument z = z.hi + z.lo, |z.hi| <= 11500. */
xpair slop_exp_reduced_pair(xpair z, int *m);

/* log(x) as a pair, for finite x > 0 (subnormals included), to about 2^-114
 * absolute. */
xpair slop_log_pair(long double x);

/* (v.hi + v.lo) * 2^m rounded once to long double, for v.hi > 0 or < 0 with
 * |v.hi| in [2^-4, 2^4] and m in [-17000, 17000]: overflow gives infinity, the
 * subnormal range is rounded with lo taken into account. */
long double slop_ld_scale_round(xpair v, int m);

/* Nearest integer of |v| < 2^62 (halfway cases away from zero). */
long slop_ld_nearest(long double v);

#endif
