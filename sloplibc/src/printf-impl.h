#ifndef SLOP_PRINTF_IMPL_H
#define SLOP_PRINTF_IMPL_H

/* Shared between printf.c (parsing, output) and printf-float.c (floating point). */

#include <stddef.h>

/* Flags. */
#define FL_MINUS 0x01u
#define FL_PLUS  0x02u
#define FL_SPACE 0x04u
#define FL_HASH  0x08u
#define FL_ZERO  0x10u

enum length { LEN_NONE, LEN_HH, LEN_H, LEN_L, LEN_LL, LEN_J, LEN_Z, LEN_T };

struct spec {
    unsigned int flags;
    int width;      /* from digits; -1 when '*' (resolved before formatting) */
    int precision;  /* -1 when absent; -2 when '*' (resolved before formatting) */
    enum length length;
    char conv;
};

/*
 * One piece of a formatted field: n bytes from p, or n copies of fill when fill is
 * not 0. A field is up to SLOP_MAX_SEGS pieces; width padding is added around them.
 */
struct seg {
    const char *p;
    size_t n;
    char fill;
};

#define SLOP_MAX_SEGS 6

/*
 * Exact decimal digits of a double: |value| = 0.d[0]d[1]... x 10^point, with no leading
 * or trailing zeros; len is 0 for zero. The longest expansion is the smallest
 * subnormal's: 1074 digits after the point, at most 1090 significant ones.
 */
#define SLOP_DEC_DIGITS 1100

struct float_out {
    char prefix[4];                /* sign, and "0x" for %a */
    char lead[320];                /* digits before the point (DBL_MAX has 309) */
    char frac[SLOP_DEC_DIGITS];    /* explicit digits after the point */
    char exp[8];                   /* "e+308", "p-1074", ... */
    struct seg seg[SLOP_MAX_SEGS];
    int nseg;
    int zero_ok;                   /* the '0' flag pads after the prefix (finite only) */
};

/*
 * Formats a double for conversion sp->conv (f F e E g G a A) with a resolved spec
 * (precision -1 when absent). Fills out->seg; the caller adds width padding.
 */
void slop_format_double(const struct spec *sp, double value, struct float_out *out);

#endif
