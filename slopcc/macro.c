/*
 * Macro definitions and macro replacement (C17 6.10.3).
 *
 * Expansion works on token streams. Expanding a macro replaces its invocation by the
 * substituted replacement list, pushed back in front of the stream, so rescanning
 * (6.10.3.4) sees the replacement followed by the rest of the input. The rule that a
 * macro is not replaced again inside its own replacement is kept with hide sets:
 * every token carries the set of macro names it must not expand. The replacement of
 * an object-like macro X gets the hide set of the X token plus X; the replacement of
 * a function-like macro F gets the intersection of the hide sets of the F token and
 * the closing parenthesis, plus F (tokens that come from arguments keep their own
 * hide sets too). An identifier whose name is in its own hide set is never expanded
 * again ("painted"), wherever it goes later.
 *
 * Arguments are collected unexpanded; each one that is not an operand of # or ## is
 * fully macro-replaced on its own before substitution (6.10.3.1). # makes a string
 * literal from the unexpanded argument (6.10.3.2); ## pastes the tokens on its sides,
 * with placemarkers for empty arguments (6.10.3.3).
 */

#include <stdio.h>
#include <string.h>

#include "pp.h"

/* Diagnostics show at most this much of a (possibly enormous) name or token. */
#define SHOWN 64
#define SHOW_ID(id) (int)((id)->len > SHOWN ? SHOWN : (id)->len), (id)->name
#define SHOW_TOK(t) (int)((t)->len > SHOWN ? SHOWN : (t)->len), (t)->text

struct arg {
    struct tok *raw;      /* the argument as written */
    struct tok *expanded; /* fully macro-replaced, computed on first use */
    int have_expanded;
    unsigned char empty_gap; /* internal separation even if every token vanished */
};

/* ---------------------------------------------------------------- hide sets */

static int hs_has(const struct hideset *h, const struct ident *id)
{
    for (; h != NULL && h->id->serial <= id->serial; h = h->next) {
        if (h->id == id)
            return 1;
    }
    return 0;
}

/* h plus id. Nodes after the insertion point are shared; NULL with pp->fatal set
 * when memory runs out. */
static struct hideset *hs_add(struct pp *pp, struct hideset *h, struct ident *id)
{
    struct hideset *head = NULL, **tail = &head, *p, *n;

    if (hs_has(h, id))
        return h;
    for (p = h; p != NULL && p->id->serial < id->serial; p = p->next) {
        n = pp_alloc(pp, sizeof *n);
        if (n == NULL)
            return NULL;
        n->id = p->id;
        *tail = n;
        tail = &n->next;
    }
    n = pp_alloc(pp, sizeof *n);
    if (n == NULL)
        return NULL;
    n->id = id;
    n->next = p;
    *tail = n;
    return head;
}

static struct hideset *hs_union(struct pp *pp, struct hideset *a, struct hideset *b)
{
    if (a == NULL || a == b)
        return b;
    for (; b != NULL && !pp->fatal; b = b->next)
        a = hs_add(pp, a, b->id);
    return a;
}

static struct hideset *hs_intersect(struct pp *pp, const struct hideset *a,
                                    const struct hideset *b)
{
    struct hideset *head = NULL, **tail = &head;

    while (a != NULL && b != NULL) {
        if (a->id->serial < b->id->serial) {
            a = a->next;
        } else if (b->id->serial < a->id->serial) {
            b = b->next;
        } else {
            struct hideset *n = pp_alloc(pp, sizeof *n);

            if (n == NULL)
                return NULL;
            n->id = a->id;
            n->next = NULL;
            *tail = n;
            tail = &n->next;
            a = a->next;
            b = b->next;
        }
    }
    return head;
}

/* ------------------------------------------------------------ token streams */

static void push_front(struct tstream *ts, struct tok *list)
{
    struct tok *last = list;

    if (list == NULL)
        return;
    while (last->next != NULL)
        last = last->next;
    last->next = ts->pending;
    ts->pending = list;
}

static void unread(struct tstream *ts, struct tok *t)
{
    if (t->kind == TK_EOF)
        return; /* the shared end token is never linked */
    t->next = ts->pending;
    ts->pending = t;
}

/*
 * The next unexpanded token. In RAW_NORMAL mode a pending directive (a '#' found while
 * looking for a '(') is executed here; a #pragma comes back as a TK_PRAGMA token.
 */
struct tok *next_raw(struct pp *pp, struct tstream *ts, int mode)
{
    for (;;) {
        struct tok *t;

        if (pp->fatal)
            return &pp->eof;
        t = ts->pending;
        if (t != NULL) {
            ts->pending = t->next;
            t->next = NULL;
            if ((t->flags & TF_DIRECTIVE) != 0 && mode == RAW_NORMAL) {
                struct tok *pragma = run_directive(pp, t);

                if (pragma != NULL)
                    return pragma;
                continue;
            }
            return t;
        }
        if (!ts->source)
            return &pp->eof;
        return pp_source_token(pp, mode);
    }
}

struct tok *copy_list(struct pp *pp, const struct tok *list)
{
    struct tok *head = NULL, **tail = &head;

    for (; list != NULL; list = list->next) {
        struct tok *t = pp_new_tok(pp, list);

        if (t == NULL)
            return NULL;
        *tail = t;
        tail = &t->next;
    }
    return head;
}

static void append(struct tok **head, struct tok **tail, struct tok *list)
{
    if (list == NULL)
        return;
    if (*tail == NULL)
        *head = list;
    else
        (*tail)->next = list;
    while (list->next != NULL)
        list = list->next;
    *tail = list;
}

/* ------------------------------------------------------------- definitions */

/* The names C17 6.10.8 forbids to #define or #undef (and `defined`, 6.10.8p2). */
static const char *const protected_names[] = {
    "defined", "__FILE__", "__LINE__", "__DATE__", "__TIME__", "__STDC__",
    "__STDC_VERSION__", "__STDC_HOSTED__"
};

static int is_protected(const struct pp *pp, const struct ident *id)
{
    unsigned i;

    if (pp->depth != 0 && pp->files[pp->depth - 1].src->builtin && id != pp->id_defined)
        return 0;
    for (i = 0; i < sizeof protected_names / sizeof protected_names[0]; i++) {
        if (strcmp(id->name, protected_names[i]) == 0)
            return 1;
    }
    return 0;
}

static void skip_rest(struct pp *pp, struct lexer *lx, struct tok *t)
{
    while (t->kind != TK_NEWLINE && t->kind != TK_EOF) {
        if (lex_next(pp, lx, t, 0) < 0)
            return;
    }
}

int tok_spell_eq(const struct tok *a, const struct tok *b)
{
    return a->len == b->len && memcmp(a->text, b->text, a->len) == 0;
}

/* C17 6.10.3p2: two definitions are the same if parameters and replacement lists
 * (with their white-space separations) are identical. */
static int same_definition(const struct macro *a, const struct macro *b)
{
    unsigned i;

    if (a->builtin != b->builtin || a->funclike != b->funclike ||
        a->variadic != b->variadic || a->nparams != b->nparams || a->nbody != b->nbody)
        return 0;
    for (i = 0; i < a->nparams; i++) {
        if (a->params[i] != b->params[i])
            return 0;
    }
    for (i = 0; i < a->nbody; i++) {
        if (!tok_spell_eq(&a->body[i], &b->body[i]))
            return 0;
        if (i != 0 && (a->body[i].flags & TF_SPACE) != (b->body[i].flags & TF_SPACE))
            return 0;
    }
    return 1;
}

static int is_punct(const struct tok *t, int code)
{
    return t->kind == TK_PUNCT && t->punct == code;
}

/* Checks the replacement list of `m` (C17 6.10.3p5, 6.10.3.2p1, 6.10.3.3p1). */
static int check_body(struct pp *pp, const struct macro *m, const struct tok *where)
{
    unsigned i;

    if (m->nbody != 0 && (is_punct(&m->body[0], P_HASHHASH) ||
                          is_punct(&m->body[m->nbody - 1], P_HASHHASH))) {
        pp_error_tok(pp, where, "'##' cannot appear at either end of a macro expansion");
        return -1;
    }
    for (i = 0; i < m->nbody; i++) {
        const struct tok *b = &m->body[i];

        if (b->kind == TK_IDENT && b->id == pp->id_va_args && !m->variadic) {
            pp_error_tok(pp, where, "__VA_ARGS__ can only appear in the expansion of a "
                         "variadic macro");
            return -1;
        }
        if (m->funclike && is_punct(b, P_HASH) &&
            (i + 1 >= m->nbody || m->body[i + 1].param == 0)) {
            pp_error_tok(pp, where, "'#' is not followed by a macro parameter");
            return -1;
        }
    }
    return 0;
}

/*
 * #define, after the directive name (C17 6.10.3). Reads the rest of the line.
 * Returns 0, or -1 after a diagnostic.
 */
int macro_define(struct pp *pp, struct lexer *lx, const struct tok *hash)
{
    struct ident *params[PP_MAX_PARAMS];
    struct macro *m, *old;
    struct tok name, t;
    unsigned np = 0, cap = 0, i;

    if (lex_next(pp, lx, &name, 0) < 0)
        return -1;
    if (name.kind == TK_NEWLINE) {
        pp_error_tok(pp, hash, "no macro name given in #define directive");
        return -1;
    }
    if (name.kind != TK_IDENT) {
        pp_error_tok(pp, &name, "macro names must be identifiers");
        skip_rest(pp, lx, &name);
        return -1;
    }
    if (is_protected(pp, name.id)) {
        pp_error_tok(pp, &name, "\"%.*s\" cannot be defined", SHOW_ID(name.id));
        skip_rest(pp, lx, &name);
        return -1;
    }
    /* The name __VA_ARGS__ was diagnosed by lex_next(); it is not defined. */
    lx->va_args_ok = 1;
    if (name.id == pp->id_va_args) {
        skip_rest(pp, lx, &name);
        return -1;
    }
    m = pp_alloc(pp, sizeof *m);
    if (m == NULL)
        return -1;
    memset(m, 0, sizeof *m);
    m->name = name.id;
    m->file = hash->file;
    m->line = hash->line;
    if (lex_next(pp, lx, &t, 0) < 0)
        return -1;
    if (is_punct(&t, P_LPAREN) && (t.flags & TF_SPACE) == 0) {
        m->funclike = 1;
        if (lex_next(pp, lx, &t, 0) < 0)
            return -1;
        if (!is_punct(&t, P_RPAREN)) {
            for (;;) {
                struct ident *p;

                if (is_punct(&t, P_ELLIPSIS)) {
                    p = pp->id_va_args;
                    m->variadic = 1;
                } else if (t.kind == TK_IDENT && t.id != pp->id_va_args) {
                    p = t.id;
                } else {
                    pp_error_tok(pp, &t, "expected a parameter name in the parameter list "
                                 "of macro \"%.*s\"", SHOW_ID(name.id));
                    skip_rest(pp, lx, &t);
                    return -1;
                }
                for (i = 0; i < np; i++) {
                    if (params[i] == p) {
                        pp_error_tok(pp, &t, "duplicate macro parameter \"%.*s\"",
                                     SHOW_ID(p));
                        skip_rest(pp, lx, &t);
                        return -1;
                    }
                }
                if (np == PP_MAX_PARAMS) {
                    pp_error_tok(pp, &t, "more than %u macro parameters", PP_MAX_PARAMS);
                    skip_rest(pp, lx, &t);
                    return -1;
                }
                params[np++] = p;
                if (lex_next(pp, lx, &t, 0) < 0)
                    return -1;
                if (is_punct(&t, P_RPAREN))
                    break;
                if (!m->variadic && is_punct(&t, P_COMMA)) {
                    if (lex_next(pp, lx, &t, 0) < 0)
                        return -1;
                    continue;
                }
                pp_error_tok(pp, &t, "expected ',' or ')' in the parameter list of "
                             "macro \"%.*s\"", SHOW_ID(name.id));
                skip_rest(pp, lx, &t);
                return -1;
            }
        }
        if (np != 0) {
            m->params = pp_alloc(pp, np * sizeof *m->params);
            if (m->params == NULL)
                return -1;
            memcpy(m->params, params, np * sizeof *m->params);
        }
        m->nparams = np;
        if (lex_next(pp, lx, &t, 0) < 0)
            return -1;
    } else if (t.kind != TK_NEWLINE && (t.flags & TF_SPACE) == 0) {
        pp_error_tok(pp, &t, "missing white space after the macro name \"%.*s\"",
                     SHOW_ID(name.id));
        skip_rest(pp, lx, &t);
        return -1;
    }

    while (t.kind != TK_NEWLINE && t.kind != TK_EOF) {
        struct tok *b;

        if (m->nbody == cap) {
            unsigned ncap = cap == 0 ? 8 : cap * 2;
            struct tok *nb;

            if (ncap > 0x10000000u) {
                pp_error_tok(pp, &t, "macro replacement list too long");
                skip_rest(pp, lx, &t);
                return -1;
            }
            nb = pp_alloc(pp, ncap * sizeof *nb);
            if (nb == NULL)
                return -1;
            if (m->nbody != 0)
                memcpy(nb, m->body, m->nbody * sizeof *nb);
            m->body = nb;
            cap = ncap;
        }
        b = &m->body[m->nbody++];
        *b = t;
        b->next = NULL;
        b->flags &= (unsigned char)~(TF_BOL | TF_DIRECTIVE);
        if (m->nbody == 1)
            b->flags &= (unsigned char)~TF_SPACE;
        if (b->kind == TK_IDENT) {
            for (i = 0; i < np; i++) {
                if (params[i] == b->id) {
                    b->param = (unsigned short)(i + 1);
                    break;
                }
            }
        }
        if (lex_next(pp, lx, &t, 0) < 0)
            return -1;
    }
    if (check_body(pp, m, &name) < 0)
        return -1;
    old = name.id->macro;
    if (old != NULL && !same_definition(old, m)) {
        if (old->file != NULL)
            pp_error_tok(pp, &name, "\"%.*s\" redefined (previous definition at %s:%u)",
                         SHOW_ID(name.id), old->file, old->line);
        else
            pp_error_tok(pp, &name, "\"%.*s\" redefined", SHOW_ID(name.id));
        return -1;
    }
    name.id->macro = m;
    return 0;
}

/* #undef, after the directive name (C17 6.10.3.5). */
int macro_undef(struct pp *pp, struct lexer *lx)
{
    struct tok name, t;

    if (lex_next(pp, lx, &name, 0) < 0)
        return -1;
    if (name.kind == TK_NEWLINE) {
        pp_error_tok(pp, &name, "no macro name given in #undef directive");
        return -1;
    }
    if (name.kind != TK_IDENT) {
        pp_error_tok(pp, &name, "macro names must be identifiers");
        skip_rest(pp, lx, &name);
        return -1;
    }
    if (lex_next(pp, lx, &t, 0) < 0)
        return -1;
    if (t.kind != TK_NEWLINE) {
        pp_error_tok(pp, &t, "extra tokens at end of #undef directive");
        skip_rest(pp, lx, &t);
        return -1;
    }
    if (is_protected(pp, name.id)) {
        pp_error_tok(pp, &name, "\"%.*s\" cannot be undefined", SHOW_ID(name.id));
        return -1;
    }
    name.id->macro = NULL;
    return 0;
}

int macro_add_builtin(struct pp *pp, const char *name, int kind)
{
    struct ident *id = pp_intern(pp, name, strlen(name));
    struct macro *m;

    if (id == NULL)
        return -1;
    m = pp_alloc(pp, sizeof *m);
    if (m == NULL)
        return -1;
    memset(m, 0, sizeof *m);
    m->name = id;
    m->builtin = (unsigned char)kind;
    id->macro = m;
    return 0;
}

/* ------------------------------------------------------------- replacement */

/* A string literal token with the spelling in `buf`, located at `where`. */
static struct tok *string_tok(struct pp *pp, const struct tok *where, struct cc_buf *buf)
{
    struct tok *t = pp_new_tok(pp, where);

    if (t == NULL)
        return NULL;
    t->kind = TK_STRING;
    t->punct = P_NONE;
    t->id = NULL;
    t->hs = NULL;
    t->param = 0;
    t->text = buf->data;
    t->len = buf->len;
    return t;
}

/* Appends `s` to `buf`, with a backslash before each '"' and '\'. */
static int append_escaped(struct pp *pp, struct cc_buf *buf, const char *s, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        if ((s[i] == '"' || s[i] == '\\') && buf_putc(pp, buf, '\\') < 0)
            return -1;
        if (buf_putc(pp, buf, s[i]) < 0)
            return -1;
    }
    return 0;
}

/* C17 6.10.3.2: # applied to an argument; errors are reported at `name`. */
static struct tok *stringize(struct pp *pp, const struct tok *arg, const struct tok *hash,
                             const struct tok *name)
{
    struct cc_buf buf = { NULL, 0, 0 };
    const struct tok *t;
    struct tok check, *r;

    if (buf_putc(pp, &buf, '"') < 0)
        return NULL;
    for (t = arg; t != NULL; t = t->next) {
        int rc;

        if (t != arg && (t->flags & TF_SPACE) != 0 && buf_putc(pp, &buf, ' ') < 0)
            return NULL;
        if (t->kind == TK_STRING || t->kind == TK_CHAR)
            rc = append_escaped(pp, &buf, t->text, t->len);
        else
            rc = buf_append(pp, &buf, t->text, t->len);
        if (rc < 0)
            return NULL;
    }
    if (buf_putc(pp, &buf, '"') < 0)
        return NULL;
    if (!lex_buffer(pp, buf.data, buf.len, &check) || check.kind != TK_STRING) {
        if (pp->fatal)
            return NULL;
        pp_error_tok(pp, name, "'#' does not produce a valid string literal");
        buf.len = 0;
        if (buf_append(pp, &buf, "\"\"", 2) < 0)
            return NULL;
    }
    r = string_tok(pp, hash, &buf);
    if (r != NULL)
        r->flags = hash->flags & TF_SPACE;
    return r;
}

/* C17 6.10.3.3: replaces `left` (owned) by the token formed from left and right;
 * errors are reported at `name`. */
static int paste(struct pp *pp, struct tok *left, const struct tok *right,
                 const struct tok *name)
{
    struct tok t;
    size_t len;
    char *text;

    if (left->len > (size_t)-1 / 2 || right->len > (size_t)-1 / 2)
        return -1;
    len = left->len + right->len;
    text = pp_alloc(pp, len + 1);
    if (text == NULL)
        return -1;
    memcpy(text, left->text, left->len);
    memcpy(text + left->len, right->text, right->len);
    text[len] = '\0';
    if (!lex_buffer(pp, text, len, &t)) {
        if (!pp->fatal)
            pp_error_tok(pp, name, "pasting \"%.*s\" and \"%.*s\" does not give a valid "
                         "preprocessing token", SHOW_TOK(left), SHOW_TOK(right));
        return -1;
    }
    if (t.kind == TK_IDENT && t.id == pp->id_va_args) {
        pp_error_tok(pp, name, "pasting \"%.*s\" and \"%.*s\" gives __VA_ARGS__, which can "
                     "only appear in the expansion of a variadic macro", SHOW_TOK(left),
                     SHOW_TOK(right));
        return -1;
    }
    left->text = text;
    left->len = len;
    left->kind = t.kind;
    left->punct = t.punct;
    left->id = t.id;
    left->hs = NULL;
    return 0;
}

static struct tok *placemarker(struct pp *pp, const struct tok *where)
{
    struct tok *t = pp_new_tok(pp, where);

    if (t == NULL)
        return NULL;
    t->kind = TK_PLACEMARKER;
    t->punct = P_NONE;
    t->id = NULL;
    t->text = "";
    t->len = 0;
    t->param = 0;
    return t;
}

static struct tok *expand_tokens(struct pp *pp, struct tok *list, struct arg *arg);

static struct tok *expanded_arg(struct pp *pp, struct arg *a)
{
    if (!a->have_expanded) {
        a->expanded = expand_tokens(pp, a->raw, a);
        a->have_expanded = 1;
    }
    return a->expanded;
}

/*
 * The replacement list of `m` with arguments substituted, # and ## applied,
 * placemarkers removed, `hs` added to every hide set and the location of `name`.
 * Returns the list (NULL if empty); check pp->fatal.
 */
static struct tok *substitute(struct pp *pp, const struct macro *m, struct arg *args,
                              const struct tok *name, struct hideset *hs, unsigned char *carry)
{
    struct tok *head = NULL, *tail = NULL, *t, **link;
    unsigned leading_gap = 0;
    int empty_first = 0;
    unsigned i;

    for (i = 0; i < m->nbody && !pp->fatal; i++) {
        const struct tok *b = &m->body[i];
        int left_of_paste = i + 1 < m->nbody && is_punct(&m->body[i + 1], P_HASHHASH);

        if (m->funclike && is_punct(b, P_HASH)) {
            append(&head, &tail, stringize(pp, args[m->body[i + 1].param - 1].raw, b, name));
            i++;
        } else if (is_punct(b, P_HASHHASH)) {
            const struct tok *r = &m->body[++i];
            struct tok *right;

            if (m->funclike && is_punct(r, P_HASH)) {
                right = stringize(pp, args[m->body[i + 1].param - 1].raw, r, name);
                i++;
            } else if (r->param != 0) {
                right = copy_list(pp, args[r->param - 1].raw);
            } else {
                right = pp_new_tok(pp, r);
            }
            if (right == NULL)
                continue; /* x ## placemarker is x */
            if (tail == NULL) {
                append(&head, &tail, right);
            } else if (tail->kind == TK_PLACEMARKER) {
                struct tok *rest = right->next;

                *tail = *right;
                tail->next = NULL;
                append(&head, &tail, rest);
            } else if (paste(pp, tail, right, name) == 0) {
                append(&head, &tail, right->next);
            } else {
                append(&head, &tail, right);
            }
        } else if (b->param != 0) {
            struct tok *list;

            if (left_of_paste) {
                list = copy_list(pp, args[b->param - 1].raw);
                if (list == NULL && !pp->fatal)
                    list = placemarker(pp, b);
            } else {
                list = copy_list(pp, expanded_arg(pp, &args[b->param - 1]));
            }
            if (list != NULL) {
                unsigned gap = pp->assembly && !left_of_paste &&
                               (list->flags & (TF_SPACE | TF_APART)) ? TF_APART : 0u;
                list->flags = (unsigned char)((list->flags & ~(TF_SPACE | TF_APART)) |
                                              gap | (b->flags & TF_SPACE));
                append(&head, &tail, list);
            } else if (pp->assembly) {
                if (tail == NULL)
                    empty_first = 1;
                if (args[b->param - 1].empty_gap || (i != 0 && (b->flags & TF_SPACE))) {
                    if (tail == NULL)
                        leading_gap = TF_APART;
                    else
                        tail->flags |= TF_AFTER;
                }
            }
        } else {
            append(&head, &tail, pp_new_tok(pp, b));
        }
    }
    if (pp->fatal)
        return NULL;

    link = &head;
    while ((t = *link) != NULL) {
        if (t->kind == TK_PLACEMARKER) {
            *link = t->next;
            continue;
        }
        t->hs = hs_union(pp, t->hs, hs);
        t->file = name->file;
        t->line = name->line;
        t->param = 0;
        t->flags &= (unsigned char)~(TF_BOL | TF_DIRECTIVE);
        link = &t->next;
    }
    if (head != NULL) {
        /* An empty leading argument exposes the next token's own spacing. */
        if (pp->assembly && ((head->flags & TF_APART) ||
                             (empty_first && (head->flags & TF_SPACE))))
            leading_gap = TF_APART;
        head->flags = (unsigned char)((head->flags & ~(TF_SPACE | TF_BOL | TF_APART)) |
                                      leading_gap |
                                      (name->flags & (TF_SPACE | TF_BOL | TF_APART)));
    } else
        *carry |= (unsigned char)leading_gap;
    return head;
}

/*
 * Reads the arguments of an invocation of `m` up to its closing parenthesis (the
 * '(' was read). Returns 0, or -1 after a diagnostic.
 */
static int collect_args(struct pp *pp, struct tstream *ts, const struct macro *m,
                        const struct tok *name, struct arg **out, struct tok **rparen)
{
    unsigned cap = m->nparams == 0 ? 1 : m->nparams;
    unsigned n = 0, depth = 0;
    struct arg *args;
    struct tok **tail;

    args = pp_alloc(pp, cap * sizeof *args);
    if (args == NULL)
        return -1;
    memset(args, 0, cap * sizeof *args);
    tail = &args[0].raw;
    for (;;) {
        struct tok *t = next_raw(pp, ts, RAW_ARGS);

        if (t->kind == TK_EOF || t->kind == TK_FILE_END) {
            if (!pp->fatal)
                pp_error_tok(pp, name, "unterminated argument list invoking macro \"%.*s\"",
                             SHOW_ID(m->name));
            unread(ts, t);
            return -1;
        }
        if ((t->flags & TF_DIRECTIVE) != 0) {
            pp_fatal_tok(pp, t, "preprocessing directive inside the arguments of macro "
                         "\"%.*s\"", SHOW_ID(m->name));
            return -1;
        }
        if (t->kind == TK_PUNCT) {
            if (t->punct == P_LPAREN) {
                depth++;
            } else if (t->punct == P_RPAREN) {
                if (depth == 0) {
                    *rparen = t;
                    break;
                }
                depth--;
            } else if (t->punct == P_COMMA && depth == 0 &&
                       !(m->variadic && n + 1 >= m->nparams)) {
                n++;
                if (n < cap)
                    tail = &args[n].raw;
                continue;
            }
        }
        if (n < cap) {
            *tail = t;
            tail = &t->next;
        }
    }
    if (m->nparams == 0 ? (n != 0 || args[0].raw != NULL) : n + 1 > m->nparams) {
        pp_error_tok(pp, name, "macro \"%.*s\" passed %u arguments, but takes just %u",
                     SHOW_ID(m->name), n + 1, m->nparams);
        return -1;
    }
    if (n + 1 < m->nparams) {
        pp_error_tok(pp, name, "macro \"%.*s\" requires %s%u arguments, but only %u given",
                     SHOW_ID(m->name), m->variadic ? "at least " : "", m->nparams, n + 1);
        return -1;
    }
    *out = args;
    return 0;
}

static struct tok *builtin_tok(struct pp *pp, const struct macro *m, const struct tok *at)
{
    struct cc_buf buf = { NULL, 0, 0 };
    struct tok *t;

    if (m->builtin == MB_LINE) {
        char num[24];
        int n = snprintf(num, sizeof num, "%u", at->line);

        if (n < 0 || buf_append(pp, &buf, num, (size_t)n) < 0)
            return &pp->eof;
        t = string_tok(pp, at, &buf);
        if (t == NULL)
            return &pp->eof;
        t->kind = TK_NUMBER;
        return t;
    }
    if (buf_putc(pp, &buf, '"') < 0 ||
        buf_append_file_name(pp, &buf, at->file) < 0 ||
        buf_putc(pp, &buf, '"') < 0)
        return &pp->eof;
    t = string_tok(pp, at, &buf);
    return t == NULL ? &pp->eof : t;
}

/* The flags a token inherits from an empty replacement just before it. */
static struct tok *with_carry(struct tstream *ts, struct tok *t)
{
    if (ts->carry != 0 && t->kind != TK_EOF) {
        t->flags |= ts->carry;
        ts->carry = 0;
    }
    return t;
}

/* The next fully macro-replaced token of `ts`. */
struct tok *expand_next(struct pp *pp, struct tstream *ts)
{
    for (;;) {
        struct tok *t = next_raw(pp, ts, RAW_NORMAL);
        struct tok *last = t;
        struct macro *m;
        struct hideset *hs;
        struct tok *list;

        if (t->kind != TK_IDENT)
            return with_carry(ts, t);
        m = t->id->macro;
        if (m == NULL || hs_has(t->hs, t->id))
            return with_carry(ts, t);
        if (m->builtin != MB_NONE)
            return with_carry(ts, builtin_tok(pp, m, t));
        if (++pp->expansions > PP_MAX_EXPANSIONS) {
            pp_fatal_tok(pp, t, "more than %lu macro expansions", PP_MAX_EXPANSIONS);
            return &pp->eof;
        }
        if (!m->funclike) {
            hs = hs_add(pp, t->hs, t->id);
            list = pp->fatal ? NULL : substitute(pp, m, NULL, t, hs, &ts->carry);
        } else {
            struct tok *lparen = next_raw(pp, ts, RAW_PEEK);
            struct tok *rparen = NULL;
            struct arg *args = NULL;

            if (!is_punct(lparen, P_LPAREN)) {
                unread(ts, lparen);
                return with_carry(ts, t);
            }
            if (collect_args(pp, ts, m, t, &args, &rparen) < 0) {
                if (pp->fatal)
                    return &pp->eof;
                continue;
            }
            hs = hs_intersect(pp, t->hs, rparen->hs);
            last = rparen;
            hs = pp->fatal ? NULL : hs_add(pp, hs, t->id);
            list = pp->fatal ? NULL : substitute(pp, m, args, t, hs, &ts->carry);
        }
        if (pp->fatal)
            return &pp->eof;
        if (list == NULL) {
            ts->carry |= (unsigned char)((t->flags & (TF_BOL | TF_APART)) |
                                         ((t->flags & TF_SPACE) || (last->flags & TF_AFTER)
                                              ? TF_APART : 0u));
        } else if (last->flags & TF_AFTER) {
            struct tok *end = list;
            while (end->next != NULL)
                end = end->next;
            end->flags |= TF_AFTER;
        }
        push_front(ts, list);
    }
}

/* `list` fully macro-replaced on its own (an argument, a #include or #line line). */
static struct tok *expand_tokens(struct pp *pp, struct tok *list, struct arg *arg)
{
    struct tok *head = NULL, *tail = NULL;
    struct tstream ts;

    if (pp->expand_depth >= PP_MAX_EXPAND_DEPTH) {
        if (list != NULL)
            pp_fatal_tok(pp, list, "macro arguments nested too deeply (limit %u)",
                         PP_MAX_EXPAND_DEPTH);
        else
            pp_fatal_here(pp, "macro arguments nested too deeply (limit %u)",
                          PP_MAX_EXPAND_DEPTH);
        return NULL;
    }
    ts.pending = copy_list(pp, list);
    if (pp->assembly && arg != NULL && ts.pending != NULL) {
        /* Discard padding at the argument delimiters, not internal gaps
         * exposed when one or more leading or trailing tokens disappear. */
        struct tok *end = ts.pending;
        ts.pending->flags &= (unsigned char)~(TF_SPACE | TF_APART);
        while (end->next != NULL)
            end = end->next;
        end->flags &= (unsigned char)~TF_AFTER;
    }
    ts.source = 0;
    ts.carry = 0;
    pp->expand_depth++;
    for (;;) {
        struct tok *t = expand_next(pp, &ts);

        if (t->kind == TK_EOF)
            break;
        append(&head, &tail, t);
    }
    pp->expand_depth--;
    if (pp->assembly && arg != NULL && (ts.carry & TF_APART)) {
        if (tail != NULL)
            tail->flags |= TF_AFTER;
        else
            arg->empty_gap = 1;
    }
    return pp->fatal ? NULL : head;
}

struct tok *expand_list(struct pp *pp, struct tok *list)
{
    return expand_tokens(pp, list, NULL);
}

/*
 * A token of at most PASTE_MAX bytes that meets what is written directly after it
 * (`left`) or before it (!`left`) like `t` does, into buf; returns its length, or 0 if
 * there is none. Only the characters next to the boundary and the kind matter, so the
 * answer of would_paste() does not depend on how long the tokens are.
 */
#define PASTE_MAX 4u
static size_t paste_stub(const struct tok *t, int left, char *buf)
{
    size_t n = 0;

    switch (t->kind) {
    case TK_STRING:
    case TK_CHAR:
        /* After a closing quote nothing joins; before, the prefix and the quote count. */
        while (!left && t->text[n] != '"' && t->text[n] != '\'') {
            buf[n] = t->text[n];
            n++;
        }
        buf[n] = buf[n + 1] = t->text[t->len - 1];
        return n + 2;
    case TK_IDENT:
        if (left && t->len > 2) {
            memcpy(buf, "xxx", 3); /* longer than every literal prefix */
            return 3;
        }
        n = t->len < 2 ? t->len : 2;
        break;
    case TK_NUMBER:
        if (left) {
            /* The end decides: "1e" takes a sign, "1e+" and "1" do not. */
            n = t->text[t->len - 1] == '+' || t->text[t->len - 1] == '-' ? 2 : 1;
            buf[0] = '0';
            memcpy(buf + 1, t->text + t->len - n, n);
            return n + 1;
        }
        n = t->len < 2 ? t->len : 2;
        break;
    default:
        if (t->len > PASTE_MAX)
            return 0;
        n = t->len;
        break;
    }
    memcpy(buf, t->text, n);
    return n;
}

/* 1 if writing `b` right after `a` would make them lex differently (-E output). */
int would_paste(struct pp *pp, const struct tok *a, const struct tok *b)
{
    char buf[2 * PASTE_MAX];
    size_t alen = paste_stub(a, 1, buf);
    size_t blen = alen == 0 ? 0 : paste_stub(b, 0, buf + alen);
    struct tok t;

    if (blen == 0)
        return 1;
    /* "." "." "." would become "...", which no pair of tokens shows. */
    if (a->len == 1 && a->text[0] == '.' && b->text[0] == '.')
        return 1;
    if (!lex_first(pp, buf, alen + blen, &t))
        return 1;
    return t.len != alen;
}
