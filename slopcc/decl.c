/*
 * Declarations (C17 6.7, 6.9): declaration specifiers, struct/union/enum
 * specifiers, declarators, type names, initializers, _Static_assert, _Alignas and
 * function definitions.
 *
 * Typedef names (C17 6.7.8): an identifier is a type specifier when it names a
 * typedef in the current scope and no other type specifier has been seen yet; in a
 * parameter declaration an identifier in parentheses that names a typedef is taken
 * as a type (6.7.6.3p11). Every declared identifier is in scope from the end of its
 * declarator (6.2.1p7), so it can hide a typedef name inside its own initializer.
 *
 * Declarators are read inside out: a declarator is pointers, a direct declarator and
 * suffixes; its derivations are applied to the specifier type in the order pointers,
 * suffixes from right to left, then the nested declarator's own derivations.
 */

#include <string.h>

#include "cc.h"

enum { CTX_DECL, CTX_MEMBER, CTX_PARAM, CTX_TYPENAME };

/* How a declarator may be written. */
enum { DM_NAMED, DM_ABSTRACT, DM_EITHER };

/* One derivation of a declarator, in application order. */
struct dop {
    struct dop *next;
    const struct tok *at;
    unsigned char kind;       /* TY_POINTER, TY_ARRAY, TY_FUNC */
    unsigned char quals;      /* pointer */
    unsigned char array_static, array_quals;
    struct node *size;
    struct decl *params;
    unsigned nparams;
    unsigned char variadic;
    struct scope *pscope;     /* the parameters' prototype scope */
};

struct declarator {
    struct tok *name;         /* NULL when abstract */
    const struct tok *at;     /* where it starts */
    struct dop *head, *tail;
    struct attr *attrs;
};

static int parse_specifiers(struct parser *p, struct specs *s, int ctx);
static int declarator(struct parser *p, int mode, struct declarator *d);
static struct type *apply(struct parser *p, struct type *t, const struct declarator *dc);

static void dop_append(struct declarator *d, struct dop *op)
{
    op->next = NULL;
    if (d->tail == NULL)
        d->head = op;
    else
        d->tail->next = op;
    d->tail = op;
}

/* ------------------------------------------------------------- predicates */

static int is_type_keyword(int kw)
{
    switch (kw) {
    case KW_VOID: case KW_CHAR: case KW_SHORT: case KW_INT: case KW_LONG: case KW_FLOAT:
    case KW_DOUBLE: case KW_SIGNED: case KW_UNSIGNED: case KW_BOOL: case KW_COMPLEX:
    case KW_IMAGINARY: case KW_STRUCT: case KW_UNION: case KW_ENUM: case KW_CONST:
    case KW_VOLATILE: case KW_RESTRICT: case KW_ATOMIC: case KW_ALIGNAS: case KW_INT128:
        return 1;
    default:
        return 0;
    }
}

/* Whether token n starts a type name (C17 6.7.7): specifiers, qualifiers or a
 * typedef name. */
int starts_type_name(struct parser *p, unsigned n)
{
    struct tok *t = peek(p, n);

    return is_type_keyword(tok_keyword(t)) || typedef_name(p, t) != NULL;
}

/* Whether the current token starts a declaration (not a label: see stmt.c). */
int starts_declaration(struct parser *p)
{
    switch (tok_keyword(peek(p, 0))) {
    case KW_TYPEDEF: case KW_EXTERN: case KW_STATIC: case KW_AUTO: case KW_REGISTER:
    case KW_THREAD_LOCAL: case KW_INLINE: case KW_NORETURN: case KW_STATIC_ASSERT:
        return 1;
    default:
        return starts_type_name(p, 0);
    }
}

/* ---------------------------------------------------- struct, union, enum */

static struct tag *new_tag(struct parser *p, int kind, struct tok *name, const struct tok *at)
{
    struct tag *tag = cc_alloc(p, sizeof *tag);
    const struct tok *where = name != NULL ? name : at;

    if (tag == NULL)
        return NULL;
    tag->kind = (unsigned char)kind;
    tag->name = name != NULL ? name->id : NULL;
    tag->file = where->file;
    tag->line = where->line;
    return tag;
}

static const char *tag_word(int kind)
{
    return kind == TY_STRUCT ? "struct" : kind == TY_UNION ? "union" : "enum";
}

/*
 * The tag for `struct NAME` (C17 6.7.2.3). `defining`: a list follows; `alone`: the
 * declaration is exactly `struct NAME ;`. Both declare the tag in the current scope;
 * otherwise a visible tag is used and only an unknown one is declared.
 */
static struct tag *tag_for(struct parser *p, int kind, struct tok *name, int defining,
                           int alone)
{
    struct tag *tag = lookup_tag(p, name->id, defining || alone);

    if (tag != NULL && tag->kind != kind) {
        error_at(p, name, "'%s' declared as a %s and used as a %s", name->id->name,
                 tag_word(tag->kind), tag_word(kind));
        tag = NULL;
    } else if (tag != NULL && defining && tag->defined) {
        error_at(p, name, "redefinition of '%s %s'", tag_word(kind), name->id->name);
        tag = NULL;
    }
    if (tag == NULL) {
        if (kind == TY_ENUM && !defining) {
            error_at(p, name, "'enum %s' used before its definition (C17 6.7.2.3p3)",
                     name->id->name);
        }
        tag = new_tag(p, kind, name, name);
        if (tag == NULL)
            return NULL;
        bind_tag(p, tag);
    }
    return tag;
}

static void tag_defined(struct parser *p, struct tag *tag)
{
    struct node *n = new_node(p, N_TAGDEF, NULL);

    if (n == NULL)
        return;
    n->file = tag->def_file;
    n->line = tag->def_line;
    n->tag = tag;
    add_item(p, n);
}

static int member_declaration(struct parser *p, struct decl **tail, unsigned *count)
{
    struct tok *at = peek(p, 0);
    struct specs s;
    struct decl *d;
    int first = 1;

    if (is_keyword(p, KW_STATIC_ASSERT)) {
        struct node *sa = parse_static_assert(p);

        d = cc_alloc(p, sizeof *d);
        if (sa == NULL || d == NULL)
            return -1;
        d->kind = D_NONE;
        d->file = sa->file;
        d->line = sa->line;
        d->assert_expr = sa->a;
        d->assert_msg = sa->b;
        (*tail)->next = d;
        *tail = d;
        return 0;
    }
    memset(&s, 0, sizeof s);
    if (parse_specifiers(p, &s, CTX_MEMBER) < 0)
        return -1;
    if (s.at == NULL) {
        char buf[48];

        syntax(p, at, "expected a member declaration before %s", tok_spell(at, buf, sizeof buf));
        return -1;
    }
    for (;;) {
        struct declarator dc;
        struct type *t = s.type;

        memset(&dc, 0, sizeof dc);
        if (++*count > CC_MAX_MEMBERS) {
            syntax(p, at, "more than %u members in one struct or union", CC_MAX_MEMBERS);
            return -1;
        }
        d = cc_alloc(p, sizeof *d);
        if (d == NULL)
            return -1;
        d->kind = D_MEMBER;
        d->file = at->file;
        d->line = at->line;
        if (first)
            d->deftag = s.deftag;
        d->align = s.align;
        d->attrs = s.attrs;
        if (is_punct(p, P_SEMI) && first) {
            /* no declarator: an anonymous struct or union member, or nothing (14c) */
            if (t == NULL || (t->kind != TY_STRUCT && t->kind != TY_UNION) ||
                t->tag == NULL || t->tag->name != NULL || t->tdef != NULL)
                d->kind = D_NONE;
            d->type = t;
            (*tail)->next = d;
            *tail = d;
            break;
        }
        if (!is_punct(p, P_COLON)) {
            if (declarator(p, DM_NAMED, &dc) < 0)
                return -1;
            d->name = dc.name->id;
            d->file = dc.name->file;
            d->line = dc.name->line;
            t = apply(p, t, &dc);
            if (t == NULL)
                return -1;
        }
        d->type = t;
        if (accept(p, P_COLON)) {
            d->width = parse_const_expr(p);
            if (d->width == NULL)
                return -1;
        }
        d->attrs = parse_attributes(p, dc.attrs != NULL ? dc.attrs : d->attrs);
        (*tail)->next = d;
        *tail = d;
        first = 0;
        if (!accept(p, P_COMMA))
            break;
    }
    return expect(p, P_SEMI, "';' after a member declaration");
}

static struct tag *struct_body(struct parser *p, struct tag *tag, struct tok *lbrace)
{
    struct decl head, *tail = &head;
    unsigned count = 0;

    if (enter(p, lbrace, "struct or union definition") < 0)
        return NULL;
    memset(&head, 0, sizeof head);
    tag->def_file = lbrace->file;
    tag->def_line = lbrace->line;
    while (!is_punct(p, P_RBRACE) && peek(p, 0)->kind != TK_EOF) {
        if (member_declaration(p, &tail, &count) < 0) {
            leave(p);
            return NULL;
        }
    }
    leave(p);
    if (expect(p, P_RBRACE, "'}'") < 0)
        return NULL;
    if (head.next == NULL)
        error_at(p, lbrace, "%s with no members (C17 6.7.2.1)", tag_word(tag->kind));
    tag->members = head.next;
    tag->defined = 1;
    return tag;
}

static struct tag *enum_body(struct parser *p, struct tag *tag, struct tok *lbrace)
{
    struct decl head, *tail = &head;
    unsigned count = 0;

    memset(&head, 0, sizeof head);
    tag->def_file = lbrace->file;
    tag->def_line = lbrace->line;
    while (!is_punct(p, P_RBRACE)) {
        struct tok *name = peek(p, 0);
        struct decl *d;
        char buf[48];

        if (name->kind != TK_IDENT || name->id->keyword != KW_NONE) {
            syntax(p, name, "expected an enumerator name before %s",
                   tok_spell(name, buf, sizeof buf));
            return NULL;
        }
        (void)next(p);
        if (++count > CC_MAX_ENUMS) {
            syntax(p, name, "more than %u enumerators in one enum", CC_MAX_ENUMS);
            return NULL;
        }
        d = cc_alloc(p, sizeof *d);
        if (d == NULL)
            return NULL;
        d->kind = D_ENUMCONST;
        d->name = name->id;
        d->file = name->file;
        d->line = name->line;
        d->attrs = parse_attributes(p, NULL);
        if (accept(p, P_ASSIGN)) {
            d->value = parse_const_expr(p);
            if (d->value == NULL)
                return NULL;
        }
        d->type = new_type(p, TY_INT, name); /* C17 6.7.2.2p3 */
        bind_ordinary(p, d);               /* in scope after its enumerator */
        tail->next = d;
        tail = d;
        if (!accept(p, P_COMMA))
            break;
    }
    if (expect(p, P_RBRACE, "'}' or ',' in an enumerator list") < 0)
        return NULL;
    if (head.next == NULL)
        error_at(p, lbrace, "enum with no enumerators (C17 6.7.2.2)");
    tag->enumerators = head.next;
    tag->defined = 1;
    return tag;
}

/* struct-or-union-specifier or enum-specifier; the keyword is the current token. */
static struct type *tag_specifier(struct parser *p, struct specs *s)
{
    struct tok *kw = next(p), *name = NULL, *t;
    int kind = tok_keyword(kw) == KW_STRUCT ? TY_STRUCT
             : tok_keyword(kw) == KW_UNION ? TY_UNION : TY_ENUM;
    struct attr *attrs = parse_attributes(p, NULL);
    struct tag *tag;
    struct type *type;
    char buf[48];

    t = peek(p, 0);
    if (t->kind == TK_IDENT && t->id->keyword == KW_NONE)
        name = next(p);
    if (is_punct(p, P_LBRACE)) {
        struct tok *lbrace = next(p);

        tag = name != NULL ? tag_for(p, kind, name, 1, 0) : new_tag(p, kind, NULL, kw);
        if (tag == NULL)
            return NULL;
        tag = kind == TY_ENUM ? enum_body(p, tag, lbrace) : struct_body(p, tag, lbrace);
        if (tag == NULL)
            return NULL;
        tag->attrs = parse_attributes(p, attrs);
        s->deftag = tag;
        tag_defined(p, tag);
    } else if (name != NULL) {
        tag = tag_for(p, kind, name, 0, is_punct(p, P_SEMI) && s->n_other == 0);
        if (tag == NULL)
            return NULL;
        if (attrs != NULL)
            tag->attrs = attrs;
    } else {
        syntax(p, t, "expected '{' or a tag name after '%s' before %s", tag_word(kind),
               tok_spell(t, buf, sizeof buf));
        return NULL;
    }
    type = new_type(p, kind, kw);
    if (type != NULL)
        type->tag = tag;
    return type;
}

/* ------------------------------------------------------------- specifiers */

static void set_storage(struct parser *p, struct specs *s, struct tok *t, int sc)
{
    if (s->storage != SC_NONE)
        error_at(p, t, "multiple storage classes in declaration specifiers");
    s->storage = (unsigned char)sc;
}

/* _Alignas ( type-name ) or _Alignas ( constant-expression ); at the keyword. */
struct node *parse_alignas(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_ALIGNAS, kw);

    if (n == NULL || expect(p, P_LPAREN, "'(' after '_Alignas'") < 0)
        return NULL;
    if (starts_type_name(p, 0)) {
        n->type = parse_type_name(p, NULL);
        if (n->type == NULL)
            return NULL;
    } else {
        n->a = parse_const_expr(p);
        if (n->a == NULL)
            return NULL;
    }
    if (expect(p, P_RPAREN, "')'") < 0)
        return NULL;
    return n;
}

/*
 * Declaration specifiers (C17 6.7) into *s; ctx limits what may appear (member
 * declarations and type names have no storage classes or function specifiers).
 * s->at stays NULL when there were none. Returns -1 after a fatal error.
 */
static int parse_specifiers(struct parser *p, struct specs *s, int ctx)
{
    for (;;) {
        struct tok *t = peek(p, 0);
        int kw = tok_keyword(t);
        char buf[48];

        if (kw == KW_NONE && t->kind == TK_IDENT && !s->seen_type) {
            struct decl *td = typedef_name(p, t);

            if (td == NULL)
                break;
            (void)next(p);
            s->other = cc_alloc(p, sizeof *s->other);
            if (s->other == NULL)
                return -1;
            *s->other = *td->type;
            s->other->tdef = td;
            s->n_other++;
            s->seen_type = 1;
            if (s->at == NULL)
                s->at = t;
            continue;
        }
        switch (kw) {
        case KW_TYPEDEF: case KW_EXTERN: case KW_STATIC: case KW_AUTO: case KW_REGISTER:
        case KW_THREAD_LOCAL: case KW_INLINE: case KW_NORETURN:
            if (ctx == CTX_MEMBER || ctx == CTX_TYPENAME) {
                syntax(p, t, "%s not allowed in a %s", tok_spell(t, buf, sizeof buf),
                       ctx == CTX_MEMBER ? "member declaration" : "type name");
                return -1;
            }
            break;
        default:
            break;
        }
        switch (kw) {
        case KW_TYPEDEF: set_storage(p, s, t, SC_TYPEDEF); break;
        case KW_EXTERN: set_storage(p, s, t, SC_EXTERN); break;
        case KW_STATIC: set_storage(p, s, t, SC_STATIC); break;
        case KW_AUTO: set_storage(p, s, t, SC_AUTO); break;
        case KW_REGISTER: set_storage(p, s, t, SC_REGISTER); break;
        case KW_THREAD_LOCAL:
            if (s->thread_local)
                error_at(p, t, "duplicate '_Thread_local'");
            s->thread_local = 1;
            break;
        case KW_INLINE: s->is_inline = 1; break;
        case KW_NORETURN: s->is_noreturn = 1; break;
        case KW_CONST: s->quals |= Q_CONST; break;
        case KW_VOLATILE: s->quals |= Q_VOLATILE; break;
        case KW_RESTRICT: s->quals |= Q_RESTRICT; break;
        case KW_ATOMIC:
            syntax(p, t, "_Atomic is not supported (an optional feature of C17)");
            return -1;
        case KW_COMPLEX: case KW_IMAGINARY:
            syntax(p, t, "%s is not supported (an optional feature of C17)",
                   tok_spell(t, buf, sizeof buf));
            return -1;
        case KW_VOID: s->n_void++; s->seen_type = 1; break;
        case KW_CHAR: s->n_char++; s->seen_type = 1; break;
        case KW_SHORT: s->n_short++; s->seen_type = 1; break;
        case KW_INT: s->n_int++; s->seen_type = 1; break;
        case KW_LONG: s->n_long++; s->seen_type = 1; break;
        case KW_FLOAT: s->n_float++; s->seen_type = 1; break;
        case KW_DOUBLE: s->n_double++; s->seen_type = 1; break;
        case KW_SIGNED: s->n_signed++; s->seen_type = 1; break;
        case KW_UNSIGNED: s->n_unsigned++; s->seen_type = 1; break;
        case KW_BOOL: s->n_bool++; s->seen_type = 1; break;
        case KW_INT128: s->n_int128++; s->seen_type = 1; break;
        case KW_STRUCT: case KW_UNION: case KW_ENUM: {
            struct type *ty;

            if (s->at == NULL)
                s->at = t;
            ty = tag_specifier(p, s);
            if (ty == NULL)
                return -1;
            s->other = ty;
            s->n_other++;
            s->seen_type = 1;
            continue;
        }
        case KW_ALIGNAS: {
            struct node *a, **tail;

            if (s->at == NULL)
                s->at = t;
            a = parse_alignas(p);
            if (a == NULL)
                return -1;
            for (tail = &s->align; *tail != NULL; tail = &(*tail)->next)
                ;
            *tail = a;
            continue;
        }
        case KW_ATTRIBUTE:
            if (s->at == NULL)
                s->at = t;
            s->attrs = parse_attributes(p, s->attrs);
            if (p->pp->fatal)
                return -1;
            continue;
        default:
            if (s->at != NULL)
                specs_type(p, s);
            return 0;
        }
        if (s->at == NULL)
            s->at = t;
        (void)next(p);
    }
    if (s->at != NULL)
        specs_type(p, s);
    return 0;
}

/* ------------------------------------------------------------- declarators */

static int pointer_quals(struct parser *p, unsigned *quals, struct attr **attrs)
{
    for (;;) {
        int kw = tok_keyword(peek(p, 0));

        if (kw == KW_CONST)
            *quals |= Q_CONST;
        else if (kw == KW_VOLATILE)
            *quals |= Q_VOLATILE;
        else if (kw == KW_RESTRICT)
            *quals |= Q_RESTRICT;
        else if (kw == KW_ATOMIC) {
            syntax(p, peek(p, 0), "_Atomic is not supported (an optional feature of C17)");
            return -1;
        } else if (kw == KW_ATTRIBUTE) {
            *attrs = parse_attributes(p, *attrs);
            if (p->pp->fatal)
                return -1;
            continue;
        } else {
            return 0;
        }
        (void)next(p);
    }
}

static struct dop *new_dop(struct parser *p, int kind, const struct tok *at)
{
    struct dop *op = cc_alloc(p, sizeof *op);

    if (op != NULL) {
        op->kind = (unsigned char)kind;
        op->at = at;
    }
    return op;
}

/* [ ... ] after a declarator; at '['. */
static struct dop *array_suffix(struct parser *p)
{
    struct tok *lb = next(p);
    struct dop *op = new_dop(p, TY_ARRAY, lb);
    unsigned quals = 0;
    struct attr *ignored = NULL;

    if (op == NULL)
        return NULL;
    if (accept_keyword(p, KW_STATIC))
        op->array_static = 1;
    if (pointer_quals(p, &quals, &ignored) < 0)
        return NULL;
    if (ignored != NULL) {
        syntax(p, lb, "__attribute__ inside an array declarator is not supported");
        return NULL;
    }
    op->array_quals = (unsigned char)quals;
    if (!op->array_static && accept_keyword(p, KW_STATIC))
        op->array_static = 1;
    if (is_punct(p, P_STAR) && is_punct_tok(peek(p, 1), P_RBRACKET)) {
        syntax(p, peek(p, 0), "variable length arrays are not supported ([*])");
        return NULL;
    }
    if (!is_punct(p, P_RBRACKET)) {
        op->size = parse_assign(p);
        if (op->size == NULL)
            return NULL;
    } else if (op->array_static) {
        syntax(p, peek(p, 0), "'static' in an array declarator needs a size");
        return NULL;
    }
    if (expect(p, P_RBRACKET, "']'") < 0)
        return NULL;
    return op;
}

/* ( parameter-type-list ) after a declarator; at '('. */
static struct dop *function_suffix(struct parser *p)
{
    struct tok *lp = next(p);
    struct dop *op = new_dop(p, TY_FUNC, lp);
    struct decl head, *tail = &head;

    if (op == NULL)
        return NULL;
    memset(&head, 0, sizeof head);
    if (is_punct(p, P_RPAREN)) {
        syntax(p, lp, "a function declarator needs a parameter list; write (void) for "
               "none (old-style declarations are not supported)");
        return NULL;
    }
    if (is_keyword(p, KW_VOID) && is_punct_tok(peek(p, 1), P_RPAREN)) {
        (void)next(p);
        (void)next(p);
        return op;
    }
    if (enter(p, lp, "parameter list") < 0)
        return NULL;
    op->pscope = push_scope(p);
    if (op->pscope == NULL)
        return NULL;
    for (;;) {
        struct tok *at = peek(p, 0);
        struct declarator dc;
        struct specs s;
        struct decl *d;
        struct type *t;
        char buf[48];

        if (is_punct(p, P_ELLIPSIS)) {
            if (op->nparams == 0) {
                syntax(p, at, "'...' needs a named parameter before it");
                return NULL;
            }
            (void)next(p);
            op->variadic = 1;
            break;
        }
        memset(&s, 0, sizeof s);
        if (parse_specifiers(p, &s, CTX_PARAM) < 0)
            return NULL;
        if (s.at == NULL) {
            if (at->kind == TK_IDENT && at->id->keyword == KW_NONE)
                syntax(p, at, "unknown type name %s (old-style identifier lists are not "
                       "supported)", tok_spell(at, buf, sizeof buf));
            else
                syntax(p, at, "expected a parameter declaration before %s",
                       tok_spell(at, buf, sizeof buf));
            return NULL;
        }
        if (++op->nparams > CC_MAX_PARAMS) {
            syntax(p, at, "more than %u parameters", CC_MAX_PARAMS);
            return NULL;
        }
        memset(&dc, 0, sizeof dc);
        if (declarator(p, DM_EITHER, &dc) < 0)
            return NULL;
        d = cc_alloc(p, sizeof *d);
        if (d == NULL)
            return NULL;
        d->kind = D_PARAM;
        d->storage = s.storage;
        d->align = s.align;
        d->deftag = s.deftag;
        d->file = dc.name != NULL ? dc.name->file : at->file;
        d->line = dc.name != NULL ? dc.name->line : at->line;
        d->name = dc.name != NULL ? dc.name->id : NULL;
        t = apply(p, s.type, &dc);
        if (t == NULL)
            return NULL;
        d->type = t;
        d->attrs = parse_attributes(p, dc.attrs != NULL ? dc.attrs : s.attrs);
        bind_ordinary(p, d);
        tail->next = d;
        tail = d;
        if (!accept(p, P_COMMA))
            break;
    }
    pop_scope(p);
    leave(p);
    if (expect(p, P_RPAREN, "')' after the parameters") < 0)
        return NULL;
    op->params = head.next;
    return op;
}

/* Whether '(' at peek(0) opens a nested declarator rather than parameters. */
static int nested_declarator(struct parser *p, int mode)
{
    struct tok *t = peek(p, 1);
    int kw = tok_keyword(t);

    if (mode == DM_NAMED)
        return 1;
    if (is_punct_tok(t, P_STAR) || is_punct_tok(t, P_LPAREN) || is_punct_tok(t, P_LBRACKET) ||
        kw == KW_ATTRIBUTE)
        return 1;
    if (mode == DM_EITHER && t->kind == TK_IDENT && kw == KW_NONE)
        return typedef_name(p, t) == NULL; /* C17 6.7.6.3p11 */
    return 0;
}

/*
 * A declarator (DM_NAMED), an abstract declarator (DM_ABSTRACT, possibly empty) or
 * either (DM_EITHER, parameters) into *d. Returns -1 after a fatal error.
 */
static int declarator(struct parser *p, int mode, struct declarator *d)
{
    struct tok *start = peek(p, 0);
    struct dop *ptrs = NULL, *ptail = NULL, *suffixes = NULL, *op;
    struct declarator inner;
    char buf[48];

    if (enter(p, start, "declarator") < 0)
        return -1;
    memset(&inner, 0, sizeof inner);
    d->at = start;
    while (is_punct(p, P_STAR)) {
        unsigned quals = 0;

        op = new_dop(p, TY_POINTER, next(p));
        if (op == NULL || pointer_quals(p, &quals, &d->attrs) < 0)
            return -1;
        op->quals = (unsigned char)quals;
        if (ptail == NULL)
            ptrs = op;
        else
            ptail->next = op;
        ptail = op;
    }
    {
        struct tok *t = peek(p, 0);

        if (t->kind == TK_IDENT && t->id->keyword == KW_NONE && mode != DM_ABSTRACT) {
            d->name = next(p);
        } else if (is_punct_tok(t, P_LPAREN) && nested_declarator(p, mode)) {
            (void)next(p);
            if (declarator(p, mode, &inner) < 0)
                return -1;
            if (expect(p, P_RPAREN, "')'") < 0)
                return -1;
            d->name = inner.name;
            if (inner.attrs != NULL) {
                struct attr *a = inner.attrs;

                while (a->next != NULL)
                    a = a->next;
                a->next = d->attrs;
                d->attrs = inner.attrs;
            }
        } else if (mode == DM_NAMED) {
            if (t->kind == TK_EOF)
                syntax(p, t, "expected an identifier or '(' at end of input");
            else
                syntax(p, t, "expected an identifier or '(' before %s",
                       tok_spell(t, buf, sizeof buf));
            return -1;
        }
    }
    /* suffixes, collected in reverse */
    for (;;) {
        if (is_punct(p, P_LBRACKET))
            op = array_suffix(p);
        else if (is_punct(p, P_LPAREN))
            op = function_suffix(p);
        else
            break;
        if (op == NULL)
            return -1;
        op->next = suffixes;
        suffixes = op;
    }
    leave(p);
    for (op = ptrs; op != NULL;) {
        struct dop *n = op->next;

        dop_append(d, op);
        op = n;
    }
    for (op = suffixes; op != NULL;) {
        struct dop *n = op->next;

        dop_append(d, op);
        op = n;
    }
    for (op = inner.head; op != NULL;) {
        struct dop *n = op->next;

        dop_append(d, op);
        op = n;
    }
    return 0;
}

/* The specifier type with the declarator's derivations applied. */
static struct type *apply(struct parser *p, struct type *t, const struct declarator *dc)
{
    struct dop *op;

    for (op = dc->head; op != NULL && t != NULL; op = op->next) {
        struct decl *pd;
        unsigned depth;

        t = derive(p, op->kind, t, op->at);
        if (t == NULL)
            return NULL;
        t->quals = op->quals;
        t->size = op->size;
        t->array_static = op->array_static;
        t->array_quals = op->array_quals;
        t->params = op->params;
        t->nparams = op->nparams;
        t->variadic = op->variadic;
        /* the tree depth also covers array sizes and parameter types (dump.c) */
        depth = t->depth;
        if (op->size != NULL && op->size->depth + 1u > depth)
            depth = op->size->depth + 1u;
        for (pd = op->params; pd != NULL; pd = pd->next)
            if (pd->type != NULL && pd->type->depth + 1u > depth)
                depth = pd->type->depth + 1u;
        if (depth > CC_MAX_TREE_DEPTH) {
            syntax(p, op->at, "type too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
            return NULL;
        }
        t->depth = (unsigned short)depth;
    }
    return t;
}

/* type-name (C17 6.7.7). *deftag (if not NULL) receives a tag it defines. */
struct type *parse_type_name(struct parser *p, struct tag **deftag)
{
    struct tok *at = peek(p, 0);
    struct declarator dc;
    struct specs s;
    char buf[48];

    memset(&s, 0, sizeof s);
    if (parse_specifiers(p, &s, CTX_TYPENAME) < 0)
        return NULL;
    if (s.at == NULL) {
        syntax(p, at, "expected a type name before %s", tok_spell(at, buf, sizeof buf));
        return NULL;
    }
    if (s.attrs != NULL || s.align != NULL) {
        syntax(p, at, "%s in a type name", s.attrs != NULL ? "__attribute__" : "_Alignas");
        return NULL;
    }
    memset(&dc, 0, sizeof dc);
    if (declarator(p, DM_ABSTRACT, &dc) < 0)
        return NULL;
    if (deftag != NULL)
        *deftag = s.deftag;
    return apply(p, s.type, &dc);
}

/* ------------------------------------------------------------ initializers */

static struct node *init_list(struct parser *p)
{
    struct tok *lb = next(p);
    struct node *list = new_node(p, N_INIT_LIST, lb), *tail = NULL;
    unsigned depth = 1;

    if (list == NULL || enter(p, lb, "initializer") < 0)
        return NULL;
    if (is_punct(p, P_RBRACE))
        error_at(p, lb, "empty initializer braces (not C17)");
    while (!is_punct(p, P_RBRACE)) {
        struct tok *at = peek(p, 0);
        struct node *item = new_node(p, N_INIT_ITEM, at), *dtail = NULL;

        if (item == NULL)
            return NULL;
        while (is_punct(p, P_LBRACKET) || is_punct(p, P_DOT)) {
            struct tok *dt = next(p);
            struct node *des = new_node(p, N_DESIG, dt);

            if (des == NULL)
                return NULL;
            if (dt->punct == P_LBRACKET) {
                des->a = parse_const_expr(p);
                if (des->a == NULL || expect(p, P_RBRACKET, "']'") < 0)
                    return NULL;
            } else {
                struct tok *name = peek(p, 0);
                char buf[48];

                if (name->kind != TK_IDENT || name->id->keyword != KW_NONE) {
                    syntax(p, name, "expected a member name after '.' before %s",
                           tok_spell(name, buf, sizeof buf));
                    return NULL;
                }
                des->name = next(p)->id;
            }
            (void)node_list_append(&item->a, &dtail, des);
        }
        if (item->a != NULL && expect(p, P_ASSIGN, "'=' after a designator") < 0)
            return NULL;
        item->b = parse_initializer(p);
        if (item->b == NULL)
            return NULL;
        if (item->b->depth + 1u > depth)
            depth = item->b->depth + 1u;
        (void)node_list_append(&list->a, &tail, item);
        if (!accept(p, P_COMMA))
            break;
    }
    leave(p);
    if (expect(p, P_RBRACE, "'}' or ',' in an initializer list") < 0)
        return NULL;
    if (depth > CC_MAX_TREE_DEPTH) {
        syntax(p, lb, "initializer too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
        return NULL;
    }
    list->depth = depth;
    return list;
}

/* initializer (C17 6.7.9): an assignment expression or a braced list. */
struct node *parse_initializer(struct parser *p)
{
    if (is_punct(p, P_LBRACE))
        return init_list(p);
    return parse_assign(p);
}

/* _Static_assert ( constant-expression , string-literal ) ; at the keyword. */
struct node *parse_static_assert(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_STATIC_ASSERT, kw);

    if (n == NULL || expect(p, P_LPAREN, "'(' after '_Static_assert'") < 0)
        return NULL;
    n->a = parse_const_expr(p);
    if (n->a == NULL || expect(p, P_COMMA, "',' and a message in _Static_assert") < 0)
        return NULL;
    if (peek(p, 0)->kind != TK_STRING) {
        char buf[48];

        syntax(p, peek(p, 0), "expected a string literal before %s",
               tok_spell(peek(p, 0), buf, sizeof buf));
        return NULL;
    }
    n->b = parse_strings(p);
    if (n->b == NULL || expect(p, P_RPAREN, "')'") < 0 ||
        expect(p, P_SEMI, "';' after _Static_assert") < 0)
        return NULL;
    return n;
}

/* ------------------------------------------------------------ declarations */

static int decl_kind(const struct specs *s, const struct type *t)
{
    if (s->storage == SC_TYPEDEF)
        return D_TYPEDEF;
    return is_function_type(t) ? D_FUNC : D_VAR;
}

static struct node *function_definition(struct parser *p, struct node *n, struct decl *d,
                                        struct dop *fop)
{
    struct decl *saved = p->func;

    if (d->kind != D_FUNC) {
        syntax(p, peek(p, 0), "a typedef cannot have a function body");
        return NULL;
    }
    n->kind = N_FUNCDEF;
    n->decl = d;
    p->func = d;
    if (fop->pscope != NULL)
        reopen_scope(p, fop->pscope);
    else if (push_scope(p) == NULL)
        return NULL;
    d->body = parse_compound(p, d);
    pop_scope(p);
    p->func = saved;
    return d->body != NULL ? n : NULL;
}

/*
 * A declaration (C17 6.7), or at file scope also a function definition (6.9.1) or a
 * static assertion. `pre` holds __attribute__ lists already read in front of it.
 * Returns an N_DECL, N_FUNCDEF or N_STATIC_ASSERT node; NULL after a fatal error.
 */
struct node *parse_declaration(struct parser *p, int file_scope, struct attr *pre)
{
    struct tok *at = peek(p, 0);
    struct node *n;
    struct decl head, *tail = &head;
    struct specs s;
    int first = 1;
    char buf[48];

    if (is_keyword(p, KW_STATIC_ASSERT) && pre == NULL)
        return parse_static_assert(p);
    if (is_keyword(p, KW_ASM)) {
        unsupported(p, at, "__asm__ outside a function");
        return NULL;
    }
    memset(&s, 0, sizeof s);
    s.attrs = pre;
    if (pre != NULL)
        s.at = at;
    if (parse_specifiers(p, &s, CTX_DECL) < 0)
        return NULL;
    if (s.at == NULL) {
        if (at->kind == TK_IDENT && at->id->keyword == KW_NONE)
            syntax(p, at, "unknown type name %s (C17 has no implicit int)",
                   tok_spell(at, buf, sizeof buf));
        else if (at->kind == TK_EOF)
            syntax(p, at, "expected a declaration at end of input");
        else
            syntax(p, at, "expected a declaration before %s", tok_spell(at, buf, sizeof buf));
        return NULL;
    }
    if (s.type == NULL && s.seen_type)
        return NULL;
    n = new_node(p, N_DECL, s.at);
    if (n == NULL)
        return NULL;
    n->tag = s.deftag;
    memset(&head, 0, sizeof head);
    if (accept(p, P_SEMI))
        return n; /* only a tag declaration, or nothing (14c) */
    for (;;) {
        struct declarator dc;
        struct decl *d = cc_alloc(p, sizeof *d);

        if (d == NULL)
            return NULL;
        memset(&dc, 0, sizeof dc);
        if (declarator(p, DM_NAMED, &dc) < 0)
            return NULL;
        d->name = dc.name->id;
        d->file = dc.name->file;
        d->line = dc.name->line;
        d->type = apply(p, s.type, &dc);
        if (d->type == NULL && !p->pp->fatal)
            return NULL;
        d->storage = s.storage;
        d->thread_local = s.thread_local;
        d->is_inline = s.is_inline;
        d->is_noreturn = s.is_noreturn;
        d->align = s.align;
        d->kind = (unsigned char)decl_kind(&s, d->type);
        d->attrs = s.attrs;
        if (dc.attrs != NULL) {
            struct attr *a = dc.attrs;

            while (a->next != NULL)
                a = a->next;
            a->next = d->attrs;
            d->attrs = dc.attrs;
        }
        if (skip_gnu_decl_suffix(p, d) < 0)
            return NULL;
        if (first)
            d->deftag = s.deftag;
        bind_ordinary(p, d);
        tail->next = d;
        tail = d;
        if (first && file_scope && is_punct(p, P_LBRACE) && dc.tail != NULL &&
            dc.tail->kind == TY_FUNC) {
            n->decl = head.next;
            return function_definition(p, n, d, dc.tail);
        }
        first = 0;
        if (accept(p, P_ASSIGN)) {
            d->init = parse_initializer(p);
            if (d->init == NULL)
                return NULL;
        }
        if (!accept(p, P_COMMA))
            break;
    }
    if (expect(p, P_SEMI, "';' after a declaration") < 0)
        return NULL;
    n->decl = head.next;
    return n;
}
