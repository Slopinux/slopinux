/*
 * 128-bit integer arithmetic for constant evaluation (docs/slopcc/README.md §9, D-113).
 *
 * The values of the input program's integer constant expressions are computed here,
 * in the width and signedness of their type (8 to 128 bits), with results defined by
 * C17 for every operand: unsigned arithmetic wraps; signed overflow, division by zero,
 * a shift count out of range and a left shift of a negative value are reported as
 * CE_* codes, never performed. slopcc itself only uses uint64_t operations, which are
 * defined for all operands, so nothing here is undefined behaviour in slopcc.
 *
 * A value is 128 bits of two's complement; a value of a narrower type is kept
 * sign-extended (signed types) or zero-extended (unsigned types) to 128 bits.
 */

#include "sema.h"
#include "pp.h"

struct cint ci_u64(uint64_t v)
{
    struct cint r;

    r.lo = v;
    r.hi = 0;
    return r;
}

struct cint ci_i64(int64_t v)
{
    struct cint r;

    r.lo = (uint64_t)v;
    r.hi = v < 0 ? ~(uint64_t)0 : 0;
    return r;
}

/* v as int64_t; v must be representable (no implementation-defined conversion). */
int64_t ci_to_i64(struct cint v)
{
    if (ci_neg_p(v))
        return -(int64_t)(~v.lo & 0x7fffffffffffffffu) - 1;
    return (int64_t)(v.lo & 0x7fffffffffffffffu);
}

int ci_neg_p(struct cint v)
{
    return (int)(v.hi >> 63);
}

int ci_zero_p(struct cint v)
{
    return v.lo == 0 && v.hi == 0;
}

int ci_eq(struct cint a, struct cint b)
{
    return a.lo == b.lo && a.hi == b.hi;
}

static struct cint add(struct cint a, struct cint b)
{
    struct cint r;

    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo ? 1u : 0u);
    return r;
}

static struct cint neg(struct cint a)
{
    struct cint r;

    r.lo = ~a.lo;
    r.hi = ~a.hi;
    return add(r, ci_u64(1));
}

static struct cint sub(struct cint a, struct cint b)
{
    return add(a, neg(b));
}

static int ucmp(struct cint a, struct cint b)
{
    if (a.hi != b.hi)
        return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo)
        return a.lo < b.lo ? -1 : 1;
    return 0;
}

int ci_cmp(struct cint a, struct cint b, int is_signed)
{
    if (is_signed && ci_neg_p(a) != ci_neg_p(b))
        return ci_neg_p(a) ? -1 : 1;
    return ucmp(a, b);
}

static struct cint shl(struct cint v, unsigned n)
{
    struct cint r;

    if (n == 0)
        return v;
    if (n >= 128)
        return ci_u64(0);
    if (n >= 64) {
        r.hi = v.lo << (n - 64);
        r.lo = 0;
    } else {
        r.hi = (v.hi << n) | (v.lo >> (64 - n));
        r.lo = v.lo << n;
    }
    return r;
}

static struct cint lshr(struct cint v, unsigned n)
{
    struct cint r;

    if (n == 0)
        return v;
    if (n >= 128)
        return ci_u64(0);
    if (n >= 64) {
        r.lo = v.hi >> (n - 64);
        r.hi = 0;
    } else {
        r.lo = (v.lo >> n) | (v.hi << (64 - n));
        r.hi = v.hi >> n;
    }
    return r;
}

/* Arithmetic shift right of a 128-bit two's complement value. */
static struct cint ashr(struct cint v, unsigned n)
{
    struct cint r;

    if (!ci_neg_p(v))
        return lshr(v, n);
    /* ~(~v >> n) for negative v */
    r.lo = ~v.lo;
    r.hi = ~v.hi;
    r = lshr(r, n);
    r.lo = ~r.lo;
    r.hi = ~r.hi;
    return r;
}

/* Number of significant bits of an unsigned 128-bit value. */
static unsigned bitlen(struct cint v)
{
    unsigned n = 0;
    uint64_t w = v.hi != 0 ? v.hi : v.lo;

    while (w != 0) {
        n++;
        w >>= 1;
    }
    return v.hi != 0 ? n + 64 : n;
}

struct cint ci_wrap(struct cint v, unsigned width, int is_signed)
{
    struct cint r = v;

    if (width >= 128)
        return v;
    if (width == 64) {
        r.hi = is_signed && (r.lo >> 63) != 0 ? ~(uint64_t)0 : 0;
        return r;
    }
    if (width > 64) {
        uint64_t mask = ((uint64_t)1 << (width - 64)) - 1;

        r.hi &= mask;
        if (is_signed && ((r.hi >> (width - 65)) & 1u) != 0)
            r.hi |= ~mask;
        return r;
    }
    {
        uint64_t mask = ((uint64_t)1 << width) - 1;

        r.lo &= mask;
        r.hi = 0;
        if (is_signed && ((r.lo >> (width - 1)) & 1u) != 0) {
            r.lo |= ~mask;
            r.hi = ~(uint64_t)0;
        }
    }
    return r;
}

/*
 * Whether value v (of a signed type if src_signed, else of an unsigned one) is
 * representable in an integer type of `width` bits and signedness `is_signed`.
 */
int ci_fits_value(struct cint v, int src_signed, unsigned width, int is_signed)
{
    if (!src_signed || !ci_neg_p(v))
        return bitlen(v) <= (is_signed ? width - 1 : width);
    if (!is_signed)
        return 0;
    {
        struct cint c;

        c.lo = ~v.lo;
        c.hi = ~v.hi;
        return bitlen(c) <= width - 1;
    }
}

/* Whether v, a value of a signed type, is representable in the given type. */
int ci_fits(struct cint v, unsigned width, int is_signed)
{
    return ci_fits_value(v, 1, width, is_signed);
}

/* 64 x 64 -> 128 unsigned. */
static struct cint mul64(uint64_t a, uint64_t b)
{
    uint64_t a0 = a & 0xffffffffu, a1 = a >> 32, b0 = b & 0xffffffffu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
    struct cint r;

    r.lo = (p00 & 0xffffffffu) | (mid << 32);
    r.hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return r;
}

/* 128 x 128 -> 256 unsigned; *high gets the upper 128 bits. */
static struct cint mul128(struct cint a, struct cint b, struct cint *high)
{
    struct cint ll = mul64(a.lo, b.lo), lh = mul64(a.lo, b.hi), hl = mul64(a.hi, b.lo);
    struct cint hh = mul64(a.hi, b.hi), r, mid;
    uint64_t carry;

    /* mid = ll.hi + lh.lo + hl.lo, up to 66 bits */
    mid.lo = ll.hi + lh.lo;
    carry = mid.lo < ll.hi ? 1u : 0u;
    mid.lo += hl.lo;
    carry += mid.lo < hl.lo ? 1u : 0u;
    r.lo = ll.lo;
    r.hi = mid.lo;
    *high = add(hh, ci_u64(lh.hi));
    *high = add(*high, ci_u64(hl.hi));
    *high = add(*high, ci_u64(carry));
    return r;
}

/* Unsigned 128-bit division; b != 0. */
static void udivmod(struct cint a, struct cint b, struct cint *q, struct cint *r)
{
    struct cint quot = ci_u64(0), rem = ci_u64(0);
    int i;

    if (a.hi == 0 && b.hi == 0) {
        *q = ci_u64(a.lo / b.lo);
        *r = ci_u64(a.lo % b.lo);
        return;
    }
    for (i = 127; i >= 0; i--) {
        rem = shl(rem, 1);
        rem.lo |= (i >= 64 ? a.hi >> (i - 64) : a.lo >> i) & 1u;
        if (ucmp(rem, b) >= 0) {
            rem = sub(rem, b);
            if (i >= 64)
                quot.hi |= (uint64_t)1 << (i - 64);
            else
                quot.lo |= (uint64_t)1 << i;
        }
    }
    *q = quot;
    *r = rem;
}

static struct cint magnitude(struct cint v)
{
    return ci_neg_p(v) ? neg(v) : v;
}

/*
 * a OP b in a type of `width` bits and signedness `is_signed`; a and b are values of
 * that type. OP is P_PLUS, P_MINUS, P_STAR, P_SLASH, P_PERCENT, P_AMP, P_PIPE or
 * P_CARET. Returns CE_NONE with *r, or CE_OVERFLOW (signed result not representable,
 * also INT_MIN % -1, C17 6.5.5p6) or CE_DIVZERO.
 */
int ci_binary(int op, struct cint a, struct cint b, unsigned width, int is_signed,
              struct cint *r)
{
    struct cint v, high;

    switch (op) {
    case P_AMP:
        v.lo = a.lo & b.lo;
        v.hi = a.hi & b.hi;
        break;
    case P_PIPE:
        v.lo = a.lo | b.lo;
        v.hi = a.hi | b.hi;
        break;
    case P_CARET:
        v.lo = a.lo ^ b.lo;
        v.hi = a.hi ^ b.hi;
        break;
    case P_PLUS: case P_MINUS:
        v = op == P_PLUS ? add(a, b) : sub(a, b);
        if (is_signed) {
            if (width >= 128) {
                int sa = ci_neg_p(a), sb = ci_neg_p(b) ^ (op == P_MINUS), sr = ci_neg_p(v);

                if (sa == sb && sr != sa)
                    return CE_OVERFLOW;
            } else if (!ci_fits(v, width, 1)) {
                return CE_OVERFLOW;
            }
        }
        break;
    case P_STAR:
        if (!is_signed) {
            v = mul128(a, b, &high);
            break;
        }
        {
            int negative = ci_neg_p(a) != ci_neg_p(b);
            struct cint m = mul128(magnitude(a), magnitude(b), &high);
            unsigned limit = width - 1; /* magnitude < 2^limit, or == 2^limit if negative */

            if (!ci_zero_p(high))
                return CE_OVERFLOW;
            if (bitlen(m) > limit) {
                struct cint lim = shl(ci_u64(1), limit);

                if (!(negative && ci_eq(m, lim)))
                    return CE_OVERFLOW;
            }
            v = negative ? neg(m) : m;
        }
        break;
    case P_SLASH: case P_PERCENT:
        if (ci_zero_p(b))
            return CE_DIVZERO;
        if (!is_signed) {
            struct cint q, rem;

            udivmod(a, b, &q, &rem);
            v = op == P_SLASH ? q : rem;
            break;
        }
        {
            struct cint q, rem;

            udivmod(magnitude(a), magnitude(b), &q, &rem);
            if (ci_neg_p(a) != ci_neg_p(b))
                q = neg(q);
            if (ci_neg_p(a))
                rem = neg(rem);
            /* the quotient must be representable for both / and % (6.5.5p6) */
            if (ci_neg_p(a) && ci_neg_p(b) ? !ci_fits_value(q, 0, width, 1)
                                          : !ci_fits(q, width, 1))
                return CE_OVERFLOW;
            v = op == P_SLASH ? q : rem;
        }
        break;
    default:
        return CE_OVERFLOW;
    }
    *r = ci_wrap(v, width, is_signed);
    return CE_NONE;
}

/*
 * a << count or a >> count (op P_SHL or P_SHR); a has the promoted left type of
 * `width` bits and signedness `is_signed`, count is a value of a type of signedness
 * count_signed. Returns CE_NONE, CE_SHIFT (count negative or not less than the width,
 * C17 6.5.7p3), CE_NEGSHIFT (left shift of a negative value) or CE_OVERFLOW (the left
 * shift of a signed value is not representable, 6.5.7p4).
 */
int ci_shift(int op, struct cint a, struct cint count, int count_signed, unsigned width,
             int is_signed, struct cint *r)
{
    unsigned n;

    if ((count_signed && ci_neg_p(count)) || count.hi != 0 || count.lo >= width)
        return CE_SHIFT;
    n = (unsigned)count.lo;
    if (op == P_SHR) {
        *r = is_signed ? ashr(a, n) : lshr(a, n);
        return CE_NONE;
    }
    if (is_signed) {
        if (ci_neg_p(a))
            return CE_NEGSHIFT;
        if (!ci_zero_p(a) && bitlen(a) + n > width - 1)
            return CE_OVERFLOW;
    }
    *r = ci_wrap(shl(a, n), width, is_signed);
    return CE_NONE;
}

/* Decimal text of v; 0 on success. */
int ci_to_text(struct cint v, int is_signed, char *buf, size_t size)
{
    char tmp[48];
    size_t n = 0, i = 0;
    int negative = is_signed && ci_neg_p(v);
    struct cint m = negative ? neg(v) : v;

    do {
        struct cint q, rem;

        udivmod(m, ci_u64(10), &q, &rem);
        tmp[n++] = (char)('0' + rem.lo);
        m = q;
    } while (!ci_zero_p(m) && n < sizeof tmp);
    if (n + 2 > size)
        return -1;
    if (negative)
        buf[i++] = '-';
    while (n != 0)
        buf[i++] = tmp[--n];
    buf[i] = '\0';
    return 0;
}
