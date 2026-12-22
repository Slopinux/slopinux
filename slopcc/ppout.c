/*
 * The -E output: the preprocessed translation unit as text (docs/slopcc/README.md).
 *
 * A source line (a logical line: splices and multi-line macro invocations included)
 * becomes one output line. With line markers, a jump of up to 8 lines is written as
 * empty lines and anything else as `#line N "FILE"`, so a later pass reports the
 * original locations; without them (-P) only lines that have tokens are written.
 * Tokens are separated by one space where the source had white space, and wherever
 * writing them together would change how they are lexed again. Pragmas are written
 * as `#pragma ...` lines.
 *
 * The output reads back as the same tokens: a stray '\' token at the end of a line is
 * followed by an empty comment, which keeps the new-line from becoming a line splice;
 * tokens that would form a trigraph across their boundary are separated; inside a
 * literal, a "??" before a trigraph character (a line splice can make one after
 * phase 1) is written "?\?", which has the same value (put_text); file names in
 * markers are escaped as do_line() in directive.c accepts them; a '#' produced by
 * macro replacement at the start of a source line is kept on the current output line.
 * The one case that cannot be written so that it reads back the same is such a '#'
 * when no output line is open (at the very start of the output, or right after a
 * #pragma line): pp_write_text() then returns 1 instead of 0. GCC writes such a '#'
 * at the start of a line in every case.
 */

#include <stdio.h>
#include <string.h>

#include "pp.h"

struct writer {
    struct pp *pp;
    struct cc_buf *out;
    int markers;
    int at_bol;           /* nothing written on the current output line */
    int last_backslash;   /* the last token written is a stray '\' */
    int hash_at_bol;      /* a '#' from macro replacement had to start a line */
    const char *file;     /* presumed file of the current output line */
    unsigned line;
};

static int put(struct writer *w, const char *s, size_t len)
{
    return buf_append(w->pp, w->out, s, len);
}

/* Ends the current output line. */
static int end_line(struct writer *w)
{
    if (w->last_backslash && put(w, "/**/", 4) < 0)
        return -1;
    w->last_backslash = 0;
    w->at_bol = 1;
    return put(w, "\n", 1);
}

static int newline(struct writer *w)
{
    w->line++;
    return end_line(w);
}

static int marker(struct writer *w, const char *file, unsigned line)
{
    char num[32];
    int n;

    if (!w->at_bol && end_line(w) < 0)
        return -1;
    n = snprintf(num, sizeof num, "#line %u \"", line);
    if (n < 0 || put(w, num, (size_t)n) < 0 || buf_append_file_name(w->pp, w->out, file) < 0 ||
        put(w, "\"\n", 2) < 0)
        return -1;
    w->at_bol = 1;
    w->file = file;
    w->line = line;
    return 0;
}

/* 1 if writing `t` right after the current output line would form a trigraph across
 * the boundary (`?` `?` `=` written as `??=` would read back as `#`). */
static int forms_trigraph(const struct writer *w, const struct tok *t)
{
    const struct cc_buf *o = w->out;
    char a = o->len >= 2 ? o->data[o->len - 2] : '\0';
    char b = o->len >= 1 ? o->data[o->len - 1] : '\0';
    char c = t->len >= 1 ? t->text[0] : '\0';
    char d = t->len >= 2 ? t->text[1] : '\0';

    return (a == '?' && b == '?' && pp_trigraph_char(c)) ||
           (b == '?' && c == '?' && pp_trigraph_char(d));
}

/*
 * Writes `s` (a token's spelling or a pragma body) so that phase 1 does not change it
 * when the output is read again. A line splice can bring "??" next to a trigraph
 * character after phase 1 (C17 5.1.1.2), so a token may contain one. Inside a string
 * literal or character constant the second '?' is written as the escape sequence "\?"
 * (C17 6.4.4.4), which has the same value; outside a literal (only in a pragma body,
 * between '?' tokens) a space separates the two. Across the start of `s`,
 * forms_trigraph() decides.
 */
static int put_text(struct writer *w, const char *s, size_t len)
{
    size_t i, done = 0;
    char quote = 0;

    for (i = 0; i < len; i++) {
        char c = s[i];

        if (quote != 0 && c == '\\') {
            i++;
            continue;
        }
        if (quote != 0 && c == quote) {
            quote = 0;
        } else if (quote == 0 && (c == '"' || c == '\'')) {
            quote = c;
        } else if (c == '?' && i > 0 && s[i - 1] == '?' && i + 1 < len &&
                   pp_trigraph_char(s[i + 1])) {
            if (put(w, s + done, i - done) < 0 || put(w, quote != 0 ? "\\" : " ", 1) < 0)
                return -1;
            done = i;
        }
    }
    return put(w, s + done, len - done);
}

/* Starts a new output line for a token that starts a source line (TF_BOL) or comes
 * from another file; other tokens continue the current line, also after a line
 * splice or a multi-line macro invocation. */
static int sync_line(struct writer *w, const struct tok *t)
{
    int same_file = w->file != NULL && (w->file == t->file || strcmp(w->file, t->file) == 0);

    if (same_file && (t->flags & TF_BOL) == 0)
        return 0;
    /* A '#' (or '%:') that macro replacement put first on a source line would read
     * back as a directive (C17 6.10.3.4p3 says it is none): it stays on the current
     * output line, and its line's later tokens follow it. */
    if (!w->at_bol && t->kind == TK_PUNCT && t->punct == P_HASH)
        return 0;
    if (same_file && w->at_bol && w->line == t->line)
        return 0;
    if (!w->markers) {
        w->file = t->file;
        w->line = t->line;
        return w->at_bol ? 0 : end_line(w);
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

/*
 * 1 if macro replacement put `t` directly after `prev` so that they spell a pair the
 * lexer refuses in assembly source (D-214): a '$' after a name or number, or a literal
 * with a prefix after a '$'. A space between them would hide that from the user and
 * give the assembler other text than the source has.
 */
static int dollar_joined(const struct tok *prev, const struct tok *t)
{
    if ((t->flags & (TF_SPACE | TF_APART)) != 0)
        return 0;
    if (t->kind == TK_OTHER && t->text[0] == '$')
        return prev->kind == TK_IDENT || prev->kind == TK_NUMBER;
    return prev->kind == TK_OTHER && prev->text[0] == '$' &&
           (t->kind == TK_STRING || t->kind == TK_CHAR) && t->text[0] != '"' &&
           t->text[0] != '\'';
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
        if (w.at_bol && t->kind == TK_PUNCT && t->punct == P_HASH)
            w.hash_at_bol = 1;
        if (t->kind == TK_PRAGMA) {
            if (!w.at_bol && newline(&w) < 0)
                return -1;
            if (put(&w, "#pragma ", 8) < 0 || put_text(&w, t->text, t->len) < 0)
                return -1;
            w.last_backslash = t->len != 0 && t->text[t->len - 1] == '\\';
            if (newline(&w) < 0)
                return -1;
            prev = NULL;
            continue;
        }
        int apart = pp->assembly && prev != NULL &&
                    ((t->flags & TF_APART) || (prev->flags & TF_AFTER));
        if (pp->assembly && !apart && !w.at_bol && prev != NULL && dollar_joined(prev, t))
            pp_error_tok(pp, t, "'$' in an identifier is not supported");
        if (!w.at_bol && prev != NULL &&
            (apart || (t->flags & TF_SPACE) != 0 || would_paste(pp, prev, t) ||
             forms_trigraph(&w, t)) &&
            put(&w, " ", 1) < 0)
            return -1;
        if (put_text(&w, t->text, t->len) < 0)
            return -1;
        w.at_bol = 0;
        w.last_backslash = t->kind == TK_OTHER && t->len == 1 && t->text[0] == '\\';
        prev = t;
    }
    if (!w.at_bol && end_line(&w) < 0)
        return -1;
    if (pp->errors != 0)
        return -1;
    return w.hash_at_bol ? 1 : 0;
}
