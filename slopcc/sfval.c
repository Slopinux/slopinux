/*
 * Floating values of constant expressions (docs/slopcc/README.md §13, D-143): the three
 * real floating types of x86-64 (float: IEEE 754 binary32, double: binary64, long
 * double: the x87 80-bit extended format with a 64-bit significand), computed exactly
 * with integer arithmetic (slopcc's own code uses no floating point, D-095) and rounded
 * once, to nearest with ties to even (C17 F.8.4: the default mode that translation-time
 * evaluation uses, and the one GCC folds with).
 *
 * A finite nonzero value is sig * 2^exp, kept canonical for its type: a normal value
 * has a significand of exactly p bits (p = 24, 53, 64), a subnormal one fewer bits and
 * the smallest exponent. Every operation forms its exact result as a ratio N / D of
 * unsigned integers (sbig.c) times a power of two and rounds it with round_ratio():
 * the quotient at the type's quantum is computed exactly with the remainder deciding
 * the rounding, so the result is the correctly rounded one by construction.
 *
 * NaNs follow GCC's folding, so that static data is byte-identical to GCC's: a NaN has
 * the default quiet payload and a sign; an operation with a NaN operand gives its first
 * NaN operand; an invalid operation gives the quiet NaN whose sign is that of an exact
 * result's sign rule: positive for inf - inf, the exclusive or of the operands' signs
 * for 0 * inf, 0 / 0 and inf / inf. Negation and conversion keep a NaN's sign. Infinities and
 * overflow to infinity are values like any other: a floating constant expression that
 * overflows is valid (GCC agrees); only a conversion to an integer type out of range
 * is an error where a constant is required (6.3.1.4p1, sconst.c).
 *
 * Decimal constants. value = N * 10^e = N * 5^e * 2^e. At most FV_DIGITS significant
 * digits are kept: a halfway point between two values of any of the three types has at
 * most 11,515 significant decimal digits (an odd integer of at most 65 bits times
 * 2^-16446) or 65 bits, so if more digits are dropped and one of them is not zero, a
 * digit 1 appended after the kept ones stands for them: the value then lies strictly
 * between the same two halfway points as the exact one, and rounds the same way.
 * Values below 10^-4951 are zero and values of 10^4933 or more are infinite in every
 * type, which bounds the numbers: the largest has about 60,000 bits.
 */

#include <string.h>

#include "sema.h"
#include "sbig.h"

#define FV_DIGITS 12000

struct ffmt {
    unsigned p;               /* significand bits, the leading one included */
    int emin, emax;           /* exponents of the leading bit of normal values */
};

static const struct ffmt *fmt(int kind)
{
    static const struct ffmt f32 = { 24, -126, 127 }, f64 = { 53, -1022, 1023 },
                             f80 = { 64, -16382, 16383 };

    return kind == TY_FLOAT ? &f32 : kind == TY_DOUBLE ? &f64 : &f80;
}

static struct fval special(int kind, int cls, int neg)
{
    struct fval r;

    memset(&r, 0, sizeof r);
    r.kind = (unsigned char)kind;
    r.cls = (unsigned char)cls;
    r.neg = (unsigned char)(neg != 0);
    return r;
}

struct fval fv_zero(int kind, int neg)
{
    return special(kind, FV_ZERO, neg);
}

struct fval fv_inf(int kind, int neg)
{
    return special(kind, FV_INF, neg);
}

struct fval fv_nan(int kind, int neg)
{
    return special(kind, FV_NAN, neg);
}

static int64_t sbitlen(uint64_t v)
{
    int64_t n = 0;

    while (v != 0) {
        n++;
        v >>= 1;
    }
    return n;
}

/*
 * The value (-1)^neg * N / D * 2^e2 (N > 0, D > 0) rounded to `kind`. 0, or -1 if the
 * numbers did not fit (an internal limit; never for the sizes sfval.c makes).
 */
static int round_ratio(struct bigctx *c, int neg, struct big *n, struct big *d, int64_t e2,
                       int kind, struct fval *r)
{
    const struct ffmt *f = fmt(kind);
    int64_t k0 = (int64_t)big_bitlen(n) - (int64_t)big_bitlen(d), t, lo, qe, s;
    struct big a, b;
    uint64_t q;
    int cmp;

    /* t = floor(log2(N / D)) + e2: the exponent of the leading bit */
    big_new(c, &a, (size_t)(big_bitlen(n) + big_bitlen(d) + 2));
    if (k0 >= 0) {
        big_copy(&a, d);
        big_shl(&a, (uint64_t)k0);
        cmp = big_cmp(n, &a);
    } else {
        big_copy(&a, n);
        big_shl(&a, (uint64_t)-k0);
        cmp = big_cmp(&a, d);
    }
    t = (cmp >= 0 ? k0 : k0 - 1) + e2;
    if (t > f->emax) {
        *r = fv_inf(kind, neg);
        return c->failed ? -1 : 0;
    }
    lo = t < f->emin ? f->emin : t;
    qe = lo - (int64_t)(f->p - 1);
    if (t < qe - 1) {
        /* below half the smallest subnormal */
        *r = fv_zero(kind, neg);
        return c->failed ? -1 : 0;
    }
    /* q = floor(value / 2^qe) < 2^p, the remainder deciding the rounding */
    s = e2 - qe;
    big_new(c, &a, (size_t)(big_bitlen(n) + (s > 0 ? (uint64_t)s : 0) + 2));
    big_new(c, &b, (size_t)(big_bitlen(d) + (s < 0 ? (uint64_t)-s : 0) + 2));
    big_copy(&a, n);
    big_copy(&b, d);
    if (s > 0)
        big_shl(&a, (uint64_t)s);
    else if (s < 0)
        big_shl(&b, (uint64_t)-s);
    q = big_divq(&a, &b);
    big_shl(&a, 1);
    cmp = big_cmp(&a, &b);
    if (cmp > 0 || (cmp == 0 && (q & 1u) != 0)) {
        if (q == UINT64_MAX) {
            q = (uint64_t)1 << 63;
            qe++;
        } else {
            q++;
        }
    }
    if (sbitlen(q) > (int64_t)f->p) {
        q >>= 1;
        qe++;
    }
    if (c->failed)
        return -1;
    if (q == 0) {
        *r = fv_zero(kind, neg);
        return 0;
    }
    if (sbitlen(q) - 1 + qe > f->emax) {
        *r = fv_inf(kind, neg);
        return 0;
    }
    *r = special(kind, FV_NUM, neg);
    r->sig = q;
    r->exp = (int32_t)qe;
    return 0;
}

/* round_ratio() for an integer numerator sig * 2^e2. */
static int round_u64(int neg, uint64_t sig, int64_t e2, int kind, struct fval *r)
{
    struct bigctx c;
    struct big n, d;
    int rc;

    big_init(&c);
    big_new(&c, &n, 64);
    big_new(&c, &d, 1);
    big_set_u64(&n, sig);
    big_set_u64(&d, 1);
    rc = round_ratio(&c, neg, &n, &d, e2, kind, r);
    big_done(&c);
    return rc;
}

/* ------------------------------------------------------------ constants */

static int digit_value(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    return -1;
}

/*
 * The floating constant spelled `text` (C17 6.4.4.2, already checked by the lexer;
 * a suffix is ignored) as a value of type `kind`. 0, or -1 on an internal limit.
 */
int fv_parse(const char *text, size_t len, int kind, struct fval *r)
{
    size_t i = 0, ndig = 0, dot = (size_t)-1, first, last, keep, k;
    int hex = 0, sticky = 0, rc;
    long long exp = 0, point, e;
    struct bigctx c;
    struct big n, d;

    if (len >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        hex = 1;
        i = 2;
    }
    /* the digits: pass 1 counts and finds the first and last nonzero one */
    first = last = (size_t)-1;
    {
        size_t j;

        for (j = i; j < len; j++) {
            int v;

            if (text[j] == '.') {
                dot = ndig;
                continue;
            }
            v = digit_value(text[j]);
            if (v < 0 || (!hex && v > 9))
                break;
            if (v != 0) {
                if (first == (size_t)-1)
                    first = ndig;
                last = ndig;
            }
            ndig++;
        }
        if (dot == (size_t)-1)
            dot = ndig;
        if (j < len && (text[j] == 'e' || text[j] == 'E' || text[j] == 'p' ||
                        text[j] == 'P')) {
            int negative = 0;

            j++;
            if (j < len && (text[j] == '+' || text[j] == '-'))
                negative = text[j++] == '-';
            for (; j < len && text[j] >= '0' && text[j] <= '9'; j++) {
                if (exp < 1000000000LL)
                    exp = exp * 10 + (text[j] - '0');
            }
            if (negative)
                exp = -exp;
        }
    }
    if (first == (size_t)-1) {
        *r = fv_zero(kind, 0);
        return 0;
    }
    /*
     * The value is 0.D * B^point with D the digits from `first` (B = 10, or 16 with a
     * binary exponent: in bits, point = 4 * digits + exp).
     */
    if (hex)
        point = 4 * ((long long)dot - (long long)first) + exp;
    else
        point = (long long)dot - (long long)first + exp;
    /* certainly infinite in every type: the value is at least B^(point-1) with B = 10,
     * or 2^(point-4) in hexadecimal (a leading hex digit may have one significant bit
     * only), and every type's largest value is below 2^16384 < 10^4933 */
    if (hex ? point - 4 >= 16384 : point - 1 >= 4933) {
        *r = fv_inf(kind, 0);
        return 0;
    }
    if (hex ? point <= -16446 : point < -4950) {
        *r = fv_zero(kind, 0);
        return 0;
    }
    keep = last - first + 1;
    if (keep > FV_DIGITS) {
        keep = FV_DIGITS;
        sticky = 1;
    }
    big_init(&c);
    big_new(&c, &n, (keep + 1) * 4 + 64 + (hex ? 0 : (size_t)(point > 0 ? point : 0) * 3));
    /* pass 2: the kept digits into N */
    {
        size_t j, seen = 0, used = 0;

        for (j = i; j < len && used < keep; j++) {
            int v = text[j] == '.' ? -1 : digit_value(text[j]);

            if (text[j] == '.')
                continue;
            if (seen++ < first)
                continue;
            big_mul_add(&n, hex ? 16u : 10u, (uint32_t)v);
            used++;
        }
    }
    if (sticky)
        big_mul_add(&n, hex ? 16u : 10u, 1);
    k = keep + (size_t)sticky;
    /* value = N * B^-k * B^point */
    e = point - (long long)k;
    big_new(&c, &d, hex || e >= 0 ? 1 : (size_t)-e * 3 + 64);
    big_set_u64(&d, 1);
    if (hex) {
        rc = round_ratio(&c, 0, &n, &d, point - 4 * (long long)k, kind, r);
    } else if (e >= 0) {
        big_mul_pow5(&n, (uint64_t)e);
        rc = round_ratio(&c, 0, &n, &d, e, kind, r);
    } else {
        big_mul_pow5(&d, (uint64_t)-e);
        rc = round_ratio(&c, 0, &n, &d, e, kind, r);
    }
    big_done(&c);
    return rc;
}

/* ------------------------------------------------------------- conversions */

int fv_from_int(struct cint v, int is_signed, int kind, struct fval *r)
{
    int neg = is_signed && ci_neg_p(v);
    struct bigctx c;
    struct big n, d;
    int rc;

    if (neg)
        (void)ci_binary(P_MINUS, ci_u64(0), v, 128, 0, &v);
    if (ci_zero_p(v)) {
        *r = fv_zero(kind, 0);
        return 0;
    }
    big_init(&c);
    big_new(&c, &n, 128);
    big_new(&c, &d, 1);
    big_set_u64(&n, v.hi);
    big_shl(&n, 64);
    {
        struct big low;

        big_new(&c, &low, 64);
        big_set_u64(&low, v.lo);
        big_add(&n, &low);
    }
    big_set_u64(&d, 1);
    rc = round_ratio(&c, neg, &n, &d, 0, kind, r);
    big_done(&c);
    return rc;
}

int fv_convert(struct fval a, int kind, struct fval *r)
{
    if (a.cls != FV_NUM) {
        *r = special(kind, a.cls, a.neg);
        return 0;
    }
    return round_u64(a.neg, a.sig, a.exp, kind, r);
}

/*
 * a converted to an integer type of `width` bits (8 to 128), signed or not, by
 * truncation toward zero (C17 6.3.1.4p1): CE_NONE with *r, or CE_FLOAT_RANGE if the
 * integral part is not representable (NaN and infinities included).
 */
int fv_to_int(struct fval a, unsigned width, int is_signed, struct cint *r)
{
    struct cint m = ci_u64(0);
    int64_t top;

    *r = ci_u64(0);
    if (a.cls == FV_NAN || a.cls == FV_INF)
        return CE_FLOAT_RANGE;
    if (a.cls == FV_ZERO)
        return CE_NONE;
    top = sbitlen(a.sig) - 1 + a.exp;
    if (top < 0)
        return CE_NONE; /* |a| < 1 */
    if (top >= 128)
        return CE_FLOAT_RANGE;
    if (a.exp >= 0) {
        m.lo = a.sig;
        (void)ci_shift(P_SHL, m, ci_u64((uint64_t)a.exp), 0, 128, 0, &m);
    } else {
        m.lo = a.sig >> (unsigned)-a.exp;
    }
    if (!a.neg) {
        if (!ci_fits_value(m, 0, width, is_signed))
            return CE_FLOAT_RANGE;
        *r = m;
        return CE_NONE;
    }
    if (!is_signed)
        return CE_FLOAT_RANGE;
    {
        struct cint m1;

        (void)ci_binary(P_MINUS, m, ci_u64(1), 128, 0, &m1);
        if (!ci_fits_value(m1, 0, width, 1))
            return CE_FLOAT_RANGE;
    }
    (void)ci_binary(P_MINUS, ci_u64(0), m, 128, 0, r);
    return CE_NONE;
}

/* ------------------------------------------------------------- arithmetic */

static int arith_finite(int op, struct fval a, struct fval b, struct fval *r)
{
    struct bigctx c;
    struct big n, d, t;
    int rc, neg;
    int64_t e2;

    big_init(&c);
    if (op == P_STAR || op == P_SLASH) {
        neg = a.neg ^ b.neg;
        big_new(&c, &n, 128);
        big_new(&c, &d, 64);
        big_set_u64(&n, a.sig);
        big_set_u64(&d, 1);
        if (op == P_STAR) {
            big_new(&c, &t, 128);
            big_set_u64(&t, a.sig);
            big_mul_add(&n, (uint32_t)(b.sig >> 32), 0);
            big_shl(&n, 32);
            big_mul_add(&t, (uint32_t)b.sig, 0);
            big_add(&n, &t);
            e2 = (int64_t)a.exp + b.exp;
        } else {
            big_set_u64(&d, b.sig);
            e2 = (int64_t)a.exp - b.exp;
        }
        rc = round_ratio(&c, neg, &n, &d, e2, a.kind, r);
    } else {
        /* a + b with b's sign already applied: align both at the smaller exponent */
        int64_t m = a.exp < b.exp ? a.exp : b.exp;
        uint64_t sa = (uint64_t)(a.exp - m), sb = (uint64_t)(b.exp - m);
        size_t bits = 64 + (size_t)(sa > sb ? sa : sb) + 34;

        big_new(&c, &n, bits);
        big_new(&c, &t, bits);
        big_new(&c, &d, 1);
        big_set_u64(&n, a.sig);
        big_shl(&n, sa);
        big_set_u64(&t, b.sig);
        big_shl(&t, sb);
        big_set_u64(&d, 1);
        if (a.neg == b.neg) {
            big_add(&n, &t);
            neg = a.neg;
        } else {
            int cmp = big_cmp(&n, &t);

            if (cmp == 0) {
                big_done(&c);
                *r = fv_zero(a.kind, 0);
                return 0;
            }
            if (cmp > 0) {
                big_sub(&n, &t);
                neg = a.neg;
            } else {
                big_sub(&t, &n);
                big_copy(&n, &t);
                neg = b.neg;
            }
        }
        rc = round_ratio(&c, neg, &n, &d, m, a.kind, r);
    }
    big_done(&c);
    return rc;
}

/*
 * a OP b for OP one of + - * / (P_PLUS, P_MINUS, P_STAR, P_SLASH), both of the same
 * type. 0, or -1 on an internal limit.
 */
int fv_arith(int op, struct fval a, struct fval b, struct fval *r)
{
    int kind = a.kind;

    if (a.cls == FV_NAN) {
        *r = a;
        return 0;
    }
    if (b.cls == FV_NAN) {
        *r = b;
        return 0;
    }
    if (op == P_MINUS) {
        b.neg ^= 1;
        op = P_PLUS;
    }
    switch (op) {
    case P_PLUS:
        if (a.cls == FV_INF || b.cls == FV_INF) {
            if (a.cls == FV_INF && b.cls == FV_INF && a.neg != b.neg)
                *r = fv_nan(kind, 0);
            else
                *r = a.cls == FV_INF ? a : b;
            return 0;
        }
        if (a.cls == FV_ZERO && b.cls == FV_ZERO) {
            *r = fv_zero(kind, a.neg && b.neg);
            return 0;
        }
        if (a.cls == FV_ZERO || b.cls == FV_ZERO) {
            *r = a.cls == FV_ZERO ? b : a;
            return 0;
        }
        return arith_finite(P_PLUS, a, b, r);
    case P_STAR:
        if ((a.cls == FV_INF && b.cls == FV_ZERO) || (a.cls == FV_ZERO && b.cls == FV_INF)) {
            *r = fv_nan(kind, a.neg ^ b.neg);
            return 0;
        }
        if (a.cls == FV_INF || b.cls == FV_INF) {
            *r = fv_inf(kind, a.neg ^ b.neg);
            return 0;
        }
        if (a.cls == FV_ZERO || b.cls == FV_ZERO) {
            *r = fv_zero(kind, a.neg ^ b.neg);
            return 0;
        }
        return arith_finite(P_STAR, a, b, r);
    default: /* P_SLASH */
        if ((a.cls == FV_INF && b.cls == FV_INF) || (a.cls == FV_ZERO && b.cls == FV_ZERO)) {
            *r = fv_nan(kind, a.neg ^ b.neg);
            return 0;
        }
        if (a.cls == FV_INF || b.cls == FV_ZERO) {
            *r = fv_inf(kind, a.neg ^ b.neg);
            return 0;
        }
        if (a.cls == FV_ZERO || b.cls == FV_INF) {
            *r = fv_zero(kind, a.neg ^ b.neg);
            return 0;
        }
        return arith_finite(P_SLASH, a, b, r);
    }
}

struct fval fv_negate(struct fval a)
{
    a.neg ^= 1;
    return a;
}

/* Compares a and b of the same type: -1, 0, 1, or FV_UNORDERED if one is a NaN. */
int fv_cmp(struct fval a, struct fval b)
{
    int64_t ta, tb;
    int mag;

    if (a.cls == FV_NAN || b.cls == FV_NAN)
        return FV_UNORDERED;
    if (a.cls == FV_ZERO && b.cls == FV_ZERO)
        return 0;
    if (a.cls == FV_ZERO)
        return b.neg ? 1 : -1;
    if (b.cls == FV_ZERO)
        return a.neg ? -1 : 1;
    if (a.neg != b.neg)
        return a.neg ? -1 : 1;
    /* same sign: compare magnitudes */
    if (a.cls == FV_INF || b.cls == FV_INF) {
        mag = a.cls == b.cls ? 0 : a.cls == FV_INF ? 1 : -1;
    } else {
        ta = sbitlen(a.sig) - 1 + a.exp;
        tb = sbitlen(b.sig) - 1 + b.exp;
        if (ta != tb)
            mag = ta < tb ? -1 : 1;
        else
            mag = a.sig == b.sig ? 0 : a.sig < b.sig ? -1 : 1;
    }
    return a.neg ? -mag : mag;
}

int fv_is_zero(struct fval a)
{
    return a.cls == FV_ZERO;
}

/* ---------------------------------------------------------------- encoding */

/*
 * The bits of a in its type's format: float and double in the low 32 or 64 bits of
 * *lo (*hi = 0); long double's 64-bit significand (explicit leading bit) in *lo and its
 * sign and 15-bit exponent in the low 16 bits of *hi.
 */
void fv_encode(struct fval a, uint64_t *lo, uint64_t *hi)
{
    const struct ffmt *f = fmt(a.kind);
    uint64_t bias = (uint64_t)(f->emax), emask = 2 * bias + 1, e = 0, frac = 0;

    *lo = *hi = 0;
    switch (a.cls) {
    case FV_ZERO:
        break;
    case FV_INF:
        e = emask;
        frac = a.kind == TY_LDOUBLE ? (uint64_t)1 << 63 : 0;
        break;
    case FV_NAN:
        e = emask;
        frac = a.kind == TY_LDOUBLE ? (uint64_t)3 << 62 : (uint64_t)1 << (f->p - 2);
        break;
    default: {
        int64_t top = sbitlen(a.sig) - 1 + a.exp;

        if (sbitlen(a.sig) < (int64_t)f->p) {
            e = 0;
            frac = a.sig;
        } else {
            e = (uint64_t)(top + (int64_t)bias);
            frac = a.kind == TY_LDOUBLE ? a.sig : a.sig & (((uint64_t)1 << (f->p - 1)) - 1);
        }
        break;
    }
    }
    if (a.kind == TY_LDOUBLE) {
        *lo = frac;
        *hi = ((uint64_t)a.neg << 15) | e;
    } else {
        unsigned w = a.kind == TY_FLOAT ? 32 : 64;

        *lo = ((uint64_t)a.neg << (w - 1)) | (e << (f->p - 1)) | frac;
    }
}

struct fval fv_decode(int kind, uint64_t lo, uint64_t hi)
{
    const struct ffmt *f = fmt(kind);
    int64_t bias = f->emax;
    uint64_t emask = (uint64_t)(2 * bias + 1), e, frac;
    int neg;
    struct fval r;

    if (kind == TY_LDOUBLE) {
        neg = (int)((hi >> 15) & 1u);
        e = hi & 0x7fffu;
        frac = lo;
    } else {
        unsigned w = kind == TY_FLOAT ? 32 : 64;

        neg = (int)((lo >> (w - 1)) & 1u);
        e = (lo >> (f->p - 1)) & emask;
        frac = lo & (((uint64_t)1 << (f->p - 1)) - 1);
    }
    if (e == emask) {
        uint64_t payload = kind == TY_LDOUBLE ? frac & ~((uint64_t)1 << 63) : frac;

        return payload != 0 ? fv_nan(kind, neg) : fv_inf(kind, neg);
    }
    if (e == 0 && frac == 0)
        return fv_zero(kind, neg);
    r = special(kind, FV_NUM, neg);
    if (e == 0) {
        r.sig = frac;
        r.exp = f->emin - (int32_t)(f->p - 1);
    } else {
        r.sig = kind == TY_LDOUBLE ? frac : frac | ((uint64_t)1 << (f->p - 1));
        r.exp = (int32_t)((int64_t)e - bias) - (int32_t)(f->p - 1);
    }
    if (r.sig == 0) /* an unnormal long double, which slopcc never makes */
        return fv_zero(kind, neg);
    return r;
}

/*
 * a as text for --dump-types: an exact hexadecimal floating constant with a normalized
 * significand (`0x1.8p+1`, `-0x1p-1074`), `0x0p+0`, `inf` or `nan`, with a sign.
 */
void fv_text(struct fval a, char *buf, size_t size)
{
    char digits[24];
    size_t nd = 0;
    int64_t top;
    uint64_t frac;
    int bits, i;

    if (size == 0)
        return;
    if (a.cls == FV_NAN || a.cls == FV_INF || a.cls == FV_ZERO) {
        const char *t = a.cls == FV_NAN ? "nan" : a.cls == FV_INF ? "inf" : "0x0p+0";
        size_t n = strlen(t) + (a.neg ? 1 : 0);

        if (n + 1 > size) {
            buf[0] = '\0';
            return;
        }
        buf[0] = '-';
        memcpy(buf + (a.neg ? 1 : 0), t, strlen(t) + 1);
        return;
    }
    bits = (int)sbitlen(a.sig);
    top = bits - 1 + a.exp;
    /* the bits after the leading one, in groups of four from the top */
    frac = bits >= 2 ? a.sig << (64 - (bits - 1)) : 0;
    for (i = 0; i < 16 && frac != 0; i++) {
        digits[nd++] = "0123456789abcdef"[frac >> 60];
        frac <<= 4;
    }
    digits[nd] = '\0';
    {
        char tmp[96];
        size_t n = 0;

        if (a.neg)
            tmp[n++] = '-';
        memcpy(tmp + n, "0x1", 3);
        n += 3;
        if (nd != 0) {
            tmp[n++] = '.';
            memcpy(tmp + n, digits, nd);
            n += nd;
        }
        tmp[n++] = 'p';
        tmp[n++] = top < 0 ? '-' : '+';
        {
            char e[24];
            int en = 0;
            uint64_t mag = top < 0 ? (uint64_t)-top : (uint64_t)top;

            do {
                e[en++] = (char)('0' + mag % 10);
                mag /= 10;
            } while (mag != 0);
            while (en > 0)
                tmp[n++] = e[--en];
        }
        tmp[n] = '\0';
        if (n + 1 > size) {
            buf[0] = '\0';
            return;
        }
        memcpy(buf, tmp, n + 1);
    }
}
