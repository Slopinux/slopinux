/*
 * Diagnostics and allocation helpers. Every diagnostic is one line
 * `FILE:LINE: error: MESSAGE` (the presumed location after #line). An error lets the
 * preprocessor continue so that later errors are reported too; a fatal error, the
 * memory limit and the PP_MAX_ERRORS-th error stop it: every token reader then
 * returns end of input.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "pp.h"

/* Kinds of report(). */
enum { R_ERROR, R_FATAL, R_UNSUPPORTED };

static void report(struct pp *pp, const char *file, unsigned line, int kind,
                   const char *fmt, va_list ap)
{
    char msg[512];

    if (pp->fatal)
        return; /* the first fatal error ends the output */
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    if (pp->diag != NULL) {
        const char *what = kind == R_UNSUPPORTED ? "error: not supported yet" : "error";

        if (file != NULL)
            (void)fprintf(pp->diag, "%s:%u: %s: %s\n", file, line, what, msg);
        else
            (void)fprintf(pp->diag, "slopcc: %s: %s\n", what, msg);
    }
    if (kind == R_UNSUPPORTED) {
        /* Recovery after these is exact, so they do not count towards PP_MAX_ERRORS;
         * they have their own limit. */
        pp->errors++;
        pp->unsupported++;
        if (pp->unsupported >= PP_MAX_UNSUPPORTED) {
            if (pp->diag != NULL)
                (void)fprintf(pp->diag, "slopcc: error: too many unsupported constructs "
                              "(%d), stopping\n", pp->unsupported);
            pp->fatal = 1;
        }
        return;
    }
    pp->errors++;
    if (kind == R_FATAL) {
        pp->fatal = 1;
    } else if (pp->errors - pp->unsupported >= PP_MAX_ERRORS) {
        if (pp->diag != NULL)
            (void)fprintf(pp->diag, "slopcc: error: too many errors (%d), stopping\n",
                          pp->errors - pp->unsupported);
        pp->fatal = 1;
    }
}

static void here(const struct pp *pp, const char **file, unsigned *line)
{
    if (pp->depth == 0) {
        *file = NULL;
        *line = 0;
    } else {
        struct lexer *lx = &pp->files[pp->depth - 1];

        *file = lx->name;
        *line = (unsigned)((long)lexer_line(lx, lx->pos) + lx->line_adjust);
    }
}

void pp_error_at(struct pp *pp, const char *file, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(pp, file, line, R_ERROR, fmt, ap);
    va_end(ap);
}

void pp_fatal_at(struct pp *pp, const char *file, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(pp, file, line, R_FATAL, fmt, ap);
    va_end(ap);
}

void pp_error_tok(struct pp *pp, const struct tok *t, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(pp, t->file, t->line, R_ERROR, fmt, ap);
    va_end(ap);
}

void pp_fatal_tok(struct pp *pp, const struct tok *t, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(pp, t->file, t->line, R_FATAL, fmt, ap);
    va_end(ap);
}

void pp_unsupported_tok(struct pp *pp, const struct tok *t, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(pp, t->file, t->line, R_UNSUPPORTED, fmt, ap);
    va_end(ap);
}

void pp_error_here(struct pp *pp, const char *fmt, ...)
{
    const char *file;
    unsigned line;
    va_list ap;

    here(pp, &file, &line);
    va_start(ap, fmt);
    report(pp, file, line, R_ERROR, fmt, ap);
    va_end(ap);
}

void pp_fatal_here(struct pp *pp, const char *fmt, ...)
{
    const char *file;
    unsigned line;
    va_list ap;

    here(pp, &file, &line);
    va_start(ap, fmt);
    report(pp, file, line, R_FATAL, fmt, ap);
    va_end(ap);
}

void *pp_alloc(struct pp *pp, size_t size)
{
    void *p;

    if (pp->fatal)
        return NULL;
    p = cc_arena_alloc(&pp->arena, size);
    if (p == NULL)
        pp_fatal_here(pp, "memory limit of %lu bytes exceeded",
                      (unsigned long)pp->arena.limit);
    return p;
}

char *pp_strndup(struct pp *pp, const char *s, size_t len)
{
    char *p;

    if (len == (size_t)-1) {
        pp_fatal_here(pp, "string too long");
        return NULL;
    }
    p = pp_alloc(pp, len + 1);
    if (p == NULL)
        return NULL;
    memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

struct tok *pp_new_tok(struct pp *pp, const struct tok *from)
{
    struct tok *t = pp_alloc(pp, sizeof *t);

    if (t == NULL)
        return NULL;
    if (from != NULL) {
        *t = *from;
    } else {
        memset(t, 0, sizeof *t);
    }
    t->next = NULL;
    return t;
}

int buf_append(struct pp *pp, struct cc_buf *buf, const char *s, size_t len)
{
    if (len > buf->cap - buf->len) {
        size_t cap = buf->cap < 256 ? 256 : buf->cap;
        char *data;

        while (cap - buf->len < len) {
            if (cap > (size_t)-1 / 2) {
                pp_fatal_here(pp, "output too large");
                return -1;
            }
            cap *= 2;
        }
        data = pp_alloc(pp, cap);
        if (data == NULL)
            return -1;
        if (buf->len != 0)
            memcpy(data, buf->data, buf->len);
        buf->data = data;
        buf->cap = cap;
    }
    if (len != 0)
        memcpy(buf->data + buf->len, s, len);
    buf->len += len;
    return 0;
}

int buf_putc(struct pp *pp, struct cc_buf *buf, char c)
{
    return buf_append(pp, buf, &c, 1);
}

/*
 * Appends file name `name` as the inside of a string literal: '"' and '\\' get a
 * backslash, control bytes and DEL become three-digit octal escapes, and so does a '?'
 * after a '?' and before a trigraph character (a line splice can make such a name),
 * which would otherwise read back as a trigraph. Used for #line markers and __FILE__;
 * do_line() in directive.c reads these escapes back.
 */
int buf_append_file_name(struct pp *pp, struct cc_buf *buf, const char *name)
{
    size_t i;

    for (i = 0; name[i] != '\0'; i++) {
        unsigned char c = (unsigned char)name[i];
        int rc;

        if (c == '"' || c == '\\') {
            char esc[2] = { '\\', (char)c };

            rc = buf_append(pp, buf, esc, 2);
        } else if (c < 0x20 || c == 0x7f ||
                   (c == '?' && i > 0 && name[i - 1] == '?' && pp_trigraph_char(name[i + 1]))) {
            char esc[4] = { '\\', (char)('0' + (c >> 6)), (char)('0' + ((c >> 3) & 7)),
                            (char)('0' + (c & 7)) };

            rc = buf_append(pp, buf, esc, 4);
        } else {
            rc = buf_append(pp, buf, name + i, 1);
        }
        if (rc < 0)
            return -1;
    }
    return 0;
}
