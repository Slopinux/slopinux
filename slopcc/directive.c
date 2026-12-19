/*
 * Translation phase 4 (C17 6.10): the token source of the preprocessor. Tokens come
 * from a stack of files; lines starting with '#' are directives; groups excluded by
 * conditional inclusion are skipped. Also the public entry points of pp.h.
 *
 * Directives: #if #ifdef #ifndef #elif #else #endif #include #define #undef #line
 * #error #pragma and the null directive. Anything else, including GCC's #include_next,
 * #warning, #ident and line markers ("# 12"), is an error in a group that is
 * processed and ignored in a skipped group. Pragmas, from #pragma and from the
 * _Pragma operator (6.10.9), are passed on unchanged as TK_PRAGMA tokens when they are
 * one of the GCC diagnostic forms the sources use; any other pragma, #pragma once
 * included, is an error (pragma_accepted, docs/slopcc/README.md).
 *
 * Include guards: a file whose only content is one #ifndef NAME ... #endif group is
 * recorded with NAME; while NAME is defined, including the file again is skipped
 * without reading it (the result is the same as reading it).
 */

#include <errno.h>
#include <string.h>

#include "pp.h"

#define SHOWN 64
#define SHOW_TOK(t) (int)((t)->len > SHOWN ? SHOWN : (t)->len), (t)->text

enum directive {
    D_NULL, D_BAD, D_IF, D_IFDEF, D_IFNDEF, D_ELIF, D_ELSE, D_ENDIF,
    D_INCLUDE, D_DEFINE, D_UNDEF, D_LINE, D_ERROR, D_PRAGMA
};

static const struct {
    const char *name;
    int kind;
} directives[] = {
    { "if", D_IF }, { "ifdef", D_IFDEF }, { "ifndef", D_IFNDEF }, { "elif", D_ELIF },
    { "else", D_ELSE }, { "endif", D_ENDIF }, { "include", D_INCLUDE },
    { "define", D_DEFINE }, { "undef", D_UNDEF }, { "line", D_LINE },
    { "error", D_ERROR }, { "pragma", D_PRAGMA }
};

/* The definitions every translation unit starts with (docs/slopcc/README.md, "Predefined
 * macros"): the standard ones and the target macros Slopinux's headers use. The
 * values are those of GCC for x86_64 Linux with -std=c17 -ffreestanding, so that
 * code preprocesses the same with both compilers. __DATE__ and __TIME__ are fixed
 * (C17 6.10.8.1 allows that when the date is "not available") so that output stays
 * reproducible. The conditional feature macros of C17 6.10.8.3 say what slopcc does
 * not support: variable length arrays, <threads.h>, atomics, because there is no
 * <stdatomic.h> and _Atomic is supported only in part (D-200; all from 14c), and complex
 * types (from 14e). GCC does not define them. */
static const char predefined[] =
    "#define __STDC__ 1\n"
    "#define __STDC_VERSION__ 201710L\n"
    "#define __STDC_HOSTED__ 0\n"
    "#define __STDC_NO_ATOMICS__ 1\n"
    "#define __STDC_NO_COMPLEX__ 1\n"
    "#define __STDC_NO_THREADS__ 1\n"
    "#define __STDC_NO_VLA__ 1\n"
    "#define __DATE__ \"Jan  1 1970\"\n"
    "#define __TIME__ \"00:00:00\"\n"
    "#define __x86_64__ 1\n"
    "#define __x86_64 1\n"
    "#define __LP64__ 1\n"
    "#define _LP64 1\n"
    "#define __CHAR_BIT__ 8\n"
    "#define __ATOMIC_RELAXED 0\n"
    "#define __ATOMIC_CONSUME 1\n"
    "#define __ATOMIC_ACQUIRE 2\n"
    "#define __ATOMIC_RELEASE 3\n"
    "#define __ATOMIC_ACQ_REL 4\n"
    "#define __ATOMIC_SEQ_CST 5\n"
    "#define __INT8_TYPE__ signed char\n"
    "#define __INT16_TYPE__ short int\n"
    "#define __INT32_TYPE__ int\n"
    "#define __INT64_TYPE__ long int\n"
    "#define __UINT8_TYPE__ unsigned char\n"
    "#define __UINT16_TYPE__ short unsigned int\n"
    "#define __UINT32_TYPE__ unsigned int\n"
    "#define __UINT64_TYPE__ long unsigned int\n"
    "#define __INTPTR_TYPE__ long int\n"
    "#define __UINTPTR_TYPE__ long unsigned int\n"
    "#define __INTMAX_TYPE__ long int\n"
    "#define __UINTMAX_TYPE__ long unsigned int\n"
    "#define __SIZE_TYPE__ long unsigned int\n"
    "#define __PTRDIFF_TYPE__ long int\n"
    "#define __INT8_MAX__ 0x7f\n"
    "#define __INT16_MAX__ 0x7fff\n"
    "#define __INT32_MAX__ 0x7fffffff\n"
    "#define __INT64_MAX__ 0x7fffffffffffffffL\n"
    "#define __UINT8_MAX__ 0xff\n"
    "#define __UINT16_MAX__ 0xffff\n"
    "#define __UINT32_MAX__ 0xffffffffU\n"
    "#define __UINT64_MAX__ 0xffffffffffffffffUL\n"
    "#define __INTPTR_MAX__ 0x7fffffffffffffffL\n"
    "#define __UINTPTR_MAX__ 0xffffffffffffffffUL\n"
    "#define __INTMAX_MAX__ 0x7fffffffffffffffL\n"
    "#define __UINTMAX_MAX__ 0xffffffffffffffffUL\n"
    "#define __SIZE_MAX__ 0xffffffffffffffffUL\n"
    "#define __LONG_MAX__ 0x7fffffffffffffffL\n"
    "#define __INT8_C(c) c\n"
    "#define __INT16_C(c) c\n"
    "#define __INT32_C(c) c\n"
    "#define __INT64_C(c) c ## L\n"
    "#define __UINT8_C(c) c\n"
    "#define __UINT16_C(c) c\n"
    "#define __UINT32_C(c) c ## U\n"
    "#define __UINT64_C(c) c ## UL\n"
    "#define __INTMAX_C(c) c ## L\n"
    "#define __UINTMAX_C(c) c ## UL\n";

int pp_skipping(const struct pp *pp)
{
    return pp->nconds != 0 && pp->conds[pp->nconds - 1].state != COND_ACTIVE;
}

static struct lexer *top(struct pp *pp)
{
    return &pp->files[pp->depth - 1];
}

static void skip_line(struct pp *pp, struct lexer *lx)
{
    int tolerant = lx->tolerant;
    struct tok t;

    lx->tolerant = 1;
    do {
        if (lex_next(pp, lx, &t, 0) < 0)
            break;
    } while (t.kind != TK_NEWLINE && t.kind != TK_EOF);
    lx->tolerant = tolerant;
}

static void expect_newline(struct pp *pp, struct lexer *lx, const char *what)
{
    struct tok t;

    if (lex_next(pp, lx, &t, 0) < 0 || t.kind == TK_NEWLINE)
        return;
    pp_error_tok(pp, &t, "extra tokens at end of %s directive", what);
    skip_line(pp, lx);
}

/* The rest of the directive line as a token list (the new-line is consumed). */
struct tok *read_line(struct pp *pp, struct lexer *lx)
{
    struct tok *head = NULL, **tail = &head;

    for (;;) {
        struct tok t, *n;

        if (lex_next(pp, lx, &t, 0) < 0 || t.kind == TK_NEWLINE || t.kind == TK_EOF)
            return pp->fatal ? NULL : head;
        n = pp_new_tok(pp, &t);
        if (n == NULL)
            return NULL;
        *tail = n;
        tail = &n->next;
    }
}

/* The NAME of #ifdef/#ifndef; NULL after a diagnostic. */
static struct ident *read_macro_name(struct pp *pp, struct lexer *lx,
                                     const struct tok *dname, const char *what)
{
    struct tok t;

    if (lex_next(pp, lx, &t, 0) < 0)
        return NULL;
    if (t.kind == TK_NEWLINE) {
        pp_error_tok(pp, dname, "no macro name given in %s directive", what);
        return NULL;
    }
    if (t.kind != TK_IDENT) {
        pp_error_tok(pp, &t, "macro names must be identifiers");
        skip_line(pp, lx);
        return NULL;
    }
    expect_newline(pp, lx, what);
    return t.id;
}

static void do_conditional(struct pp *pp, struct lexer *lx, int kind,
                           const struct tok *dname, struct ident **guard)
{
    struct cond *c;
    int skipping = pp_skipping(pp);

    if (kind == D_IF || kind == D_IFDEF || kind == D_IFNDEF) {
        int v = 0;

        if (pp->nconds >= PP_MAX_IF_DEPTH) {
            pp_fatal_tok(pp, dname, "#if nested too deeply (limit %u)", PP_MAX_IF_DEPTH);
            return;
        }
        c = &pp->conds[pp->nconds];
        c->file = dname->file;
        c->line = dname->line;
        c->seen_else = 0;
        if (skipping) {
            c->state = COND_OUTER;
            pp->nconds++;
            skip_line(pp, lx);
            return;
        }
        if (kind == D_IF) {
            v = pp_eval_if(pp, read_line(pp, lx), dname);
        } else {
            struct ident *id = read_macro_name(pp, lx, dname,
                                               kind == D_IFDEF ? "#ifdef" : "#ifndef");

            if (id != NULL) {
                v = id->macro != NULL;
                if (kind == D_IFNDEF) {
                    v = !v;
                    *guard = id;
                }
            }
        }
        c->state = v ? COND_ACTIVE : COND_SEEKING;
        pp->nconds++;
        return;
    }

    if (pp->nconds == lx->cond_base) {
        pp_error_tok(pp, dname, "#%.*s without #if", SHOW_TOK(dname));
        skip_line(pp, lx);
        return;
    }
    c = &pp->conds[pp->nconds - 1];
    if (kind == D_ELIF) {
        if (c->seen_else) {
            pp_error_tok(pp, dname, "#elif after #else");
            skip_line(pp, lx);
            return;
        }
        if (c->state == COND_SEEKING) {
            lx->tolerant = 0;
            if (pp_eval_if(pp, read_line(pp, lx), dname))
                c->state = COND_ACTIVE;
        } else {
            if (c->state == COND_ACTIVE)
                c->state = COND_DONE;
            skip_line(pp, lx);
        }
    } else if (kind == D_ELSE) {
        int outer = c->state == COND_OUTER;

        if (c->seen_else) {
            pp_error_tok(pp, dname, "#else after #else");
            skip_line(pp, lx);
            return;
        }
        c->seen_else = 1;
        if (c->state == COND_ACTIVE)
            c->state = COND_DONE;
        else if (c->state == COND_SEEKING)
            c->state = COND_ACTIVE;
        if (outer)
            skip_line(pp, lx);
        else
            expect_newline(pp, lx, "#else");
    } else {
        int outer = c->state == COND_OUTER;

        pp->nconds--;
        if (outer)
            skip_line(pp, lx);
        else
            expect_newline(pp, lx, "#endif");
    }
}

/* Opens `path` for an include search; NULL if it is not there (search goes on) or
 * after a fatal error (pp->fatal set). */
static struct srcfile *try_open(struct pp *pp, const char *path, const struct tok *where)
{
    int err = 0;
    struct srcfile *src = src_load(pp, path, &err);

    if (src != NULL || pp->fatal || err == ENOENT || err == ENOTDIR)
        return src;
    if (src_error_text(err) != NULL)
        pp_fatal_tok(pp, where, "%s: %s", path, src_error_text(err));
    else if (err > 0)
        pp_fatal_tok(pp, where, "cannot open %s: %s", path, strerror(err));
    else
        pp_fatal_tok(pp, where, "cannot read %s", path);
    return NULL;
}

/* dir/name; NULL after a fatal diagnostic. */
static char *join_path(struct pp *pp, const char *dir, const char *name,
                       const struct tok *where)
{
    size_t dl = strlen(dir), nl = strlen(name);
    char *p;

    if (dl > (size_t)-1 / 4 || nl > (size_t)-1 / 4) {
        pp_fatal_tok(pp, where, "#include path too long");
        return NULL;
    }
    if (dl == 0)
        return pp_strndup(pp, name, nl);
    p = pp_alloc(pp, dl + nl + 2);
    if (p == NULL)
        return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static void push_lexer(struct pp *pp, struct srcfile *src)
{
    lexer_start(&pp->files[pp->depth], src, pp->nconds);
    pp->depth++;
}

/* C17 6.10.2: "..." searches the including file's directory, then the -I
 * directories; <...> searches the -I directories. There are no default ones. */
static void include_file(struct pp *pp, const char *name, int angled, const struct tok *where)
{
    struct srcfile *src = NULL;
    size_t i;

    if (pp->depth >= PP_MAX_INCLUDE_DEPTH) {
        pp_fatal_tok(pp, where, "#include nested too deeply (limit %u)",
                     PP_MAX_INCLUDE_DEPTH);
        return;
    }
    if (++pp->includes > PP_MAX_INCLUDES) {
        pp_fatal_tok(pp, where, "more than %u #include directives executed", PP_MAX_INCLUDES);
        return;
    }
    if (name[0] == '/') {
        src = try_open(pp, name, where);
    } else {
        if (!angled) {
            char *path = join_path(pp, top(pp)->src->dir, name, where);

            if (path == NULL)
                return;
            src = try_open(pp, path, where);
        }
        for (i = 0; src == NULL && !pp->fatal && i < pp->nincdirs; i++) {
            char *path = join_path(pp, pp->incdirs[i], name, where);

            if (path == NULL)
                return;
            src = try_open(pp, path, where);
        }
    }
    if (pp->fatal)
        return;
    if (src == NULL) {
        pp_fatal_tok(pp, where, "%c%s%c: no such file in the include path",
                     angled ? '<' : '"', name, angled ? '>' : '"');
        return;
    }
    if (src->guard != NULL && src->guard->macro != NULL)
        return;
    push_lexer(pp, src);
}

static void do_include(struct pp *pp, struct lexer *lx, const struct tok *dname)
{
    struct cc_buf name = { NULL, 0, 0 };
    struct tok t;
    int angled = 0;

    if (lex_next(pp, lx, &t, 1) < 0)
        return;
    if (t.kind == TK_HEADER) {
        angled = t.text[0] == '<';
        if (buf_append(pp, &name, t.text + 1, t.len - 2) < 0)
            return;
        expect_newline(pp, lx, "#include");
    } else if (t.kind == TK_NEWLINE) {
        pp_error_tok(pp, dname, "#include expects \"FILENAME\" or <FILENAME>");
        return;
    } else {
        /* C17 6.10.2p4: macro-replace the line, then it must be one of the forms. */
        struct tok *first = pp_new_tok(pp, &t), *exp, *p;

        if (first == NULL)
            return;
        first->next = read_line(pp, lx);
        exp = expand_list(pp, first);
        if (pp->fatal)
            return;
        if (exp != NULL && exp->next == NULL && exp->kind == TK_STRING && exp->text[0] == '"') {
            if (buf_append(pp, &name, exp->text + 1, exp->len - 2) < 0)
                return;
        } else if (exp != NULL && exp->kind == TK_PUNCT && exp->punct == P_LT) {
            angled = 1;
            for (p = exp->next; p != NULL && !(p->kind == TK_PUNCT && p->punct == P_GT);
                 p = p->next) {
                if (p != exp->next && (p->flags & TF_SPACE) != 0 &&
                    buf_putc(pp, &name, ' ') < 0)
                    return;
                if (buf_append(pp, &name, p->text, p->len) < 0)
                    return;
            }
            if (p == NULL || p->next != NULL) {
                pp_error_tok(pp, dname, "#include expects \"FILENAME\" or <FILENAME>");
                return;
            }
        } else {
            pp_error_tok(pp, dname, "#include expects \"FILENAME\" or <FILENAME>");
            return;
        }
    }
    if (name.len == 0) {
        pp_error_tok(pp, dname, "empty file name in #include");
        return;
    }
    if (memchr(name.data, '\0', name.len) != NULL) {
        /* Not reachable today: phase 1 refuses NUL bytes and no token can make one. */
        pp_error_tok(pp, dname, "null character in #include file name");
        return;
    }
    if (buf_putc(pp, &name, '\0') < 0)
        return;
    lx->directive = 0;
    include_file(pp, name.data, angled, dname);
}

/*
 * The file name of a #line directive: the string literal `s` without its quotes, with
 * the escape sequences the -E writer produces (buf_append_file_name in diag.c) decoded:
 * \\\\, \\" and octal escapes. Other escape sequences and a decoded null character are
 * refused. NULL after a diagnostic.
 */
static const char *line_file_name(struct pp *pp, const struct tok *s)
{
    struct cc_buf name = { NULL, 0, 0 };
    size_t i;

    for (i = 1; i + 1 < s->len; i++) {
        char c = s->text[i];

        if (c == '\\') {
            char e = s->text[++i];

            if (e >= '0' && e <= '7') {
                unsigned v = 0, k;

                for (k = 0; k < 3 && s->text[i] >= '0' && s->text[i] <= '7'; k++, i++)
                    v = v * 8 + (unsigned)(s->text[i] - '0');
                i--;
                if (v == 0 || v > 0xff) {
                    pp_error_tok(pp, s, "invalid octal escape in a #line file name");
                    return NULL;
                }
                {
                    unsigned char byte = (unsigned char)v;

                    memcpy(&c, &byte, 1);
                }
            } else if (e == '\\' || e == '"') {
                c = e;
            } else {
                pp_error_tok(pp, s, "escape sequences other than \\\\, \\\" and octal ones in "
                             "a #line file name are not supported");
                return NULL;
            }
        }
        if (buf_putc(pp, &name, c) < 0)
            return NULL;
    }
    if (buf_putc(pp, &name, '\0') < 0)
        return NULL;
    return name.data;
}

/* C17 6.10.4. */
static void do_line(struct pp *pp, struct lexer *lx, const struct tok *dname)
{
    struct tok *exp = expand_list(pp, read_line(pp, lx));
    unsigned long v = 0;
    const char *name = NULL;
    size_t i;

    if (pp->fatal)
        return;
    if (exp == NULL || exp->kind != TK_NUMBER) {
        pp_error_tok(pp, dname, "#line requires a positive decimal line number");
        return;
    }
    for (i = 0; i < exp->len; i++) {
        char c = exp->text[i];

        if (c < '0' || c > '9') {
            pp_error_tok(pp, exp, "\"%.*s\" is not a decimal line number", SHOW_TOK(exp));
            return;
        }
        v = v * 10 + (unsigned long)(c - '0');
        if (v > 2147483647ul)
            break;
    }
    if (v == 0 || v > 2147483647ul) {
        pp_error_tok(pp, exp, "line number out of range (1 to 2147483647)");
        return;
    }
    if (exp->next != NULL) {
        const struct tok *s = exp->next;

        if (s->kind != TK_STRING || s->text[0] != '"') {
            pp_error_tok(pp, s, "invalid file name in #line directive");
            return;
        }
        if (s->next != NULL) {
            pp_error_tok(pp, s->next, "extra tokens at end of #line directive");
            return;
        }
        name = line_file_name(pp, s);
        if (name == NULL)
            return;
    }
    lx->line_adjust = (long)v - (long)lexer_line(lx, lx->pos);
    if (name != NULL)
        lx->name = name;
}

/* The spellings of `list` with one space where white space was, from `first` on. */
static int join_tokens(struct pp *pp, struct cc_buf *buf, const struct tok *list)
{
    const struct tok *t;

    for (t = list; t != NULL; t = t->next) {
        if (t != list && (t->flags & TF_SPACE) != 0 && buf_putc(pp, buf, ' ') < 0)
            return -1;
        if (buf_append(pp, buf, t->text, t->len) < 0)
            return -1;
    }
    return 0;
}

static void do_error(struct pp *pp, struct lexer *lx, const struct tok *dname)
{
    struct cc_buf msg = { NULL, 0, 0 };
    struct tok *line;

    lx->tolerant = 1;
    line = read_line(pp, lx);
    if (pp->fatal || join_tokens(pp, &msg, line) < 0)
        return;
    pp_error_tok(pp, dname, "#error %.*s", (int)(msg.len > 400 ? 400 : msg.len),
                 msg.len == 0 ? "" : msg.data);
}

static int is_word(const struct tok *t, const char *w)
{
    return t != NULL && t->kind == TK_IDENT && t->len == strlen(w) &&
           memcmp(t->text, w, t->len) == 0;
}

/*
 * The pragmas slopcc accepts (owner decision of 2026-12-06): only the forms Slopinux's
 * sources use, `GCC diagnostic push`, `GCC diagnostic pop` and `GCC diagnostic
 * ignored "STRING"`. They concern GCC's warnings, so the compiler ignores them; any
 * other pragma would ask for something slopcc does not do, and is an error instead
 * of being ignored as C17 6.10.6 would allow.
 */
static int pragma_accepted(const struct tok *list)
{
    const struct tok *op;

    if (!is_word(list, "GCC") || !is_word(list->next, "diagnostic"))
        return 0;
    op = list->next->next;
    if (is_word(op, "push") || is_word(op, "pop"))
        return op->next == NULL;
    return is_word(op, "ignored") && op->next != NULL && op->next->kind == TK_STRING &&
           op->next->text[0] == '"' && op->next->next == NULL;
}

/* A TK_PRAGMA token for the pragma tokens `list`, located at `where`. */
static struct tok *make_pragma(struct pp *pp, const struct tok *list, const struct tok *where)
{
    struct cc_buf text = { NULL, 0, 0 };
    struct tok *t;

    if (list != NULL && list->kind == TK_IDENT && list->len == 4 &&
        memcmp(list->text, "once", 4) == 0) {
        pp_error_tok(pp, list, "#pragma once is not supported; use an include guard");
        return NULL;
    }
    if (join_tokens(pp, &text, list) < 0)
        return NULL;
    if (!pragma_accepted(list)) {
        pp_error_tok(pp, where, "#pragma \"%.*s\" is not supported (only GCC diagnostic "
                     "push, pop and ignored \"...\")",
                     (int)(text.len > 60 ? 60 : text.len), text.len == 0 ? "" : text.data);
        return NULL;
    }
    t = pp_new_tok(pp, where);
    if (t == NULL)
        return NULL;
    t->kind = TK_PRAGMA;
    t->punct = P_NONE;
    t->id = NULL;
    t->hs = NULL;
    t->text = text.len == 0 ? "" : text.data;
    t->len = text.len;
    t->flags = TF_BOL;
    return t;
}

/*
 * Runs the directive whose '#' is `hash` (the rest of the line is still in the top
 * lexer). Returns a TK_PRAGMA token for #pragma, else NULL.
 */
struct tok *run_directive(struct pp *pp, struct tok *hash)
{
    struct lexer *lx = top(pp);
    struct ident *guard = NULL;
    struct tok name, *result = NULL;
    int skipping = pp_skipping(pp);
    unsigned before = pp->nconds;
    int kind = D_BAD;
    unsigned i;

    lx->directive = 1;
    lx->tolerant = skipping;
    if (lex_next(pp, lx, &name, 0) < 0)
        return NULL;
    if (name.kind == TK_NEWLINE) {
        kind = D_NULL;
    } else if (name.kind == TK_IDENT) {
        for (i = 0; i < sizeof directives / sizeof directives[0]; i++) {
            if (strcmp(name.id->name, directives[i].name) == 0)
                kind = directives[i].kind;
        }
    }

    if (kind >= D_IF && kind <= D_ENDIF) {
        do_conditional(pp, lx, kind, &name, &guard);
    } else if (skipping) {
        if (kind != D_NULL)
            skip_line(pp, lx);
    } else {
        switch (kind) {
        case D_NULL:
            break;
        case D_INCLUDE:
            do_include(pp, lx, &name);
            break;
        case D_DEFINE:
            (void)macro_define(pp, lx, hash);
            break;
        case D_UNDEF:
            (void)macro_undef(pp, lx);
            break;
        case D_LINE:
            do_line(pp, lx, &name);
            break;
        case D_ERROR:
            do_error(pp, lx, &name);
            break;
        case D_PRAGMA:
            result = make_pragma(pp, read_line(pp, lx), hash);
            break;
        default:
            if (name.kind == TK_NEWLINE)
                break;
            pp_error_tok(pp, &name, "invalid preprocessing directive \"#%.*s\"",
                         SHOW_TOK(&name));
            skip_line(pp, lx);
            break;
        }
    }
    lx->directive = 0;
    lx->va_args_ok = 0;

    /* Include guard detection for the file of this directive. */
    if (lx->guard_state == GUARD_START) {
        if (kind == D_IFNDEF && guard != NULL && before == lx->cond_base &&
            pp->nconds == lx->cond_base + 1) {
            lx->guard_state = GUARD_INSIDE;
            lx->guard_name = guard;
        } else {
            lx->guard_state = GUARD_NONE;
        }
    } else if (lx->guard_state == GUARD_INSIDE) {
        if (before == lx->cond_base + 1 && (kind == D_ELIF || kind == D_ELSE))
            lx->guard_state = GUARD_NONE;
        else if (before == lx->cond_base + 1 && kind == D_ENDIF)
            lx->guard_state = GUARD_AFTER;
    } else if (lx->guard_state == GUARD_AFTER) {
        lx->guard_state = GUARD_NONE;
    }
    return result;
}

static struct tok *end_of_file(struct pp *pp)
{
    struct lexer *lx = top(pp);
    struct tok *t;

    while (pp->nconds > lx->cond_base) {
        struct cond *c = &pp->conds[--pp->nconds];

        pp_error_at(pp, c->file, c->line, "unterminated conditional directive");
    }
    if (lx->guard_state == GUARD_AFTER)
        lx->src->guard = lx->guard_name;
    pp->depth--;
    if (pp->depth == 0 || pp->fatal)
        return &pp->eof;
    t = pp_new_tok(pp, NULL);
    if (t == NULL)
        return &pp->eof;
    t->kind = TK_FILE_END;
    t->text = "";
    t->file = lx->name;
    return t;
}

/*
 * The next token from the files, after directives and skipping. In RAW_PEEK and
 * RAW_ARGS mode a directive is not run but returned as its '#' with TF_DIRECTIVE.
 * TK_FILE_END marks the end of each included file, TK_EOF the end of the input.
 */
struct tok *pp_source_token(struct pp *pp, int mode)
{
    for (;;) {
        struct lexer *lx;
        struct tok t, *r;

        if (pp->fatal || pp->depth == 0)
            return &pp->eof;
        lx = top(pp);
        lx->tolerant = pp_skipping(pp);
        if (lex_next(pp, lx, &t, 0) < 0)
            return &pp->eof;
        if (t.kind == TK_EOF)
            return end_of_file(pp);
        if ((t.flags & TF_BOL) != 0 && t.kind == TK_PUNCT && t.punct == P_HASH) {
            if (mode != RAW_NORMAL && !pp_skipping(pp)) {
                r = pp_new_tok(pp, &t);
                if (r == NULL)
                    return &pp->eof;
                r->flags |= TF_DIRECTIVE;
                return r;
            }
            r = run_directive(pp, &t);
            if (r != NULL)
                return r;
            continue;
        }
        if (pp_skipping(pp))
            continue;
        if (lx->guard_state != GUARD_INSIDE)
            lx->guard_state = GUARD_NONE;
        r = pp_new_tok(pp, &t);
        return r == NULL ? &pp->eof : r;
    }
}

/* C17 6.10.9: _Pragma ( string-literal ), after macro replacement. */
static struct tok *pragma_operator(struct pp *pp, struct tok *op)
{
    struct tok *lp = expand_next(pp, &pp->main), *s, *rp, *list;
    struct cc_buf text = { NULL, 0, 0 };
    struct srcfile src;
    struct lexer lx;
    size_t i, start;

    if (lp->kind != TK_PUNCT || lp->punct != P_LPAREN) {
        pp_error_tok(pp, op, "_Pragma takes a parenthesized string literal");
        if (lp->kind != TK_EOF) {
            lp->next = pp->main.pending;
            pp->main.pending = lp;
        }
        return NULL;
    }
    s = expand_next(pp, &pp->main);
    rp = s->kind == TK_EOF ? s : expand_next(pp, &pp->main);
    if (s->kind != TK_STRING || !(s->text[0] == '"' || (s->text[0] == 'L' && s->text[1] == '"')) ||
        rp->kind != TK_PUNCT || rp->punct != P_RPAREN) {
        pp_error_tok(pp, op, "_Pragma takes a parenthesized string literal");
        return NULL;
    }
    start = s->text[0] == 'L' ? 2 : 1;
    for (i = start; i + 1 < s->len; i++) {
        char c = s->text[i];

        if (c == '\\' && i + 2 < s->len && (s->text[i + 1] == '"' || s->text[i + 1] == '\\'))
            c = s->text[++i];
        if (buf_putc(pp, &text, c) < 0)
            return NULL;
    }
    if (buf_append(pp, &text, "\n\0", 2) < 0)
        return NULL;
    /* The destringized text goes through phase 3 only (no trigraphs or splices). */
    memset(&src, 0, sizeof src);
    src.path = op->file;
    src.dir = "";
    src.text = text.data;
    src.len = text.len - 1;
    lexer_start(&lx, &src, pp->nconds);
    lx.directive = 1;
    lx.line_adjust = (long)op->line - 1;
    list = read_line(pp, &lx);
    if (pp->fatal)
        return NULL;
    return make_pragma(pp, list, op);
}

/* ------------------------------------------------------------ public entry */

int pp_init(struct pp *pp, size_t memory_limit, FILE *diag)
{
    memset(pp, 0, sizeof *pp);
    cc_arena_init(&pp->arena, memory_limit);
    pp->diag = diag;
    pp->eof.kind = TK_EOF;
    pp->eof.text = "";
    pp->main.source = 1;
    pp->files = pp_alloc(pp, PP_MAX_INCLUDE_DEPTH * sizeof *pp->files);
    pp->conds = pp_alloc(pp, PP_MAX_IF_DEPTH * sizeof *pp->conds);
    if (pp->files == NULL || pp->conds == NULL)
        return -1;
    pp->id_defined = pp_intern(pp, "defined", 7);
    pp->id_va_args = pp_intern(pp, "__VA_ARGS__", 11);
    pp->id_pragma_op = pp_intern(pp, "_Pragma", 7);
    if (pp->id_defined == NULL || pp->id_va_args == NULL || pp->id_pragma_op == NULL ||
        macro_add_builtin(pp, "__FILE__", MB_FILE) < 0 ||
        macro_add_builtin(pp, "__LINE__", MB_LINE) < 0)
        return -1;
    return 0;
}

int pp_add_include_dir(struct pp *pp, const char *dir)
{
    char *copy;

    if (pp->nincdirs == pp->capincdirs) {
        size_t ncap = pp->capincdirs == 0 ? 8 : pp->capincdirs * 2;
        const char **n;

        if (ncap > (size_t)-1 / sizeof *n) {
            pp_fatal_at(pp, NULL, 0, "too many include directories");
            return -1;
        }
        n = pp_alloc(pp, ncap * sizeof *n);
        if (n == NULL)
            return -1;
        if (pp->nincdirs != 0)
            memcpy(n, pp->incdirs, pp->nincdirs * sizeof *n);
        pp->incdirs = n;
        pp->capincdirs = ncap;
    }
    copy = pp_strndup(pp, dir, strlen(dir));
    if (copy == NULL)
        return -1;
    pp->incdirs[pp->nincdirs++] = copy;
    return 0;
}

int pp_push_file(struct pp *pp, const char *path)
{
    struct srcfile *src;
    int err = 0;

    if (pp->depth >= PP_MAX_INCLUDE_DEPTH) {
        pp_fatal_at(pp, NULL, 0, "%s: input files nested too deeply (limit %u)", path,
                    PP_MAX_INCLUDE_DEPTH);
        return -1;
    }
    src = src_load(pp, path, &err);
    if (src == NULL) {
        if (pp->fatal)
            return -1;
        if (src_error_text(err) != NULL)
            pp_fatal_at(pp, NULL, 0, "%s: %s", path, src_error_text(err));
        else
            pp_fatal_at(pp, NULL, 0, "cannot open %s: %s", path,
                        err > 0 ? strerror(err) : "read error");
        return -1;
    }
    push_lexer(pp, src);
    return 0;
}

int pp_push_buffer(struct pp *pp, const char *name, const char *dir, const char *text,
                   size_t len, int builtin)
{
    struct srcfile *src;
    char *data;

    if (pp->depth >= PP_MAX_INCLUDE_DEPTH) {
        pp_fatal_at(pp, NULL, 0, "%s: input files nested too deeply (limit %u)", name,
                    PP_MAX_INCLUDE_DEPTH);
        return -1;
    }
    if (len > PP_MAX_FILE_SIZE) {
        pp_fatal_at(pp, NULL, 0, "%s: input too large", name);
        return -1;
    }
    data = pp_alloc(pp, len + 2);
    if (data == NULL)
        return -1;
    memcpy(data, text, len);
    src = src_from_bytes(pp, name, dir, data, len, len + 2);
    if (src == NULL)
        return -1;
    src->builtin = (unsigned char)(builtin != 0);
    push_lexer(pp, src);
    return 0;
}

/*
 * The -D/-U options as directive lines, one per option. The text goes through phase 3
 * only, as GCC treats its -D values: no trigraph replacement and no line splicing, so
 * that a value ending in a backslash stays a backslash token and cannot join the next
 * option's line. The caller refuses new-lines and carriage returns in option values.
 */
int pp_push_command_line(struct pp *pp, const char *text, size_t len)
{
    struct srcfile *src;
    char *data;

    if (pp->depth >= PP_MAX_INCLUDE_DEPTH) {
        pp_fatal_at(pp, NULL, 0, "<command line>: input files nested too deeply (limit %u)",
                    PP_MAX_INCLUDE_DEPTH);
        return -1;
    }
    if (len > PP_MAX_FILE_SIZE) {
        pp_fatal_at(pp, NULL, 0, "<command line>: input too large");
        return -1;
    }
    if (memchr(text, '\0', len) != NULL || memchr(text, '\r', len) != NULL) {
        pp_fatal_at(pp, NULL, 0, "<command line>: null character or carriage return");
        return -1;
    }
    src = pp_alloc(pp, sizeof *src);
    data = pp_alloc(pp, len + 2);
    if (src == NULL || data == NULL)
        return -1;
    memset(src, 0, sizeof *src);
    memcpy(data, text, len);
    if (len != 0 && data[len - 1] != '\n')
        data[len++] = '\n';
    data[len] = '\0';
    src->path = "<command line>";
    src->dir = "";
    src->text = data;
    src->len = len;
    push_lexer(pp, src);
    return 0;
}

/* The predefined macros; pushed after the main file and the options, so read first. */
int pp_push_predefined(struct pp *pp)
{
    static const char assembly[] = "#define __ASSEMBLER__ 1\n"; /* as GCC does (D-201) */

    if (pp->assembly &&
        pp_push_buffer(pp, "<built-in>", "", assembly, sizeof assembly - 1, 1) < 0)
        return -1;
    return pp_push_buffer(pp, "<built-in>", "", predefined, sizeof predefined - 1, 1);
}

/* The next token of the translation unit: fully macro-replaced, TK_PRAGMA for
 * pragmas, TK_EOF at the end (also after a fatal error). */
struct tok *pp_next(struct pp *pp)
{
    for (;;) {
        struct tok *t = expand_next(pp, &pp->main);

        if (t->kind == TK_FILE_END)
            continue;
        if (t->kind == TK_IDENT && t->id == pp->id_pragma_op) {
            struct tok *pragma = pragma_operator(pp, t);

            if (pragma != NULL)
                return pragma;
            if (pp->fatal)
                return &pp->eof;
            continue;
        }
        return t;
    }
}

void pp_release(struct pp *pp)
{
    cc_arena_release(&pp->arena);
    pp->files = NULL;
    pp->conds = NULL;
    pp->depth = 0;
}
