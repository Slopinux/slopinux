/*
 * printf family (C17 7.21.6, POSIX fprintf(3p)). Supported subset and limits in
 * <stdio.h> and D-015; floating point is in printf-float.c.
 *
 * Each call validates the whole format first, so an unsupported or malformed
 * conversion fails with EINVAL before any byte is produced. The second pass formats
 * into a sink: a stream, a bounded buffer (snprintf) or an unbounded one (sprintf).
 * Every conversion is laid out as segments whose total length is known before any of
 * it is written, so a result that would pass INT_MAX fails with EOVERFLOW first.
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "printf-impl.h"
#include "stdio-impl.h"

#define INT_MAX_VALUE 2147483647

struct sink {
    FILE *stream;   /* when non-NULL, output goes here */
    char *buf;      /* otherwise here */
    size_t cap;     /* bytes available in buf, including the final NUL */
    int bounded;    /* 0 for sprintf: buf is assumed large enough */
    size_t total;   /* bytes produced so far, written or not; never above INT_MAX */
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
    } else if (s->total + 1 < s->cap) {
        size_t room = s->cap - 1 - s->total; /* keep one byte for the NUL */

        memcpy(s->buf + s->total, p, n < room ? n : room);
    }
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
    s->total += n; /* left over only after a failed write */
}

/* Fails with EOVERFLOW if n more bytes would take the result past INT_MAX. */
static int reserve(struct sink *s, size_t n)
{
    if (n > (size_t)INT_MAX_VALUE - s->total) {
        errno = EOVERFLOW;
        return -1;
    }
    return 0;
}

/*
 * Writes one field: the segments, padded to the width. With zero_ok the padding is
 * zeros inserted before segment zero_at (after a sign or 0x prefix); otherwise spaces,
 * before the field or after it with '-'.
 */
static int emit_field(struct sink *s, const struct spec *sp, const struct seg *seg,
                      int nseg, int zero_ok, int zero_at)
{
    size_t body = 0;
    size_t pad;
    int i;

    /* Each segment is at most INT_MAX bytes and there are at most six. */
    for (i = 0; i < nseg; i++)
        body += seg[i].n;
    pad = (size_t)sp->width > body ? (size_t)sp->width - body : 0;
    if (reserve(s, body) != 0 || reserve(s, body + pad) != 0)
        return -1;

    if (!zero_ok && !(sp->flags & FL_MINUS))
        emit_repeat(s, ' ', pad);
    for (i = 0; i < nseg; i++) {
        if (zero_ok && i == zero_at)
            emit_repeat(s, '0', pad);
        if (seg[i].fill != 0)
            emit_repeat(s, seg[i].fill, seg[i].n);
        else
            emit(s, seg[i].p, seg[i].n);
    }
    if (zero_ok && zero_at >= nseg)
        emit_repeat(s, '0', pad);
    if (!zero_ok && (sp->flags & FL_MINUS))
        emit_repeat(s, ' ', pad);
    return 0;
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
    case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        /* 'l' has no effect on these (C17 7.21.6.1p7); others, and L, are rejected. */
        if (sp->length != LEN_NONE && sp->length != LEN_L)
            return EINVAL;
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
        return EINVAL; /* %n, %L..., unknown or end of string */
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

static int emit_integer(struct sink *s, const struct spec *sp, unsigned long long mag,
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
    int precision = sp->precision;
    struct seg seg[3];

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

    seg[0].p = prefix;
    seg[0].n = nprefix;
    seg[0].fill = 0;
    seg[1].p = NULL;
    seg[1].n = zeros;
    seg[1].fill = '0';
    seg[2].p = digits + sizeof digits - ndigits;
    seg[2].n = ndigits;
    seg[2].fill = 0;
    /* '0' pads after the sign/prefix, unless '-' or a precision is given. */
    return emit_field(s, sp, seg, 3,
                      (sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS) &&
                          sp->precision < 0,
                      1);
}

static int emit_text(struct sink *s, const struct spec *sp, const char *p, size_t n)
{
    struct seg seg;

    seg.p = p;
    seg.n = n;
    seg.fill = 0;
    return emit_field(s, sp, &seg, 1, 0, 0);
}

static int emit_double(struct sink *s, const struct spec *sp, double value)
{
    struct float_out out;

    slop_format_double(sp, value, &out);
    return emit_field(s, sp, out.seg, out.nseg, out.zero_ok, 1);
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
        int ret = 0;

        while (*p != '\0' && *p != '%')
            p++;
        if (reserve(s, (size_t)(p - start)) != 0)
            return -1;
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
            if (reserve(s, 1) != 0)
                return -1;
            emit(s, "%", 1);
            break;
        case 'c': {
            char c = (char)va_arg(ap, int);

            ret = emit_text(s, &sp, &c, 1);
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
            ret = emit_text(s, &sp, str, n);
            break;
        }
        case 'p':
            ret = emit_integer(s, &sp,
                               (unsigned long long)(unsigned long)va_arg(ap, void *), 0);
            break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
            ret = emit_double(s, &sp, va_arg(ap, double));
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
            ret = emit_integer(s, &sp, v < 0 ? 0ULL - (unsigned long long)v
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
            ret = emit_integer(s, &sp, v, 0);
            break;
        }
        }
        if (ret != 0)
            return -1; /* errno set by reserve */
    }

    if (s->failed)
        return -1; /* errno set by the failed write */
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

    slop_stream_lock(stream);
    int ret = format(&s, fmt, ap);
    slop_mutex_unlock(&stream->lock);
    return ret;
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
