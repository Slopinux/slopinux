/*
 * printf family (C17 7.21.6, POSIX fprintf(3p)). Supported subset and limits in
 * <stdio.h> and D-015.
 *
 * Each call validates the whole format first, so an unsupported or malformed
 * conversion fails with EINVAL before any byte is produced. The second pass formats
 * into a sink: a stream, a bounded buffer (snprintf) or an unbounded one (sprintf).
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "stdio-impl.h"

#define INT_MAX_VALUE 2147483647

/* Flags. */
#define FL_MINUS 0x01u
#define FL_PLUS  0x02u
#define FL_SPACE 0x04u
#define FL_HASH  0x08u
#define FL_ZERO  0x10u

enum length { LEN_NONE, LEN_HH, LEN_H, LEN_L, LEN_LL, LEN_J, LEN_Z, LEN_T };

struct spec {
    unsigned int flags;
    int width;      /* from digits; -1 when '*' */
    int precision;  /* -1 when absent; -2 when '*' */
    enum length length;
    char conv;
};

struct sink {
    FILE *stream;   /* when non-NULL, output goes here */
    char *buf;      /* otherwise here */
    size_t cap;     /* bytes available in buf, including the final NUL */
    int bounded;    /* 0 for sprintf: buf is assumed large enough */
    size_t total;   /* bytes produced so far, written or not */
    int failed;     /* the stream reported an error */
};

static void emit(struct sink *s, const char *p, size_t n)
{
    if (n == 0)
        return;
    if (s->stream != NULL) {
        if (!s->failed && slop_stdio_write(s->stream, p, n) != n)
            s->failed = 1;
    } else if (!s->bounded) {
        memcpy(s->buf + s->total, p, n);
    } else if (s->total < s->cap) {
        size_t room = s->cap - 1 - s->total; /* keep one byte for the NUL */

        memcpy(s->buf + s->total, p, n < room ? n : room);
    }
    /* total only grows by at most INT_MAX per conversion (validated widths and
     * precisions), and the caller stops once it passes INT_MAX: no wrap. */
    s->total += n;
}

static void emit_repeat(struct sink *s, char c, size_t n)
{
    char chunk[32];

    if (s->stream == NULL) {
        /* Buffer sinks: fill what fits directly, count the rest. */
        size_t fit = n;

        if (s->bounded)
            fit = s->total + 1 < s->cap ? s->cap - 1 - s->total : 0;
        if (fit > n)
            fit = n;
        if (fit != 0)
            memset(s->buf + s->total, c, fit);
        s->total += n;
        return;
    }
    memset(chunk, c, sizeof chunk);
    while (n > 0 && !s->failed) {
        size_t step = n < sizeof chunk ? n : sizeof chunk;

        emit(s, chunk, step);
        n -= step;
    }
    if (n > 0)
        s->total += n;
}

/* Reads a decimal number at *pp; -1 if it exceeds INT_MAX. */
static int parse_number(const char **pp)
{
    const char *p = *pp;
    int value = 0;

    while (*p >= '0' && *p <= '9') {
        int digit = *p - '0';

        if (value > (INT_MAX_VALUE - digit) / 10)
            return -1;
        value = value * 10 + digit;
        p++;
    }
    *pp = p;
    return value;
}

/*
 * Parses one conversion specification; *pp points just after the '%' and is
 * advanced past the conversion character. Returns 0, or an errno value.
 */
static int parse_spec(const char **pp, struct spec *sp)
{
    const char *p = *pp;

    sp->flags = 0;
    sp->width = 0;
    sp->precision = -1;
    sp->length = LEN_NONE;

    for (;; p++) {
        if (*p == '-')
            sp->flags |= FL_MINUS;
        else if (*p == '+')
            sp->flags |= FL_PLUS;
        else if (*p == ' ')
            sp->flags |= FL_SPACE;
        else if (*p == '#')
            sp->flags |= FL_HASH;
        else if (*p == '0')
            sp->flags |= FL_ZERO;
        else
            break;
    }

    if (*p == '*') {
        sp->width = -1;
        p++;
    } else {
        sp->width = parse_number(&p);
        if (sp->width < 0)
            return EOVERFLOW;
    }

    if (*p == '.') {
        p++;
        if (*p == '*') {
            sp->precision = -2;
            p++;
        } else {
            sp->precision = parse_number(&p);
            if (sp->precision < 0)
                return EOVERFLOW;
        }
    }

    switch (*p) {
    case 'h':
        p++;
        sp->length = LEN_H;
        if (*p == 'h') {
            sp->length = LEN_HH;
            p++;
        }
        break;
    case 'l':
        p++;
        sp->length = LEN_L;
        if (*p == 'l') {
            sp->length = LEN_LL;
            p++;
        }
        break;
    case 'j':
        sp->length = LEN_J;
        p++;
        break;
    case 'z':
        sp->length = LEN_Z;
        p++;
        break;
    case 't':
        sp->length = LEN_T;
        p++;
        break;
    default:
        break;
    }

    sp->conv = *p;
    switch (*p) {
    case 'd': case 'i': case 'u': case 'o': case 'x': case 'X':
        break;
    case 'c': case 's': case 'p':
        if (sp->length != LEN_NONE)
            return EINVAL; /* wide characters and %hp are not supported */
        break;
    case '%':
        /* Only the bare "%%" is a valid specification. */
        if (p != *pp)
            return EINVAL;
        break;
    default:
        return EINVAL; /* floating point, %n, %L..., unknown or end of string */
    }
    *pp = p + 1;
    return 0;
}

static int validate(const char *format)
{
    const char *p = format;
    struct spec sp;

    while (*p != '\0') {
        if (*p++ != '%')
            continue;
        {
            int err = parse_spec(&p, &sp);

            if (err != 0)
                return err;
        }
    }
    return 0;
}

static void emit_padded(struct sink *s, const struct spec *sp, const char *p, size_t n)
{
    size_t pad = (size_t)sp->width > n ? (size_t)sp->width - n : 0;

    if (!(sp->flags & FL_MINUS))
        emit_repeat(s, ' ', pad);
    emit(s, p, n);
    if (sp->flags & FL_MINUS)
        emit_repeat(s, ' ', pad);
}

static void emit_integer(struct sink *s, const struct spec *sp, unsigned long long mag,
                         int negative)
{
    static const char lower[] = "0123456789abcdef";
    static const char upper[] = "0123456789ABCDEF";
    const char *digitset = sp->conv == 'X' ? upper : lower;
    unsigned int base = 10;
    char digits[24]; /* 22 octal digits cover 64 bits */
    size_t ndigits = 0;
    char prefix[2];
    size_t nprefix = 0;
    size_t zeros = 0;
    size_t body;
    size_t width = (size_t)sp->width;
    int precision = sp->precision;

    if (sp->conv == 'o')
        base = 8;
    else if (sp->conv == 'x' || sp->conv == 'X' || sp->conv == 'p')
        base = 16;

    if (precision < 0)
        precision = 1;
    while (mag != 0) {
        digits[sizeof digits - 1 - ndigits] = digitset[mag % base];
        mag /= base;
        ndigits++;
    }
    /* Value 0 has one digit, unless the precision is explicitly 0. */
    if (ndigits == 0 && precision != 0) {
        digits[sizeof digits - 1] = '0';
        ndigits = 1;
    }
    if ((size_t)precision > ndigits)
        zeros = (size_t)precision - ndigits;

    if (sp->conv == 'd' || sp->conv == 'i') {
        if (negative)
            prefix[nprefix++] = '-';
        else if (sp->flags & FL_PLUS)
            prefix[nprefix++] = '+';
        else if (sp->flags & FL_SPACE)
            prefix[nprefix++] = ' ';
    } else if (sp->conv == 'o' && (sp->flags & FL_HASH)) {
        /* '#' with o: the first digit is a zero. */
        if (zeros == 0 && (ndigits == 0 || digits[sizeof digits - ndigits] != '0'))
            zeros = 1;
    } else if (sp->conv == 'p' ||
               ((sp->conv == 'x' || sp->conv == 'X') && (sp->flags & FL_HASH) &&
                ndigits != 0 && digits[sizeof digits - ndigits] != '0')) {
        prefix[nprefix++] = '0';
        prefix[nprefix++] = sp->conv == 'X' ? 'X' : 'x';
    }

    body = nprefix + zeros + ndigits;
    /* '0' pads with zeros after the sign/prefix, unless '-' or a precision is given. */
    if ((sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS) && sp->precision < 0 &&
        width > body) {
        zeros += width - body;
        body = width;
    }

    if (!(sp->flags & FL_MINUS) && width > body)
        emit_repeat(s, ' ', width - body);
    emit(s, prefix, nprefix);
    emit_repeat(s, '0', zeros);
    emit(s, digits + sizeof digits - ndigits, ndigits);
    if ((sp->flags & FL_MINUS) && width > body)
        emit_repeat(s, ' ', width - body);
}

static int format(struct sink *s, const char *fmt, va_list ap)
{
    const char *p = fmt;
    int err = validate(fmt);

    if (err != 0) {
        errno = err;
        return -1;
    }

    while (*p != '\0') {
        const char *start = p;
        struct spec sp;

        while (*p != '\0' && *p != '%')
            p++;
        emit(s, start, (size_t)(p - start));
        if (*p == '\0')
            break;
        p++;
        (void)parse_spec(&p, &sp); /* validated above */

        if (sp.width == -1) {
            int w = va_arg(ap, int);

            if (w < 0) {
                if (w == -INT_MAX_VALUE - 1) {
                    errno = EOVERFLOW;
                    return -1;
                }
                sp.flags |= FL_MINUS;
                w = -w;
            }
            sp.width = w;
        }
        if (sp.precision == -2) {
            int prec = va_arg(ap, int);

            sp.precision = prec < 0 ? -1 : prec; /* negative: as if omitted */
        }

        switch (sp.conv) {
        case '%':
            emit(s, "%", 1);
            break;
        case 'c': {
            char c = (char)va_arg(ap, int);

            emit_padded(s, &sp, &c, 1);
            break;
        }
        case 's': {
            const char *str = va_arg(ap, const char *);
            size_t n = 0;

            if (str == NULL)
                str = "(null)";
            /* With a precision the array need not be terminated: never read past it. */
            while ((sp.precision < 0 || n < (size_t)sp.precision) && str[n] != '\0')
                n++;
            emit_padded(s, &sp, str, n);
            break;
        }
        case 'p':
            emit_integer(s, &sp, (unsigned long long)(unsigned long)va_arg(ap, void *), 0);
            break;
        case 'd':
        case 'i': {
            long long v;

            switch (sp.length) {
            case LEN_HH:
                v = (signed char)va_arg(ap, int);
                break;
            case LEN_H:
                v = (short)va_arg(ap, int);
                break;
            case LEN_NONE:
                v = va_arg(ap, int);
                break;
            case LEN_LL:
                v = va_arg(ap, long long);
                break;
            default: /* l, and j z t, whose types are long on x86_64 */
                v = va_arg(ap, long);
                break;
            }
            /* Negate in unsigned arithmetic so LLONG_MIN does not overflow. */
            emit_integer(s, &sp, v < 0 ? 0ULL - (unsigned long long)v
                                       : (unsigned long long)v, v < 0);
            break;
        }
        default: { /* u o x X */
            unsigned long long v;

            switch (sp.length) {
            case LEN_HH:
                v = (unsigned char)va_arg(ap, unsigned int);
                break;
            case LEN_H:
                v = (unsigned short)va_arg(ap, unsigned int);
                break;
            case LEN_NONE:
                v = va_arg(ap, unsigned int);
                break;
            case LEN_LL:
                v = va_arg(ap, unsigned long long);
                break;
            default: /* l, and j z t, whose unsigned types are unsigned long */
                v = va_arg(ap, unsigned long);
                break;
            }
            emit_integer(s, &sp, v, 0);
            break;
        }
        }

        if (s->total > (size_t)INT_MAX_VALUE) {
            errno = EOVERFLOW;
            return -1;
        }
    }

    if (s->failed)
        return -1; /* errno set by the failed write */
    if (s->total > (size_t)INT_MAX_VALUE) {
        errno = EOVERFLOW;
        return -1;
    }
    return (int)s->total;
}

/* Terminates a buffer sink's output. */
static void terminate(struct sink *s)
{
    if (!s->bounded)
        s->buf[s->total] = '\0';
    else if (s->cap > 0)
        s->buf[s->total < s->cap ? s->total : s->cap - 1] = '\0';
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct sink s = {NULL, buf, size, 1, 0, 0};
    int ret = format(&s, fmt, ap);

    if (ret < 0)
        s.total = 0; /* never terminate past what is known to fit */
    terminate(&s);
    return ret;
}

int vsprintf(char *buf, const char *fmt, va_list ap)
{
    struct sink s = {NULL, buf, 0, 0, 0, 0};
    int ret = format(&s, fmt, ap);

    if (ret >= 0)
        terminate(&s);
    else
        buf[0] = '\0';
    return ret;
}

int vfprintf(FILE *stream, const char *fmt, va_list ap)
{
    struct sink s = {stream, NULL, 0, 0, 0, 0};

    return format(&s, fmt, ap);
}

int vprintf(const char *fmt, va_list ap)
{
    return vfprintf(stdout, fmt, ap);
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return ret;
}

int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vsprintf(buf, fmt, ap);
    va_end(ap);
    return ret;
}

int fprintf(FILE *stream, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vfprintf(stream, fmt, ap);
    va_end(ap);
    return ret;
}

int printf(const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return ret;
}
