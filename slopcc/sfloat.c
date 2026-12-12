/*
 * Floating constants converted to integer types, for the casts that C17 6.6p6 allows
 * in integer constant expressions (`(int)2.5`). slopcc's own code uses no floating
 * point (docs/slopcc/README.md §3): the constant's spelling is evaluated exactly with
 * integer arithmetic, as C requires: first the constant is rounded to its type
 * (float: 24-bit significand, double: 53, long double: the x87 64; round to nearest,
 * ties to even, the default mode of C17 F.8.4 that GCC uses for constants), then
 * the rounded value is truncated toward zero (6.3.1.4p1).
 *
 * Method. The spelling gives value = D * B^E (B = 10, or 2 for hexadecimal) with an
 * integer part q and a fraction f (a digit string, never converted to a number). With
 * b = bit length of q and p the significand width:
 *   b > p   the rounded value is an integer: q rounded to p significant bits, the
 *           fraction only breaking ties (any non-zero digit);
 *   b = p   the spacing is 1: q, or q + 1 if f > 1/2, or on f = 1/2 if q is odd;
 *   b < p   the spacing is 2^(b-p) < 1 and q + 1 has an even significand, so the
 *           result is q + 1 exactly when f >= 1 - 2^(b-p-1), else q.
 * 1 - 2^-t is a decimal fraction of t digits ((10^t - 5^t) / 10^t) and a binary one
 * of t ones, so f is compared digit by digit. A value of 10^40 or more is out of the
 * range of every integer type (and of float).
 *
 * Conversion to _Bool gives 1 unless the rounded value is zero; only constants below
 * half the smallest subnormal of their type can round to zero; constants that small
 * (below 10^-44 for float) are refused as not supported.
 */

#include <string.h>

#include "sema.h"

#define MAX_INT_DIGITS 40   /* 10^40 > 2^128 */
#define MAX_INT_BITS 130

/* A non-negative integer of up to 192 bits. */
struct big {
    uint64_t w[3];
};

static int big_mul_add(struct big *b, unsigned mul, unsigned add)
{
    uint64_t carry = add;
    int i;

    for (i = 0; i < 3; i++) {
        uint64_t lo = (b->w[i] & 0xffffffffu) * mul + (carry & 0xffffffffu);
        uint64_t hi = (b->w[i] >> 32) * mul + (lo >> 32) + (carry >> 32);

        b->w[i] = (lo & 0xffffffffu) | (hi << 32);
        carry = hi >> 32;
    }
    return carry != 0 ? -1 : 0;
}

static unsigned big_bitlen(const struct big *b)
{
    int i;

    for (i = 2; i >= 0; i--) {
        if (b->w[i] != 0) {
            unsigned n = 0;
            uint64_t v = b->w[i];

            while (v != 0) {
                n++;
                v >>= 1;
            }
            return (unsigned)i * 64 + n;
        }
    }
    return 0;
}

static int big_bit(const struct big *b, unsigned i)
{
    return i < 192 ? (int)((b->w[i / 64] >> (i % 64)) & 1u) : 0;
}

/* Clears bits below `n`; returns whether any was set. */
static int big_clear_low(struct big *b, unsigned n)
{
    int any = 0;
    unsigned i;

    for (i = 0; i < n && i < 192; i++) {
        uint64_t mask = (uint64_t)1 << (i % 64);

        if (b->w[i / 64] & mask) {
            any = 1;
            b->w[i / 64] &= ~mask;
        }
    }
    return any;
}

static void big_add_pow2(struct big *b, unsigned n)
{
    unsigned i = n / 64;
    uint64_t add = (uint64_t)1 << (n % 64);

    while (i < 3) {
        uint64_t old = b->w[i];

        b->w[i] += add;
        if (b->w[i] >= old)
            return;
        add = 1;
        i++;
    }
}

/* The parsed constant: digits (values 0-15) of the integer part and the fraction. */
struct fparts {
    const unsigned char *ip;  /* integer part digits, most significant first */
    size_t nip;
    const unsigned char *fp;  /* fraction digits after `fzeros` leading zeros */
    size_t nfp, fzeros;
    int binary;               /* the digits are bits */
    int zero;                 /* the value is zero */
};

static int digit_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Whether a fraction (after fzeros zeros) is >= the fraction `c` of `nc` digits. */
static int frac_ge(const struct fparts *f, const unsigned char *c, size_t nc)
{
    size_t i;

    for (i = 0; i < nc; i++) {
        unsigned d = 0;

        if (i >= f->fzeros && i - f->fzeros < f->nfp)
            d = f->fp[i - f->fzeros];
        if (d != c[i])
            return d > c[i];
    }
    return 1;
}

static int frac_nonzero(const struct fparts *f)
{
    size_t i;

    for (i = 0; i < f->nfp; i++) {
        if (f->fp[i] != 0)
            return 1;
    }
    return 0;
}

/* Compares the fraction with 1/2: -1, 0, 1. */
static int frac_cmp_half(const struct fparts *f)
{
    unsigned char half = f->binary ? 1 : 5;
    size_t i;

    if (f->fzeros != 0 || f->nfp == 0)
        return -1;
    if (f->fp[0] != half)
        return f->fp[0] > half ? 1 : -1;
    for (i = 1; i < f->nfp; i++) {
        if (f->fp[i] != 0)
            return 1;
    }
    return 0;
}

/* The digits of 1 - 2^-t in base 10 (t digits) or 2 (t ones), t <= 70. */
static size_t one_minus_pow2(int binary, unsigned t, unsigned char *out)
{
    unsigned char five[80];
    size_t n = 1, i;
    unsigned k;

    if (binary) {
        for (i = 0; i < t; i++)
            out[i] = 1;
        return t;
    }
    /* 5^t as decimal digits, least significant first */
    memset(five, 0, sizeof five);
    five[0] = 1;
    for (k = 0; k < t; k++) {
        unsigned carry = 0;

        for (i = 0; i < n; i++) {
            unsigned v = five[i] * 5u + carry;

            five[i] = (unsigned char)(v % 10u);
            carry = v / 10u;
        }
        if (carry != 0)
            five[n++] = (unsigned char)carry;
    }
    /* 10^t - 5^t, t digits, most significant first */
    {
        unsigned borrow = 0;

        for (i = 0; i < t; i++) {
            int d = 0 - (int)(i < n ? five[i] : 0) - (int)borrow;

            borrow = d < 0;
            if (d < 0)
                d += 10;
            out[t - 1 - i] = (unsigned char)d;
        }
    }
    return t;
}

/*
 * Splits the spelling into integer and fraction digits. Returns 0, or -1 if the
 * value is too large for any integer type (*f->zero set for zero).
 */
static int split(const char *text, size_t len, unsigned char *buf, struct fparts *f)
{
    size_t i = 0, n = 0, dot = (size_t)-1, first, k;
    int base = 10;
    long long exp = 0;
    unsigned char *digits = buf;

    memset(f, 0, sizeof *f);
    if (len >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        i = 2;
    }
    for (; i < len; i++) {
        int d;

        if (text[i] == '.') {
            dot = n;
            continue;
        }
        d = digit_value(text[i]);
        if (d < 0 || (base == 10 && d > 9))
            break;
        digits[n++] = (unsigned char)d;
    }
    if (dot == (size_t)-1)
        dot = n;
    if (i < len && (text[i] == 'e' || text[i] == 'E' || text[i] == 'p' || text[i] == 'P')) {
        int negative = 0;

        i++;
        if (i < len && (text[i] == '+' || text[i] == '-'))
            negative = text[i++] == '-';
        for (; i < len && text[i] >= '0' && text[i] <= '9'; i++) {
            if (exp < 1000000000LL)
                exp = exp * 10 + (text[i] - '0');
        }
        if (negative)
            exp = -exp;
    }
    if (base == 16) {
        /* hexadecimal digits to bits; the exponent is binary */
        unsigned char *bits = buf + n;
        size_t j;

        for (j = 0; j < n; j++) {
            for (k = 0; k < 4; k++)
                bits[j * 4 + k] = (unsigned char)((digits[j] >> (3 - k)) & 1u);
        }
        digits = bits;
        dot *= 4;
        n *= 4;
        f->binary = 1;
    }
    /* the point moves by the exponent */
    first = 0;
    while (first < n && digits[first] == 0)
        first++;
    if (first == n) {
        f->zero = 1;
        return 0;
    }
    {
        long long point = (long long)dot + exp; /* position of the point in digits[] */

        if (point - (long long)first > (f->binary ? MAX_INT_BITS : MAX_INT_DIGITS))
            return -1;
        if (point <= (long long)first) {
            f->ip = NULL;
            f->nip = 0;
            f->fp = digits + first;
            f->nfp = n - first;
            f->fzeros = (size_t)((long long)first - point);
        } else if (point >= (long long)n) {
            /* integer: the digits followed by point - n zeros */
            size_t zeros = (size_t)(point - (long long)n);

            memset(digits + n, 0, zeros);
            f->ip = digits + first;
            f->nip = n + zeros - first;
        } else {
            f->ip = digits + first;
            f->nip = (size_t)point - first;
            f->fp = digits + point;
            f->nfp = n - (size_t)point;
        }
    }
    return 0;
}

static unsigned significand_bits(int fkind)
{
    return fkind == TY_FLOAT ? 24 : fkind == TY_DOUBLE ? 53 : 64;
}

/*
 * The floating constant `text` (of type fkind) converted to the integer type ikind.
 * Returns 0 with *r, CE_FLOAT_RANGE if the value is out of the integer type's range
 * (C17 6.3.1.4p1 makes that undefined), or -1 for a conversion to _Bool of a value
 * below 10^-37 (not supported).
 */
int float_const_to_int(struct sema *s, const char *text, size_t len, int fkind, int ikind,
                       struct cint *r)
{
    unsigned char *buf;
    struct fparts f;
    struct big q;
    unsigned p = significand_bits(fkind), b, width;
    size_t i;

    *r = ci_u64(0);
    if (len > ((size_t)-1 - MAX_INT_BITS - 8) / 5)
        return CE_FLOAT_RANGE;
    buf = salloc(s, len * 5 + MAX_INT_BITS + 8); /* digits, bits, appended zeros */
    if (buf == NULL)
        return CE_FLOAT_RANGE;
    if (split(text, len, buf, &f) < 0) {
        /* too large for any integer type, so not zero: 1 for _Bool (6.3.1.2p1) */
        if (ikind != TY_BOOL)
            return CE_FLOAT_RANGE;
        *r = ci_u64(1);
        return 0;
    }
    if (f.zero)
        return 0;
    if (ikind == TY_BOOL) {
        /* Non-zero unless it rounds to zero, which needs a value below half the
         * smallest subnormal (2^-150, 2^-1075, 2^-16446): such constants are refused
         * (the fraction starts with fzeros zero digits, so it is at least
         * B^-(fzeros+1)). */
        size_t limit = f.binary ? (fkind == TY_FLOAT ? 149 : fkind == TY_DOUBLE ? 1074 : 16445)
                                : (fkind == TY_FLOAT ? 45 : fkind == TY_DOUBLE ? 323 : 4950);

        if (f.nip == 0 && f.fzeros >= limit)
            return -1;
        *r = ci_u64(1);
        return 0;
    }
    memset(&q, 0, sizeof q);
    for (i = 0; i < f.nip; i++) {
        if (big_mul_add(&q, f.binary ? 2u : 10u, f.ip[i]) < 0)
            return CE_FLOAT_RANGE;
    }
    b = big_bitlen(&q);
    if (b > p) {
        unsigned drop = b - p;
        int half_bit = big_bit(&q, drop - 1), lsb = big_bit(&q, drop);
        int below;

        /* bits below the half bit, and the fraction, decide ties */
        {
            struct big low = q;
            unsigned j;

            for (j = drop - 1; j < 192; j++)
                low.w[j / 64] &= ~((uint64_t)1 << (j % 64));
            below = big_bitlen(&low) != 0 || frac_nonzero(&f);
        }
        (void)big_clear_low(&q, drop);
        if (half_bit && (below || lsb))
            big_add_pow2(&q, drop);
    } else if (b == p) {
        int c = frac_cmp_half(&f);

        if (c > 0 || (c == 0 && big_bit(&q, 0)))
            big_add_pow2(&q, 0);
    } else {
        unsigned char c[80];
        unsigned t = p - b + 1;
        size_t nc = one_minus_pow2(f.binary, t, c);

        if (f.nfp != 0 && frac_ge(&f, c, nc))
            big_add_pow2(&q, 0);
    }
    width = kind_width(ikind);
    if (q.w[2] != 0 || big_bitlen(&q) > (is_signed_kind(ikind) ? width - 1 : width))
        return CE_FLOAT_RANGE;
    r->lo = q.w[0];
    r->hi = q.w[1];
    return 0;
}
