/*
 * Floating-point conversions for printf: f F e E g G a A (C17 7.21.6.1), D-015.
 *
 * Output is exact and correctly rounded. A finite double is m x 2^e with integers m and
 * e, so its decimal expansion is finite. It is computed exactly with a small big
 * integer in base 10^9 (64-bit arithmetic only, so no compiler runtime helpers), and
 * then rounded once on the digit string, half to even on exact ties (the
 * round-to-nearest mode that glibc also follows). No floating-point arithmetic is used.
 */

#include <stddef.h>
#include <string.h>

#include "printf-impl.h"

#define LIMB_BASE 1000000000UL
/* m x 5^1074 < 2^53 x 10^751 needs 86 limbs; m x 2^971 < 2^1024 needs 35. */
#define MAX_LIMBS 90

struct big {
    unsigned int limb[MAX_LIMBS]; /* little-endian, each < LIMB_BASE */
    int n;
};

struct decimal {
    char d[SLOP_DEC_DIGITS];
    int len;
    int point;
};

static void big_set(struct big *b, unsigned long v)
{
    b->n = 0;
    while (v != 0) {
        b->limb[b->n++] = (unsigned int)(v % LIMB_BASE);
        v /= LIMB_BASE;
    }
}

/* b *= m, for m < 2^31: limb * m + carry < 10^9 * 2^31 + 2^31 < 2^64. */
static void big_mul(struct big *b, unsigned int m)
{
    unsigned long carry = 0;
    int i;

    for (i = 0; i < b->n; i++) {
        unsigned long x = (unsigned long)b->limb[i] * m + carry;

        b->limb[i] = (unsigned int)(x % LIMB_BASE);
        carry = x / LIMB_BASE;
    }
    /* The limb bound above means this never runs out of room; the check keeps the
     * array access provably in bounds. */
    while (carry != 0 && b->n < MAX_LIMBS) {
        b->limb[b->n++] = (unsigned int)(carry % LIMB_BASE);
        carry /= LIMB_BASE;
    }
}

/* Writes b in decimal without leading zeros; returns the digit count (0 for zero). */
static int big_to_dec(const struct big *b, char *out)
{
    int len = 0;
    int i;

    for (i = b->n - 1; i >= 0; i--) {
        unsigned int v = b->limb[i];
        char tmp[9];
        int k;

        for (k = 8; k >= 0; k--) {
            tmp[k] = (char)('0' + v % 10);
            v /= 10;
        }
        if (len == 0) {
            /* Most significant limb: drop its leading zeros. */
            k = 0;
            while (k < 8 && tmp[k] == '0')
                k++;
            memcpy(out, tmp + k, (size_t)(9 - k));
            len = 9 - k;
        } else {
            memcpy(out + len, tmp, 9);
            len += 9;
        }
    }
    return len;
}

/* 5^1 .. 5^13; 5^13 < 2^31 keeps big_mul in range. */
static const unsigned int pow5[14] = {
    1u, 5u, 25u, 125u, 625u, 3125u, 15625u, 78125u, 390625u, 1953125u, 9765625u,
    48828125u, 244140625u, 1220703125u,
};

/* The exact decimal expansion of mant x 2^exp2 (mant < 2^53, -1074 <= exp2 <= 971). */
static void exact_decimal(unsigned long mant, int exp2, struct decimal *dec)
{
    struct big b;
    int i;

    dec->len = 0;
    dec->point = 0;
    if (mant == 0)
        return;

    if (exp2 >= 0) {
        big_set(&b, mant);
        while (exp2 > 0) {
            int s = exp2 > 29 ? 29 : exp2;

            big_mul(&b, 1u << s);
            exp2 -= s;
        }
        dec->len = big_to_dec(&b, dec->d);
        dec->point = dec->len;
    } else {
        /* mant / 2^k = integer part + frac / 2^k, and frac / 2^k = frac x 5^k / 10^k:
         * exactly k digits after the point. */
        int k = -exp2;
        unsigned long ip = k < 64 ? mant >> k : 0;
        unsigned long fp = k < 64 ? mant & ((1UL << k) - 1) : mant;
        char tmp[SLOP_DEC_DIGITS];
        int ilen = 0;
        int flen;
        int r;

        if (ip != 0) {
            big_set(&b, ip);
            ilen = big_to_dec(&b, dec->d);
        }
        big_set(&b, fp);
        for (r = k; r > 0;) {
            int s = r > 13 ? 13 : r;

            big_mul(&b, pow5[s]);
            r -= s;
        }
        flen = big_to_dec(&b, tmp); /* fp < 2^k, so fp x 5^k < 10^k: flen <= k */
        memset(dec->d + ilen, '0', (size_t)(k - flen));
        memcpy(dec->d + ilen + k - flen, tmp, (size_t)flen);
        dec->len = ilen + k;
        dec->point = ilen;
    }

    for (i = 0; i < dec->len && dec->d[i] == '0'; i++)
        ;
    if (i > 0) {
        memmove(dec->d, dec->d + i, (size_t)(dec->len - i));
        dec->len -= i;
        dec->point -= i;
    }
    while (dec->len > 0 && dec->d[dec->len - 1] == '0')
        dec->len--;
}

/*
 * Keeps the first r significant digits, rounding half to even. Because trailing zeros
 * are stripped, any digit after d[r] means "more than half". r <= 0 rounds the whole
 * value against one unit at position r (a result of zero sets len to 0).
 */
static void round_decimal(struct decimal *dec, long r)
{
    int up;

    if (dec->len == 0 || r >= dec->len)
        return;
    if (r < 0) {
        dec->len = 0; /* below half a unit: rounds to zero */
        return;
    }
    {
        char rd = dec->d[r];
        int more = dec->len > r + 1;
        int odd = r > 0 && ((dec->d[r - 1] - '0') & 1);

        up = rd > '5' || (rd == '5' && (more || odd));
    }
    dec->len = (int)r;
    if (up) {
        int i = (int)r - 1;

        while (i >= 0 && dec->d[i] == '9')
            i--;
        if (i < 0) {
            dec->d[0] = '1';
            dec->len = 1;
            dec->point++;
        } else {
            dec->d[i]++;
            dec->len = i + 1;
        }
    }
    while (dec->len > 0 && dec->d[dec->len - 1] == '0')
        dec->len--;
}

static void add_seg(struct float_out *o, const char *p, size_t n, char fill)
{
    if (n == 0 || o->nseg >= SLOP_MAX_SEGS)
        return;
    o->seg[o->nseg].p = p;
    o->seg[o->nseg].n = n;
    o->seg[o->nseg].fill = fill;
    o->nseg++;
}

/* Digit at position i of the rounded value (0 = first significant digit). */
static char digit_at(const struct decimal *dec, long i)
{
    return i >= 0 && i < dec->len ? dec->d[i] : '0';
}

/* Writes the exponent suffix: marker, sign, at least min_digits decimal digits. */
static void put_exponent(struct float_out *o, char marker, int value, int min_digits)
{
    char rev[6];
    int n = 0;
    int len = 0;
    unsigned int v = value < 0 ? (unsigned int)-value : (unsigned int)value;

    o->exp[len++] = marker;
    o->exp[len++] = value < 0 ? '-' : '+';
    do {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    while (n < min_digits)
        rev[n++] = '0';
    while (n > 0)
        o->exp[len++] = rev[--n];
    o->exp[len] = '\0';
}

/*
 * Lays out [prefix][lead][point][frac][frac zeros][exp] from already-filled buffers.
 * nfrac explicit digits are in o->frac, zeros more follow them.
 */
static void layout(struct float_out *o, size_t nprefix, size_t nlead, int point,
                   size_t nfrac, size_t zeros)
{
    /* The prefix is always segment 0, even when empty: the '0' flag pads at index 1,
     * right before the leading digits. */
    o->seg[0].p = o->prefix;
    o->seg[0].n = nprefix;
    o->seg[0].fill = 0;
    o->nseg = 1;
    add_seg(o, o->lead, nlead, 0);
    if (point)
        add_seg(o, ".", 1, 0);
    add_seg(o, o->frac, nfrac, 0);
    add_seg(o, NULL, zeros, '0');
    add_seg(o, o->exp, strlen(o->exp), 0);
}

/* %f with precision p of an already-rounded value: digits up to position point + p. */
static void put_fixed(struct float_out *o, const struct decimal *dec, size_t nprefix,
                      long p, int hash, int strip)
{
    size_t nlead = 0;
    size_t nfrac = 0;
    long explicit_end;
    long i;

    if (dec->len > 0 && dec->point > 0) {
        for (i = 0; i < dec->point; i++)
            o->lead[nlead++] = digit_at(dec, i);
    } else {
        o->lead[nlead++] = '0';
    }

    /* Explicit fraction digits run to the last significant digit (at most 1074
     * places after the point); the rest of the precision is zero fill. The caller
     * rounded at point + p, so no digit lies beyond the precision. */
    explicit_end = dec->len > 0 ? dec->len : dec->point;
    for (i = dec->point; i < explicit_end; i++)
        o->frac[nfrac++] = digit_at(dec, i);

    if (strip) {
        while (nfrac > 0 && o->frac[nfrac - 1] == '0')
            nfrac--;
        o->exp[0] = '\0';
        layout(o, nprefix, nlead, nfrac > 0 || hash, nfrac, 0);
        return;
    }
    o->exp[0] = '\0';
    layout(o, nprefix, nlead, p > 0 || hash, nfrac, (size_t)(p - (long)nfrac));
}

/* %e with precision p of an already-rounded value. */
static void put_expo(struct float_out *o, const struct decimal *dec, size_t nprefix,
                     long p, int hash, int strip, char marker)
{
    size_t nfrac = 0;
    long i;

    o->lead[0] = digit_at(dec, 0);
    for (i = 1; i < dec->len && i <= p; i++)
        o->frac[nfrac++] = dec->d[i];
    if (strip) {
        while (nfrac > 0 && o->frac[nfrac - 1] == '0')
            nfrac--;
    }
    put_exponent(o, marker, dec->len > 0 ? dec->point - 1 : 0, 2);
    layout(o, nprefix, 1, (strip ? nfrac > 0 : p > 0) || hash, nfrac,
           strip ? 0 : (size_t)(p - (long)nfrac));
}

/* %a: hexadecimal mantissa, binary exponent. */
static void put_hex(struct float_out *o, unsigned int biased, unsigned long frac52,
                    size_t nprefix, long p, int hash, int upper)
{
    const char *hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    unsigned long lead;
    unsigned long frac = frac52;
    int ndig = 13;
    int e;
    size_t nfrac = 0;
    size_t zeros = 0;
    int i;

    if (biased == 0) {
        lead = 0;
        e = frac52 == 0 ? 0 : -1022; /* zero prints as 0x0p+0 */
    } else {
        lead = 1;
        e = (int)biased - 1023;
    }

    if (p >= 0 && p < 13) {
        /* Round the 4 * (13 - p) dropped bits half to even. */
        unsigned int shift = 4u * (unsigned int)(13 - p);
        unsigned long full = (lead << 52) | frac;
        unsigned long q = full >> shift;
        unsigned long rem = full & ((1UL << shift) - 1);
        unsigned long half = 1UL << (shift - 1);

        if (rem > half || (rem == half && (q & 1)))
            q++;
        ndig = (int)p;
        lead = q >> (4 * ndig);
        frac = q & ((1UL << (4 * ndig)) - 1);
    } else if (p < 0) {
        /* Default: exactly as many digits as the value needs. */
        while (ndig > 0 && (frac & 0xf) == 0) {
            frac >>= 4;
            ndig--;
        }
    } else {
        zeros = (size_t)(p - 13);
    }

    o->lead[0] = hex[lead];
    for (i = ndig - 1; i >= 0; i--)
        o->frac[nfrac++] = hex[(frac >> (4 * i)) & 0xf];
    put_exponent(o, upper ? 'P' : 'p', e, 1);
    layout(o, nprefix, 1, nfrac > 0 || zeros > 0 || hash, nfrac, zeros);
}

void slop_format_double(const struct spec *sp, double value, struct float_out *o)
{
    unsigned long bits;
    unsigned int biased;
    unsigned long frac52;
    int upper = sp->conv == 'F' || sp->conv == 'E' || sp->conv == 'G' || sp->conv == 'A';
    int hash = (sp->flags & FL_HASH) != 0;
    long p = sp->precision;
    size_t nprefix = 0;
    struct decimal dec;

    memcpy(&bits, &value, sizeof bits);
    biased = (unsigned int)((bits >> 52) & 0x7ff);
    frac52 = bits & ((1UL << 52) - 1);

    if (bits >> 63)
        o->prefix[nprefix++] = '-';
    else if (sp->flags & FL_PLUS)
        o->prefix[nprefix++] = '+';
    else if (sp->flags & FL_SPACE)
        o->prefix[nprefix++] = ' ';

    o->zero_ok = (sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS);

    if (biased == 0x7ff) {
        /* Infinity and NaN: never zero padded, '#' and precision do not apply. */
        const char *text = frac52 != 0 ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");

        memcpy(o->lead, text, 3);
        o->exp[0] = '\0';
        o->zero_ok = 0;
        layout(o, nprefix, 3, 0, 0, 0);
        return;
    }

    if (sp->conv == 'a' || sp->conv == 'A') {
        o->prefix[nprefix++] = '0';
        o->prefix[nprefix++] = upper ? 'X' : 'x';
        put_hex(o, biased, frac52, nprefix, p, hash, upper);
        return;
    }

    if (biased == 0)
        exact_decimal(frac52, -1074, &dec);
    else
        exact_decimal(frac52 | (1UL << 52), (int)biased - 1075, &dec);

    if (p < 0)
        p = 6;

    switch (sp->conv) {
    case 'f':
    case 'F':
        round_decimal(&dec, (long)dec.point + p);
        put_fixed(o, &dec, nprefix, p, hash, 0);
        break;
    case 'e':
    case 'E':
        round_decimal(&dec, p + 1);
        put_expo(o, &dec, nprefix, p, hash, 0, upper ? 'E' : 'e');
        break;
    default: { /* g G */
        long x;

        if (p == 0)
            p = 1;
        /* Both styles show p significant digits, so one rounding serves either. */
        round_decimal(&dec, p);
        x = dec.len > 0 ? dec.point - 1 : 0;
        if (p > x && x >= -4)
            put_fixed(o, &dec, nprefix, p - 1 - x, hash, !hash);
        else
            put_expo(o, &dec, nprefix, p - 1, hash, !hash, upper ? 'E' : 'e');
        break;
    }
    }
}
