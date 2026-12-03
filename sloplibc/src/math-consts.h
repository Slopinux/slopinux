#ifndef SLOP_MATH_CONSTS_H
#define SLOP_MATH_CONSTS_H

/*
 * Constant tables of the Stage 2 #8 maths functions (internal to sloplibc; D-018).
 * Defined in math-consts.c, which sloplibc/gen/gen-math-consts.py generates from the
 * mathematical definitions; see that script for how each value is derived.
 */

#include "xpair.h"

#define SLOP_EXP_N 64
#define SLOP_INV_FACT_MAX 20

extern const xpair slop_ln2;
extern const long double slop_ln2_n_c1;
extern const long double slop_ln2_n_c2;
extern const long double slop_ln2_n_c3;
extern const long double slop_n_ln2;
extern const xpair slop_exp2_tab[SLOP_EXP_N];
extern const xpair slop_inv_fact[SLOP_INV_FACT_MAX + 1];

#endif
