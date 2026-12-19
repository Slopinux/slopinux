/*
 * Unsigned integers of any size (sbig.h): schoolbook operations on 32-bit words with
 * 64-bit intermediate products, which are defined for every operand, so nothing here
 * is undefined behaviour in slopcc.
 */

#include <string.h>

#include "sbig.h"

/* The memory of one floating computation: far more than the largest one needs
 * (about 2,500 words per number, see sfval.c). */
#define BIG_ARENA ((size_t)64 * 1024 * 1024)

void big_init(struct bigctx *c)
{
    cc_arena_init(&c->arena, BIG_ARENA);
    c->failed = 0;
}

void big_done(struct bigctx *c)
{
    cc_arena_release(&c->arena);
}

void big_new(struct bigctx *c, struct big *b, size_t bits)
{
    size_t words = bits / 32 + 2;

    b->c = c;
    b->n = 0;
    b->cap = 0;
    b->w = NULL;
    if (words > BIG_ARENA / sizeof *b->w) {
        c->failed = 1;
        return;
    }
    b->w = cc_arena_alloc(&c->arena, words * sizeof *b->w);
    if (b->w == NULL) {
        c->failed = 1;
        return;
    }
    b->cap = words;
}

/* Whether b can hold `words` words; marks the context failed if not. */
static int room(struct big *b, size_t words)
{
    if (words <= b->cap)
        return 1;
    b->c->failed = 1;
    return 0;
}

static void trim(struct big *b)
{
    while (b->n != 0 && b->w[b->n - 1] == 0)
        b->n--;
}

void big_set_u64(struct big *b, uint64_t v)
{
    b->n = 0;
    if (v == 0 || !room(b, 2))
        return;
    b->w[0] = (uint32_t)v;
    b->w[1] = (uint32_t)(v >> 32);
    b->n = 2;
    trim(b);
}

void big_copy(struct big *dst, const struct big *src)
{
    dst->n = 0;
    if (!room(dst, src->n))
        return;
    if (src->n != 0)
        memcpy(dst->w, src->w, src->n * sizeof *src->w);
    dst->n = src->n;
}

void big_mul_add(struct big *b, uint32_t m, uint32_t a)
{
    uint64_t carry = a;
    size_t i;

    for (i = 0; i < b->n; i++) {
        uint64_t t = (uint64_t)b->w[i] * m + carry;

        b->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    if (carry != 0) {
        if (!room(b, b->n + 1))
            return;
        b->w[b->n++] = (uint32_t)carry;
    }
}

void big_mul_pow5(struct big *b, uint64_t k)
{
    static const uint32_t pow5[14] = { 1, 5, 25, 125, 625, 3125, 15625, 78125, 390625,
                                       1953125, 9765625, 48828125, 244140625, 1220703125 };

    while (k >= 13 && !b->c->failed) {
        big_mul_add(b, pow5[13], 0);
        k -= 13;
    }
    if (k != 0)
        big_mul_add(b, pow5[k], 0);
}

void big_shl(struct big *b, uint64_t bits)
{
    uint64_t words = bits / 32;
    unsigned r = (unsigned)(bits % 32);
    size_t i;

    if (b->n == 0)
        return;
    if (words > b->cap || !room(b, b->n + (size_t)words + 1)) {
        b->c->failed = 1;
        return;
    }
    b->w[b->n + (size_t)words] = 0;
    for (i = b->n; i-- > 0;) {
        uint32_t v = b->w[i];

        if (r != 0) {
            b->w[i + (size_t)words + 1] |= v >> (32 - r);
            b->w[i + (size_t)words] = v << r;
        } else {
            b->w[i + (size_t)words] = v;
        }
    }
    for (i = 0; i < (size_t)words; i++)
        b->w[i] = 0;
    b->n += (size_t)words + 1;
    trim(b);
}

void big_shr1(struct big *b)
{
    size_t i;

    for (i = 0; i < b->n; i++) {
        uint32_t next = i + 1 < b->n ? b->w[i + 1] : 0;

        b->w[i] = (b->w[i] >> 1) | (next << 31);
    }
    trim(b);
}

int big_cmp(const struct big *a, const struct big *b)
{
    size_t i;

    if (a->n != b->n)
        return a->n < b->n ? -1 : 1;
    for (i = a->n; i-- > 0;) {
        if (a->w[i] != b->w[i])
            return a->w[i] < b->w[i] ? -1 : 1;
    }
    return 0;
}

void big_add(struct big *a, const struct big *b)
{
    size_t n = a->n > b->n ? a->n : b->n, i;
    uint64_t carry = 0;

    if (!room(a, n + 1))
        return;
    for (i = 0; i < n; i++) {
        uint64_t t = (uint64_t)(i < a->n ? a->w[i] : 0) + (i < b->n ? b->w[i] : 0) + carry;

        a->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    a->w[n] = (uint32_t)carry;
    a->n = n + 1;
    trim(a);
}

void big_sub(struct big *a, const struct big *b)
{
    uint32_t borrow = 0;
    size_t i;

    for (i = 0; i < a->n; i++) {
        uint64_t sub = (uint64_t)(i < b->n ? b->w[i] : 0) + borrow;

        borrow = a->w[i] < sub;
        a->w[i] = (uint32_t)((uint64_t)a->w[i] - sub);
    }
    trim(a);
}

uint64_t big_bitlen(const struct big *b)
{
    uint32_t top;
    unsigned bits = 0;

    if (b->n == 0)
        return 0;
    top = b->w[b->n - 1];
    while (top != 0) {
        bits++;
        top >>= 1;
    }
    return (uint64_t)(b->n - 1) * 32 + bits;
}

uint64_t big_divq(struct big *n, const struct big *d)
{
    struct big t;
    uint64_t q = 0;
    int i;

    big_new(n->c, &t, (size_t)big_bitlen(d) + 64);
    big_copy(&t, d);
    big_shl(&t, 63);
    for (i = 63; i >= 0 && !n->c->failed; i--) {
        if (big_cmp(n, &t) >= 0) {
            big_sub(n, &t);
            q |= (uint64_t)1 << i;
        }
        big_shr1(&t);
    }
    return q;
}
