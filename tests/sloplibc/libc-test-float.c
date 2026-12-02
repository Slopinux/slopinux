/*
 * Tests for printf's floating-point conversions (Stage 2 #4, D-015): the generated
 * table in printf-float-cases.h, plus cases a table cannot express ('*' width and
 * precision, streams, results near INT_MAX).
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libc-test.h"
#include "printf-float-cases.h"

static char out[4096];

/* Without GCC's format checking, which rejects the deliberate over-INT_MAX formats
 * below at build time. */
static int unchecked_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return ret;
}

static int unchecked_fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vfprintf(f, fmt, ap);
    va_end(ap);
    return ret;
}

static double from_bits(unsigned long bits)
{
    double d;

    memcpy(&d, &bits, sizeof d);
    return d;
}

static void test_table(void)
{
    size_t n = sizeof float_cases / sizeof float_cases[0];
    size_t bad = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        const struct float_case *c = &float_cases[i];
        int ret = snprintf(out, sizeof out, c->fmt, from_bits(c->bits));

        if (ret != (int)strlen(c->want) || strcmp(out, c->want) != 0) {
            /* Name the first few failures; the count covers the rest. */
            if (bad < 10) {
                static char what[256];

                (void)snprintf(what, sizeof what, "float case %s of %016lx: want [%.60s] got [%.60s]",
                               c->fmt, c->bits, c->want, out);
                expect(0, what);
            }
            bad++;
        }
    }
    expect(n > 10000, "the float table is present");
    expect(bad == 0, "every generated float case matches");
}

static void test_by_hand(void)
{
    FILE *f;
    struct stat st;

    expect(snprintf(out, sizeof out, "%*.*f|", 10, 3, 3.14159) == 11 &&
           strcmp(out, "     3.142|") == 0, "'*' width and precision with %f");
    expect(snprintf(out, sizeof out, "%-*.*e|", 12, 2, -1500.0) == 13 &&
           strcmp(out, "-1.50e+03   |") == 0, "negative '*' width left-justifies %e");
    expect(snprintf(out, sizeof out, "%.*g", -1, 0.0001234567) == 11 &&
           strcmp(out, "0.000123457") == 0, "negative '*' precision means the default");
    expect(snprintf(out, sizeof out, "%lf %le", 0.5, 0.5) == 21 &&
           strcmp(out, "0.500000 5.000000e-01") == 0, "'l' has no effect on %f and %e");
    expect(snprintf(out, sizeof out, "%d %.2f %s %a", 7, 2.675, "x", 1.0) == 15 &&
           strcmp(out, "7 2.67 x 0x1p+0") == 0, "floats mixed with other conversions");

    /* A field longer than INT_MAX fails before anything is produced; one that just
     * fits is counted, not written. */
    errno = 0;
    expect(unchecked_snprintf(NULL, 0, "%.2147483647f", 1.0) == -1 && errno == EOVERFLOW,
           "a %f longer than INT_MAX fails with EOVERFLOW");
    expect(unchecked_snprintf(NULL, 0, "%.2147483645f", 1.0) == 2147483647,
           "a %f of exactly INT_MAX bytes is counted");

    /* On a stream, the length check comes before the write: the 2 GiB field is
     * never written, only the "ab" before it. */
    f = fopen("slop-float-stream", "w");
    expect(f != NULL, "fopen for the stream overflow test");
    if (f == NULL)
        return;
    errno = 0;
    expect(unchecked_fprintf(f, "ab%2147483646d", 1) == -1 && errno == EOVERFLOW,
           "fprintf past INT_MAX fails with EOVERFLOW");
    expect(fprintf(f, "%.3f|%E", -0.0005, 1e-310) == 20, "fprintf of floats to a stream");
    expect(fclose(f) == 0, "fclose after the float stream test");
    expect(stat("slop-float-stream", &st) == 0 && st.st_size == 22,
           "only the bytes before the overflowing field were written");
    f = fopen("slop-float-stream", "r");
    if (f != NULL) {
        size_t n = fread(out, 1, sizeof out - 1, f);

        out[n] = '\0';
        expect(strcmp(out, "ab-0.001|1.000000E-310") == 0, "the stream holds the floats");
        expect(fclose(f) == 0, "fclose after reading the float stream");
    }
    expect(unlink("slop-float-stream") == 0, "unlink the float stream file");
}

void test_float(void)
{
    test_table();
    test_by_hand();
}
