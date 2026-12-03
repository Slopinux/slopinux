/*
 * Tests for the Stage 2 #8 maths functions (D-018): the generated table in
 * math-trans-cases.h, in float, double and long double, plus checks of the x87
 * control word and of the extended-pair arithmetic the functions are built on.
 *
 * A table result passes when it equals the case's lo or hi neighbour bit for bit
 * (error below 1 ulp; lo == hi for exact operations); a NaN lo accepts any NaN.
 */

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>

#include "fpbits.h"
#include "libc-test.h"
#include "math-trans-cases.h"
#include "xpair.h"

static long double val(struct mt_val v)
{
    return ld_from_parts(v.m, v.se);
}

static int is_nan_val(struct mt_val v)
{
    return (v.se & LD_EXP_MAX) == LD_EXP_MAX && v.m != LD_INT_BIT;
}

static int same_bits(long double x, struct mt_val v)
{
    struct slop_ld_parts p = ld_parts(x);

    return p.mant == v.m && p.se == v.se;
}

static int is_nan_ld(long double x)
{
    return x != x;
}

/* Result accepted: any NaN for a NaN expectation, else bit-equal to lo or hi. */
static int accepted(long double got, struct mt_val lo, struct mt_val hi)
{
    if (is_nan_val(lo))
        return is_nan_ld(got);
    return same_bits(got, lo) || same_bits(got, hi);
}

static const char *const type_names[] = {"float", "double", "long double"};

/* Runs one case; *n2 receives frexp's exponent, *out2 modf's integral part. */
static long double run(const struct mt_case *c, int *n2, long double *out2)
{
    long double a = val(c->a);

    *n2 = 0;
    *out2 = 0.0L;
    if (c->op >= MT_FIRST_BINARY) {
        const struct mt_binary_fn *fn = &mt_binary[c->op - MT_FIRST_BINARY];
        long double b = val(c->b);

        switch (c->type) {
        case MT_FLOAT: return fn->f((float)a, (float)b);
        case MT_DOUBLE: return fn->d((double)a, (double)b);
        default: return fn->l(a, b);
        }
    }
    if (c->op >= MT_FIRST_UNARY) {
        const struct mt_unary_fn *fn = &mt_unary[c->op - MT_FIRST_UNARY];

        switch (c->type) {
        case MT_FLOAT: return fn->f((float)a);
        case MT_DOUBLE: return fn->d((double)a);
        default: return fn->l(a);
        }
    }
    switch (c->type) {
    case MT_FLOAT: {
        float x = (float)a;
        float ip;

        switch (c->op) {
        case MT_FREXP: return frexpf(x, n2);
        case MT_LDEXP: return ldexpf(x, c->n);
        case MT_SCALBN: return scalbnf(x, c->n);
        default: {
            float r = modff(x, &ip);
            *out2 = ip;
            return r;
        }
        }
    }
    case MT_DOUBLE: {
        double x = (double)a;
        double ip;

        switch (c->op) {
        case MT_FREXP: return frexp(x, n2);
        case MT_LDEXP: return ldexp(x, c->n);
        case MT_SCALBN: return scalbn(x, c->n);
        default: {
            double r = modf(x, &ip);
            *out2 = ip;
            return r;
        }
        }
    }
    default:
        switch (c->op) {
        case MT_FREXP: return frexpl(a, n2);
        case MT_LDEXP: return ldexpl(a, c->n);
        case MT_SCALBN: return scalbnl(a, c->n);
        default: return modfl(a, out2);
        }
    }
}

static void report_bad(const struct mt_case *c, long double got, const char *why)
{
    static char what[220];
    struct slop_ld_parts g = ld_parts(got);

    (void)snprintf(what, sizeof what,
                   "%s %s(%016lx:%04x, %016lx:%04x, n=%d): %s; got %016lx:%04x, want "
                   "%016lx:%04x or %016lx:%04x", type_names[c->type], mt_op_names[c->op],
                   c->a.m, c->a.se, c->b.m, c->b.se, c->n, why, g.mant, g.se, c->lo.m,
                   c->lo.se, c->hi.m, c->hi.se);
    expect(0, what);
}

static void test_table(void)
{
    size_t n = sizeof mt_cases / sizeof mt_cases[0];
    size_t bad = 0;
    size_t per_type[3] = {0, 0, 0};
    size_t i;

    errno = 12345;
    for (i = 0; i < n; i++) {
        const struct mt_case *c = &mt_cases[i];
        int n2;
        long double out2;
        long double got = run(c, &n2, &out2);
        const char *why = NULL;

        per_type[c->type]++;
        if (!accepted(got, c->lo, c->hi))
            why = "result";
        else if (c->op == MT_FREXP && n2 != c->n)
            why = "exponent";
        else if (c->op == MT_MODF && !accepted(out2, c->out2, c->out2))
            why = "integral part";
        if (why != NULL) {
            if (bad < 10)
                report_bad(c, got, why);
            bad++;
        }
    }
    expect(per_type[MT_FLOAT] > 500 && per_type[MT_DOUBLE] > 500 &&
           per_type[MT_LDOUBLE] > 500, "the maths table covers all three types");
    expect(bad == 0, "every generated maths case is within 1 ulp");
    expect(errno == 12345, "the maths functions never set errno");
}

/* x87 control word: precision control 11 (64-bit), rounding control 00 (nearest).
 * The extended pairs rely on it (D-018). */
static void test_control_word(void)
{
    unsigned short cw = 0;

    __asm__ volatile("fnstcw %0" : "=m"(cw));
    expect(((cw >> 8) & 3) == 3, "x87 precision control is 64-bit");
    expect(((cw >> 10) & 3) == 0, "x87 rounds to nearest");
}

static void test_pairs(void)
{
    long double tiny = ld_pow2(-80);
    long double e63 = ld_pow2(-63);
    xpair s = xp_two_sum(1.0L, tiny);
    xpair p = xp_two_prod(1.0L + e63, 1.0L + e63);
    xpair third = xp_div(xp_from(1.0L), xp_from(3.0L));
    xpair back = xp_sub(xp_mul_ld(third, 3.0L), xp_from(1.0L));
    long double err = back.hi < 0 ? -back.hi : back.hi;

    expect(s.hi == 1.0L && s.lo == tiny, "TwoSum keeps the part below the ulp");
    s = xp_two_sum(tiny, 1.0L);
    expect(s.hi == 1.0L && s.lo == tiny, "TwoSum works in either order");
    /* (1 + 2^-63)^2 = 1 + 2^-62 + 2^-126 */
    expect(p.hi == 1.0L + ld_pow2(-62) && p.lo == ld_pow2(-126),
           "Dekker product is exact");
    expect(err <= ld_pow2(-120), "1/3 in extended pairs times 3 is 1 to 2^-120");
    /* (1 + t)(1 + t) with t = 2^-80 is 1 + 2^-79 + 2^-160. The cross terms are kept;
     * lo * lo (2^-160) is below the pair's precision (about 2^-128 relative to 1) and
     * is dropped by design. */
    p = xp_mul(xp_two_sum(1.0L, tiny), xp_two_sum(1.0L, tiny));
    expect(p.hi == 1.0L && p.lo == ld_pow2(-79), "pair product keeps the cross terms");
}

void test_mtrans(void)
{
    test_control_word();
    test_pairs();
    test_table();
}
