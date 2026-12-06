/*
 * The parser's base (docs/SLOPCC.md §5, D-099): the token source with lookahead
 * (C17 translation phase 7 starts here: keywords are recognised, pragmas leave the
 * stream), diagnostics, the recursion limit, scopes and the translation unit.
 *
 * Error recovery: a syntax error is fatal, so a malformed input never produces
 * cascades of follow-on errors and every parsing loop ends (after a fatal error
 * every token is end of input). Errors that leave the grammar intact (an undeclared
 * identifier, an invalid constant, a bad specifier combination) are reported and
 * parsing goes on, up to PP_MAX_ERRORS.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "cc.h"

static const struct {
    const char *name;
    unsigned keyword;
} keywords[] = {
    { "auto", KW_AUTO }, { "break", KW_BREAK }, { "case", KW_CASE }, { "char", KW_CHAR },
    { "const", KW_CONST }, { "continue", KW_CONTINUE }, { "default", KW_DEFAULT },
    { "do", KW_DO }, { "double", KW_DOUBLE }, { "else", KW_ELSE }, { "enum", KW_ENUM },
    { "extern", KW_EXTERN }, { "float", KW_FLOAT }, { "for", KW_FOR }, { "goto", KW_GOTO },
    { "if", KW_IF }, { "inline", KW_INLINE }, { "int", KW_INT }, { "long", KW_LONG },
    { "register", KW_REGISTER }, { "restrict", KW_RESTRICT }, { "return", KW_RETURN },
    { "short", KW_SHORT }, { "signed", KW_SIGNED }, { "sizeof", KW_SIZEOF },
    { "static", KW_STATIC }, { "struct", KW_STRUCT }, { "switch", KW_SWITCH },
    { "typedef", KW_TYPEDEF }, { "union", KW_UNION }, { "unsigned", KW_UNSIGNED },
    { "void", KW_VOID }, { "volatile", KW_VOLATILE }, { "while", KW_WHILE },
    { "_Alignas", KW_ALIGNAS }, { "_Alignof", KW_ALIGNOF }, { "_Atomic", KW_ATOMIC },
    { "_Bool", KW_BOOL }, { "_Complex", KW_COMPLEX }, { "_Generic", KW_GENERIC },
    { "_Imaginary", KW_IMAGINARY }, { "_Noreturn", KW_NORETURN },
    { "_Static_assert", KW_STATIC_ASSERT }, { "_Thread_local", KW_THREAD_LOCAL },
    { "__attribute__", KW_ATTRIBUTE }, { "__attribute", KW_ATTRIBUTE },
    { "__asm__", KW_ASM }, { "__asm", KW_ASM }, { "__int128", KW_INT128 },
    { "__volatile__", KW_VOLATILE_GNU }
};

/* ------------------------------------------------------------ diagnostics */

/* A token with a location: the end of input is reported where the input ended. */
static const struct tok *located(struct parser *p, const struct tok *t)
{
    static struct tok start;

    if (t != NULL && t->file != NULL)
        return t;
    if (p->prev != NULL)
        return p->prev;
    start.file = p->main_file;
    start.line = 1;
    return &start;
}

const char *tok_spell(const struct tok *t, char *buf, size_t size)
{
    size_t i, n;

    if (t->kind == TK_EOF)
        return "end of input";
    n = t->len < size - 6 ? t->len : size - 6;
    buf[0] = '\'';
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)t->text[i];

        buf[i + 1] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    if (n < t->len) {
        memcpy(buf + n + 1, "...'", 5);
    } else {
        buf[n + 1] = '\'';
        buf[n + 2] = '\0';
    }
    return buf;
}

void syntax(struct parser *p, const struct tok *t, const char *fmt, ...)
{
    char msg[400];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pp_fatal_tok(p->pp, located(p, t), "%s", msg);
}

void error_at(struct parser *p, const struct tok *t, const char *fmt, ...)
{
    char msg[400];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pp_error_tok(p->pp, located(p, t), "%s", msg);
}

void unsupported(struct parser *p, const struct tok *t, const char *what)
{
    pp_unsupported_tok(p->pp, located(p, t), "%s", what);
}

int enter(struct parser *p, const struct tok *t, const char *what)
{
    if (p->nest >= CC_MAX_NEST) {
        syntax(p, t, "%s nested too deeply (limit %u levels of nesting)", what,
               CC_MAX_NEST);
        return -1;
    }
    p->nest++;
    return 0;
}

void leave(struct parser *p)
{
    p->nest--;
}

/* ---------------------------------------------------------------- memory */

void *cc_alloc(struct parser *p, size_t size)
{
    void *m = pp_alloc(p->pp, size);

    if (m != NULL)
        memset(m, 0, size);
    return m;
}

struct node *new_node(struct parser *p, int kind, const struct tok *at)
{
    struct node *n = cc_alloc(p, sizeof *n);
    const struct tok *l = located(p, at);

    if (n == NULL)
        return NULL;
    n->kind = (unsigned short)kind;
    n->file = l->file;
    n->line = l->line;
    n->depth = 1;
    return n;
}

struct node *node_list_append(struct node **head, struct node **tail, struct node *n)
{
    if (n == NULL)
        return NULL;
    if (*tail == NULL)
        *head = n;
    else
        (*tail)->next = n;
    *tail = n;
    return n;
}

void add_item(struct parser *p, struct node *n)
{
    if (n == NULL || p->items == NULL)
        return;
    *p->items = n;
    p->items = &n->next;
}

/* ---------------------------------------------------------------- tokens */

/* The next token of the preprocessor that the parser sees. */
static struct tok *fetch(struct parser *p)
{
    for (;;) {
        struct tok *t;

        if (p->pp->fatal)
            return &p->pp->eof;
        t = pp_next(p->pp);
        if (t->kind == TK_PRAGMA) {
            /* C17 6.10.6: pragmas slopcc does not know are ignored. The STDC pragmas
             * change floating-point semantics; they are refused, not ignored. */
            const char *s = t->text;
            size_t i = 0;

            while (i < t->len && (s[i] == ' ' || s[i] == '\t'))
                i++;
            if (t->len - i >= 4 && memcmp(s + i, "STDC", 4) == 0 &&
                (t->len - i == 4 || s[i + 4] == ' ' || s[i + 4] == '\t'))
                unsupported(p, t, "#pragma STDC");
            continue;
        }
        if (t->kind == TK_EOF)
            return t;
        if (++p->ntokens > CC_MAX_TOKENS) {
            syntax(p, t, "more than %lu tokens in the translation unit", CC_MAX_TOKENS);
            return &p->pp->eof;
        }
        if (t->kind == TK_OTHER) {
            char buf[48];

            syntax(p, t, "stray %s in program", tok_spell(t, buf, sizeof buf));
            return &p->pp->eof;
        }
        if (t->kind == TK_PUNCT && (t->punct == P_HASH || t->punct == P_HASHHASH)) {
            char buf[48];

            syntax(p, t, "stray %s in program", tok_spell(t, buf, sizeof buf));
            return &p->pp->eof;
        }
        return t;
    }
}

struct tok *peek(struct parser *p, unsigned n)
{
    if (p->pp->fatal)
        return &p->pp->eof;
    while (p->nla <= n) {
        p->la[p->nla++] = fetch(p);
        if (p->pp->fatal)
            return &p->pp->eof;
    }
    return p->la[n];
}

struct tok *next(struct parser *p)
{
    struct tok *t = peek(p, 0);
    unsigned i;

    if (t->kind == TK_EOF)
        return t;
    for (i = 1; i < p->nla; i++)
        p->la[i - 1] = p->la[i];
    p->nla--;
    p->prev = t;
    return t;
}

int is_punct_tok(const struct tok *t, int punct)
{
    return t->kind == TK_PUNCT && t->punct == punct;
}

int is_punct(struct parser *p, int punct)
{
    return is_punct_tok(peek(p, 0), punct);
}

int accept(struct parser *p, int punct)
{
    if (!is_punct(p, punct))
        return 0;
    (void)next(p);
    return 1;
}

int expect(struct parser *p, int punct, const char *what)
{
    struct tok *t = peek(p, 0);
    char buf[48];

    if (is_punct_tok(t, punct)) {
        (void)next(p);
        return 0;
    }
    if (t->kind == TK_EOF)
        syntax(p, t, "expected %s at end of input", what);
    else
        syntax(p, t, "expected %s before %s", what, tok_spell(t, buf, sizeof buf));
    return -1;
}

int tok_keyword(const struct tok *t)
{
    return t->kind == TK_IDENT ? (int)t->id->keyword : KW_NONE;
}

int is_keyword(struct parser *p, int kw)
{
    return tok_keyword(peek(p, 0)) == kw;
}

int accept_keyword(struct parser *p, int kw)
{
    if (!is_keyword(p, kw))
        return 0;
    (void)next(p);
    return 1;
}

/* ---------------------------------------------------------------- scopes */

struct scope *push_scope(struct parser *p)
{
    struct scope *s = cc_alloc(p, sizeof *s);

    if (s == NULL)
        return NULL;
    s->parent = p->scope;
    p->scope = s;
    return s;
}

static void reverse(struct binding **list)
{
    struct binding *b = *list, *done = NULL;

    while (b != NULL) {
        struct binding *n = b->scope_next;

        b->scope_next = done;
        done = b;
        b = n;
    }
    *list = done;
}

/* Makes the bindings of a closed scope visible again (a function definition's
 * parameters in its body). */
void reopen_scope(struct parser *p, struct scope *s)
{
    struct binding *b;

    s->parent = p->scope;
    p->scope = s;
    reverse(&s->bindings);
    for (b = s->bindings; b != NULL; b = b->scope_next) {
        struct binding **top = b->is_tag ? &b->id->tag : &b->id->ord;

        b->outer = *top;
        *top = b;
    }
    reverse(&s->bindings);
}

void pop_scope(struct parser *p)
{
    struct scope *s = p->scope;
    struct binding *b;

    if (s == NULL)
        return;
    for (b = s->bindings; b != NULL; b = b->scope_next) {
        if (b->is_tag)
            b->id->tag = b->outer;
        else
            b->id->ord = b->outer;
    }
    p->scope = s->parent;
}

static struct binding *new_binding(struct parser *p, struct ident *id, int is_tag)
{
    struct binding *b = cc_alloc(p, sizeof *b);
    struct binding **top;

    if (b == NULL || p->scope == NULL)
        return NULL;
    top = is_tag ? &id->tag : &id->ord;
    b->id = id;
    b->is_tag = (unsigned char)is_tag;
    b->scope = p->scope;
    b->outer = *top;
    b->scope_next = p->scope->bindings;
    p->scope->bindings = b;
    *top = b;
    return b;
}

void bind_ordinary(struct parser *p, struct decl *d)
{
    struct binding *old, *b;

    if (d == NULL || d->name == NULL)
        return;
    old = d->name->ord;
    if (old != NULL) {
        d->hidden = old->decl;
        if (old->scope == p->scope)
            d->prior = old->decl;
    }
    b = new_binding(p, d->name, 0);
    if (b != NULL)
        b->decl = d;
}

struct decl *lookup_ordinary(struct parser *p, struct ident *id)
{
    (void)p;
    return id->ord != NULL ? id->ord->decl : NULL;
}

struct decl *typedef_name(struct parser *p, const struct tok *t)
{
    struct decl *d;

    if (t->kind != TK_IDENT || t->id->keyword != KW_NONE)
        return NULL;
    d = lookup_ordinary(p, t->id);
    return d != NULL && d->kind == D_TYPEDEF ? d : NULL;
}

struct tag *lookup_tag(struct parser *p, struct ident *id, int current_only)
{
    struct binding *b = id->tag;

    if (b == NULL || (current_only && b->scope != p->scope))
        return NULL;
    return b->tag;
}

void bind_tag(struct parser *p, struct tag *tag)
{
    struct binding *b;

    if (tag->name == NULL)
        return;
    b = new_binding(p, tag->name, 1);
    if (b != NULL)
        b->tag = tag;
}

/* ------------------------------------------------------ translation unit */

static int init_keywords(struct parser *p)
{
    size_t i;

    for (i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        struct ident *id = pp_intern(p->pp, keywords[i].name, strlen(keywords[i].name));

        if (id == NULL)
            return -1;
        id->keyword = keywords[i].keyword;
    }
    return 0;
}

/*
 * Parses the translation unit the preprocessor `pp` was set up with (C17 6.9) into
 * p->top. Returns 0, or -1 if any error was reported.
 */
int cc_parse(struct pp *pp, struct parser *p)
{
    struct node *tail = NULL;

    memset(p, 0, sizeof *p);
    p->pp = pp;
    p->main_file = pp->depth != 0 ? pp->files[0].name : "<input>";
    p->items = &p->top;
    if (init_keywords(p) < 0 || push_scope(p) == NULL)
        return -1;
    p->scope->is_file = 1;
    if (builtins_init(p) < 0)
        return -1;
    while (peek(p, 0)->kind != TK_EOF) {
        struct node *n;

        if (is_punct(p, P_SEMI)) {
            error_at(p, peek(p, 0), "extra ';' outside a function (C17 6.9)");
            (void)next(p);
            continue;
        }
        n = parse_declaration(p, 1, NULL);
        if (n == NULL)
            break;
        add_item(p, n);
        tail = n;
    }
    if (tail == NULL && pp->errors == 0)
        error_at(p, NULL, "a translation unit needs at least one declaration (C17 6.9)");
    return pp->errors != 0 ? -1 : 0;
}
