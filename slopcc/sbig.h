#ifndef SLOPCC_SBIG_H
#define SLOPCC_SBIG_H

/*
 * Unsigned integers of any size, for the exact floating-point arithmetic of constant
 * evaluation (sfval.c, docs/slopcc/README.md §13). slopcc's own code uses no floating
 * point (D-095), so a floating constant or operation is computed exactly as a ratio of
 * such integers times a power of two and rounded once.
 *
 * A value is little-endian 32-bit words; `n` words are used (n == 0 is zero, else
 * w[n - 1] != 0); `cap` words are allocated. Every number of one computation comes
 * from the arena of its context, which is released when the computation ends, so the
 * memory used is bounded by the largest computation, not by the program. An operation
 * whose result would not fit its capacity sets the context's `failed` flag and leaves
 * the value unspecified; callers size their numbers so that it does not happen and
 * check the flag at the end (an internal error if it is set).
 */

#include <stddef.h>
#include <stdint.h>

#include "arena.h"

struct bigctx {
    struct cc_arena arena;
    int failed;
};

struct big {
    uint32_t *w;
    size_t n, cap;
    struct bigctx *c;
};

void big_init(struct bigctx *c);
void big_done(struct bigctx *c);
/* Zero, with room for `bits` bits. */
void big_new(struct bigctx *c, struct big *b, size_t bits);
void big_set_u64(struct big *b, uint64_t v);
void big_copy(struct big *dst, const struct big *src);
/* b = b * m + a */
void big_mul_add(struct big *b, uint32_t m, uint32_t a);
/* b = b * 5^k */
void big_mul_pow5(struct big *b, uint64_t k);
/* b = b * 2^bits */
void big_shl(struct big *b, uint64_t bits);
/* b = b / 2 (rounded down) */
void big_shr1(struct big *b);
int big_cmp(const struct big *a, const struct big *b);
/* a = a + b */
void big_add(struct big *a, const struct big *b);
/* a = a - b, for a >= b */
void big_sub(struct big *a, const struct big *b);
uint64_t big_bitlen(const struct big *b);
/* The quotient n / d, which must be below 2^64; n becomes the remainder. */
uint64_t big_divq(struct big *n, const struct big *d);

#endif
