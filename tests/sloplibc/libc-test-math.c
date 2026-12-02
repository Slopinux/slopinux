/*
 * Tests for <math.h> and the <stdlib.h> integer functions (Stage 2 #5, D-016): the
 * generated table in math-cases.h, plus hand-written checks of the classification
 * macros, integer arithmetic and errno.
 */

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libc-test.h"
#include "math-cases.h"

union bits {
    double d;
    unsigned long u;
};

static double from_bits(unsigned long u)
{
    union bits v;

    v.u = u;
    return v.d;
}

static unsigned long bits_of(double d)
{
    union bits v;

    v.d = d;
    return v.u;
}

static int nan_bits(unsigned long u)
{
    return (u & 0x7fffffffffffffffUL) > 0x7ff0000000000000UL;
}

static double run(const struct math_case *c)
{
    double a = from_bits(c->a);
    double b = from_bits(c->b);

    switch (c->op) {
    case OP_FLOOR: return floor(a);
    case OP_CEIL: return ceil(a);
    case OP_TRUNC: return trunc(a);
    case OP_ROUND: return round(a);
    case OP_FABS: return fabs(a);
    case OP_SQRT: return sqrt(a);
    case OP_FMOD: return fmod(a, b);
    case OP_FMIN: return fmin(a, b);
    case OP_FMAX: return fmax(a, b);
    default: return copysign(a, b);
    }
}

static void test_table(void)
{
    static const char *const names[] = {"floor", "ceil", "trunc", "round", "fabs",
                                        "sqrt", "fmod", "fmin", "fmax", "copysign"};
    size_t n = sizeof math_cases / sizeof math_cases[0];
    size_t bad = 0;
    size_t i;

    errno = 12345;
    for (i = 0; i < n; i++) {
        const struct math_case *c = &math_cases[i];
        unsigned long got = bits_of(run(c));
        /* Bit-exact, except that any NaN matches a NaN. */
        int ok = nan_bits(c->want) ? nan_bits(got) : got == c->want;

        if (!ok) {
            if (bad < 10) {
                static char what[160];

                (void)snprintf(what, sizeof what, "%s(%016lx, %016lx): want %016lx got %016lx",
                               names[c->op], c->a, c->b, c->want, got);
                expect(0, what);
            }
            bad++;
        }
    }
    expect(n > 3000, "the math table is present");
    expect(bad == 0, "every generated math case matches");
    expect(errno == 12345, "math functions never set errno");
}

static void test_classification(void)
{
    double zero = 0.0;
    double sub = from_bits(1);

    expect(isnan(NAN) && !isnan(1.0) && !isnan(INFINITY), "isnan");
    expect(isinf(INFINITY) && isinf(-HUGE_VAL) && !isinf(1e308), "isinf");
    expect(isfinite(1e308) && !isfinite(INFINITY) && !isfinite(NAN), "isfinite");
    expect(isnormal(1.0) && !isnormal(sub) && !isnormal(zero), "isnormal");
    expect(signbit(-0.0) && !signbit(0.0) && signbit(-INFINITY), "signbit");
    expect(fpclassify(NAN) == FP_NAN && fpclassify(-INFINITY) == FP_INFINITE &&
           fpclassify(-0.0) == FP_ZERO && fpclassify(sub) == FP_SUBNORMAL &&
           fpclassify(2.5) == FP_NORMAL, "fpclassify");
    expect(HUGE_VAL == INFINITY, "HUGE_VAL is infinity");
    expect(math_errhandling == 0, "math_errhandling: no errno, no exceptions promised");
}

static void test_integers(void)
{
    div_t d;
    ldiv_t ld;
    lldiv_t lld;

    expect(abs(-5) == 5 && abs(5) == 5 && abs(0) == 0, "abs");
    expect(abs(-2147483647) == 2147483647, "abs of -INT_MAX");
    expect(labs(-9223372036854775807L) == 9223372036854775807L, "labs of -LONG_MAX");
    expect(llabs(-42LL) == 42LL, "llabs");

    /* Division truncates toward zero: quot * denom + rem == numer. */
    d = div(7, 2);
    expect(d.quot == 3 && d.rem == 1, "div(7, 2)");
    d = div(-7, 2);
    expect(d.quot == -3 && d.rem == -1, "div(-7, 2) truncates toward zero");
    d = div(7, -2);
    expect(d.quot == -3 && d.rem == 1, "div(7, -2)");
    d = div(-7, -2);
    expect(d.quot == 3 && d.rem == -1, "div(-7, -2)");
    ld = ldiv(-9223372036854775807L, 10);
    expect(ld.quot == -922337203685477580L && ld.rem == -7, "ldiv of -LONG_MAX");
    lld = lldiv(1000000000000LL, -7);
    expect(lld.quot == -142857142857LL && lld.rem == 1, "lldiv");
}

void test_math(void)
{
    test_table();
    test_classification();
    test_integers();
}
