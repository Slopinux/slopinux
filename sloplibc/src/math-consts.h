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
#define SLOP_LOG_J_MIN 45
#define SLOP_LOG_J_MAX 91
#define SLOP_INV_ODD_MAX 15
#define SLOP_TRIG_J_MAX 50
#define SLOP_TWO_OVER_PI_WORDS 272
#define SLOP_ATAN_J_MAX 64

extern const xpair slop_ln2;
extern const long double slop_ln2_n_c1;
extern const long double slop_ln2_n_c2;
extern const long double slop_ln2_n_c3;
extern const long double slop_n_ln2;
extern const xpair slop_exp2_tab[SLOP_EXP_N];
extern const xpair slop_inv_fact[SLOP_INV_FACT_MAX + 1];
extern const xpair slop_inv_ln2;
extern const xpair slop_inv_ln10;
extern const xpair slop_log10_2;
extern const xpair slop_log_tab[SLOP_LOG_J_MAX - SLOP_LOG_J_MIN + 1];
extern const xpair slop_inv_odd[SLOP_INV_ODD_MAX + 1];
extern const xpair slop_pi_2;
extern const unsigned long slop_two_over_pi[SLOP_TWO_OVER_PI_WORDS];
extern const xpair slop_sin_tab[SLOP_TRIG_J_MAX + 1];
extern const xpair slop_cos_tab[SLOP_TRIG_J_MAX + 1];
extern const xpair slop_pi;
extern const xpair slop_atan_tab[SLOP_ATAN_J_MAX + 1];

#endif
