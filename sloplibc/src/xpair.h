#ifndef SLOP_XPAIR_H
#define SLOP_XPAIR_H

/*
 * Extended pairs (internal to sloplibc; D-018): a value is the unevaluated sum
 * hi + lo of two x87 long doubles with |lo| <= ulp(hi)/2, about 128 significant bits.
 * The transcendental cores compute in this format so that the long double result, and
 * the double and float results derived from it, have errors far below 1 ulp.
 *
 * Requirements: the x87 control word selects 64-bit precision and round-to-nearest
 * (Linux's initial state; libc-test checks it), and the compiler neither contracts nor
 * reassociates long double expressions (-std=c17 without -ffast-math; the x87 has no
 * FMA). Operands must stay well inside the exponent range: Veltkamp splitting
 * multiplies by 2^32 + 1, so |a| must be below 2^16350; the cores only use reduced
 * arguments.
 *
 * Algorithms: TwoSum (Knuth, TAOCP vol. 2, 4.2.2, Theorem B), Fast2Sum (Dekker 1971,
 * valid when |a| >= |b| or a == 0), Veltkamp splitting and Dekker's exact product.
 */

typedef struct {
    long double hi;
    long double lo;
} xpair;

/* a + b = s + err exactly, for any a, b. */
static inline xpair xp_two_sum(long double a, long double b)
{
    xpair r;
    long double bb;

    r.hi = a + b;
    bb = r.hi - a;
    r.lo = (a - (r.hi - bb)) + (b - bb);
    return r;
}

/* a + b = s + err exactly, when |a| >= |b| (or a is zero). */
static inline xpair xp_fast_two_sum(long double a, long double b)
{
    xpair r;

    r.hi = a + b;
    r.lo = b - (r.hi - a);
    return r;
}

/* a = hi + lo, each with at most 32 significant bits. */
static inline void xp_split(long double a, long double *hi, long double *lo)
{
    long double c = 4294967297.0L * a; /* 2^32 + 1 */

    *hi = c - (c - a);
    *lo = a - *hi;
}

/* a * b = p + err exactly (no overflow or underflow assumed). */
static inline xpair xp_two_prod(long double a, long double b)
{
    xpair r;
    long double ah, al, bh, bl;

    r.hi = a * b;
    xp_split(a, &ah, &al);
    xp_split(b, &bh, &bl);
    r.lo = ((ah * bh - r.hi) + ah * bl + al * bh) + al * bl;
    return r;
}

static inline xpair xp_from(long double a)
{
    xpair r;

    r.hi = a;
    r.lo = 0.0L;
    return r;
}

static inline xpair xp_add(xpair a, xpair b)
{
    xpair s = xp_two_sum(a.hi, b.hi);
    xpair t = xp_two_sum(a.lo, b.lo);

    s.lo += t.hi;
    s = xp_fast_two_sum(s.hi, s.lo);
    s.lo += t.lo;
    return xp_fast_two_sum(s.hi, s.lo);
}

static inline xpair xp_neg(xpair a)
{
    a.hi = -a.hi;
    a.lo = -a.lo;
    return a;
}

static inline xpair xp_sub(xpair a, xpair b)
{
    return xp_add(a, xp_neg(b));
}

static inline xpair xp_mul(xpair a, xpair b)
{
    xpair p = xp_two_prod(a.hi, b.hi);

    p.lo += a.hi * b.lo + a.lo * b.hi;
    return xp_fast_two_sum(p.hi, p.lo);
}

static inline xpair xp_mul_ld(xpair a, long double b)
{
    xpair p = xp_two_prod(a.hi, b);

    p.lo += a.lo * b;
    return xp_fast_two_sum(p.hi, p.lo);
}

/* a / b by long division: three partial quotients, each correcting the remainder. */
static inline xpair xp_div(xpair a, xpair b)
{
    long double q1 = a.hi / b.hi;
    xpair r = xp_sub(a, xp_mul_ld(b, q1));
    long double q2 = r.hi / b.hi;
    long double q3;
    xpair q;

    r = xp_sub(r, xp_mul_ld(b, q2));
    q3 = r.hi / b.hi;
    q = xp_fast_two_sum(q1, q2);
    return xp_add(q, xp_from(q3));
}

/* Correctly rounded x87 square root (fsqrt; no libm, no errno path). */
static inline long double xp_ld_sqrt(long double x)
{
    long double r;

    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

/* sqrt(a) for a pair a >= 0: one Newton correction on the x87 square root. */
static inline xpair xp_sqrt(xpair a)
{
    long double s = xp_ld_sqrt(a.hi);
    xpair sq;
    long double rem;

    if (s == 0.0L)
        return xp_from(0.0L);
    sq = xp_two_prod(s, s);
    rem = ((a.hi - sq.hi) - sq.lo) + a.lo;
    return xp_fast_two_sum(s, rem / (2.0L * s));
}

/* Exact scaling by a power of two that keeps the pair in the normal range. */
static inline xpair xp_scale(xpair a, long double pow2)
{
    a.hi *= pow2;
    a.lo *= pow2;
    return a;
}

#endif
