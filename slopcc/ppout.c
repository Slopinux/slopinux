/*
 * The -E output: the preprocessed translation unit as text (docs/SLOPCC.md).
 *
 * A source line (a logical line: splices and multi-line macro invocations included)
 * becomes one output line. With line markers, a jump of up to 8 lines is written as
 * empty lines and anything else as `#line N "FILE"`, so a later pass reports the
 * original locations; without them (-P) only lines that have tokens are written. Tokens are separated by one space where the source had white space, and
 * wherever writing them together would change how they are lexed again.
 * Pragmas are written as `#pragma ...` lines.
 */

#include <stdio.h>
#include <string.h>

#include "pp.h"

struct writer {
    struct pp *pp;
    struct cc_buf *out;
    int markers;
    int at_bol;           /* nothing written on the current output line */
    const char *file;     /* presumed file of the current output line */
    unsigned line;
};

static int put(struct writer *w, const char *s, size_t len)
{
    return buf_append(w->pp, w->out, s, len);
}

static int newline(struct writer *w)
{
    w->at_bol = 1;
    w->line++;
    return put(w, "\n", 1);
}

static int marker(struct writer *w, const char *file, unsigned line)
{
    char num[32];
    size_t i;
    int n;

    if (!w->at_bol && put(w, "\n", 1) < 0)
        return -1;
    n = snprintf(num, sizeof num, "#line %u \"", line);
    if (n < 0 || put(w, num, (size_t)n) < 0)
        return -1;
    for (i = 0; file[i] != '\0'; i++) {
        if ((file[i] == '"' || file[i] == '\\') && put(w, "\\", 1) < 0)
            return -1;
        if (put(w, file + i, 1) < 0)
            return -1;
    }
    if (put(w, "\"\n", 2) < 0)
        return -1;
    w->at_bol = 1;
    w->file = file;
    w->line = line;
    return 0;
}

/* Starts a new output line for a token that starts a source line (TF_BOL) or comes
 * from another file; other tokens continue the current line, also after a line
 * splice or a multi-line macro invocation. */
static int sync_line(struct writer *w, const struct tok *t)
{
    int same_file = w->file != NULL && (w->file == t->file || strcmp(w->file, t->file) == 0);

    if (same_file && (t->flags & TF_BOL) == 0)
        return 0;
    if (same_file && w->at_bol && w->line == t->line)
        return 0;
    if (!w->markers) {
        w->file = t->file;
        w->line = t->line;
        if (!w->at_bol) {
            w->at_bol = 1;
            return put(w, "\n", 1);
        }
        return 0;
    }
    if (same_file && t->line > w->line && t->line - w->line <= 8) {
        if (!w->at_bol && newline(w) < 0)
            return -1;
        while (w->line < t->line) {
            if (newline(w) < 0)
                return -1;
        }
        return 0;
    }
    return marker(w, t->file, t->line);
}

int pp_write_text(struct pp *pp, struct cc_buf *out, int line_markers)
{
    struct writer w;
    const struct tok *prev = NULL;

    memset(&w, 0, sizeof w);
    w.pp = pp;
    w.out = out;
    w.markers = line_markers;
    w.at_bol = 1;
    for (;;) {
        struct tok *t = pp_next(pp);

        if (t->kind == TK_EOF)
            break;
        if (t->file == NULL)
            t->file = "";
        if (sync_line(&w, t) < 0)
            return -1;
        if (t->kind == TK_PRAGMA) {
            if (!w.at_bol && newline(&w) < 0)
                return -1;
            if (put(&w, "#pragma ", 8) < 0 || put(&w, t->text, t->len) < 0 ||
                newline(&w) < 0)
                return -1;
            prev = NULL;
            continue;
        }
        if (!w.at_bol && prev != NULL &&
            ((t->flags & TF_SPACE) != 0 || would_paste(pp, prev, t)) && put(&w, " ", 1) < 0)
            return -1;
        if (put(&w, t->text, t->len) < 0)
            return -1;
        w.at_bol = 0;
        prev = t;
    }
    if (!w.at_bol && put(&w, "\n", 1) < 0)
        return -1;
    return pp->errors != 0 ? -1 : 0;
}
