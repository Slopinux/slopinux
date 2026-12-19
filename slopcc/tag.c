/*
 * struct, union and enum specifiers (C17 6.7.2.1-6.7.2.3): member and enumerator
 * lists and tag scopes. A tag is declared in the current scope when its list follows
 * or the declaration is exactly `struct NAME ;`; otherwise a visible tag is used and
 * only an unknown one is declared (6.7.2.3p7-8). Each completed definition becomes an
 * N_TAGDEF item of the enclosing block or translation unit.
 */

#include <string.h>

#include "decl.h"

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
    tag->scope = p->scope;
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
    } else if (tag != NULL && defining && tag->defining) {
        /* C17 6.7.2.3p1; a new tag that is not bound keeps the two apart */
        error_at(p, name, "nested redefinition of '%s %s'", tag_word(kind), name->id->name);
        return new_tag(p, kind, name, name);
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
        {
            struct attr **after = &d->attrs_after;

            if (parse_attributes(p, &after) < 0)
                return -1;
        }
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
    tag->defining = 1;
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
    tag->defining = 0;
    return tag;
}

static struct tag *enum_body(struct parser *p, struct tag *tag, struct tok *lbrace)
{
    struct decl head, *tail = &head;
    unsigned count = 0;

    memset(&head, 0, sizeof head);
    tag->def_file = lbrace->file;
    tag->def_line = lbrace->line;
    tag->defining = 1;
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
        d->deftag = tag;
        d->name = name->id;
        d->file = name->file;
        d->line = name->line;
        {
            struct attr **after = &d->attrs_after;

            if (parse_attributes(p, &after) < 0)
                return NULL;
        }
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
    tag->defining = 0;
    return tag;
}

/* struct-or-union-specifier or enum-specifier; the keyword is the current token. */
struct type *tag_specifier(struct parser *p, struct specs *s)
{
    struct tok *kw = next(p), *name = NULL, *t;
    int kind = tok_keyword(kw) == KW_STRUCT ? TY_STRUCT
             : tok_keyword(kw) == KW_UNION ? TY_UNION : TY_ENUM;
    struct attr *attrs = NULL, **attrs_tail = &attrs;
    struct tag *tag;
    struct type *type;
    char buf[48];

    if (parse_attributes(p, &attrs_tail) < 0)
        return NULL;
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
        if (parse_attributes(p, &attrs_tail) < 0)
            return NULL;
        tag->attrs = attrs; /* in source order: after the keyword, then after the list */
        s->deftag = tag;
        tag_defined(p, tag);
    } else if (name != NULL) {
        tag = tag_for(p, kind, name, 0, is_punct(p, P_SEMI) && s->n_other == 0);
        if (tag == NULL)
            return NULL;
        if (attrs != NULL) {
            /* GCC ignores type attributes where the type is not defined, before and
             * after its definition, without a warning: refused (strictness, D-095) */
            pp_error_at(p->pp, attrs->file, attrs->line,
                        "__attribute__ on '%s %s' where it is not defined (GCC ignores it)",
                        tag_word(kind), name->id->name);
        }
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

