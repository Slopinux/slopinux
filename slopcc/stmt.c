/*
 * Statements and blocks (C17 6.8).
 *
 * A block item that starts with an identifier followed by ':' is a labeled
 * statement even when the identifier names a typedef (labels have their own name
 * space, 6.2.3); otherwise a typedef name starts a declaration. `else` binds to the
 * nearest `if` (6.8.4.1). Selection and iteration statements and each of their
 * substatements are blocks with their own scope (6.8.4p3, 6.8.5p5).
 */

#include <string.h>

#include "cc.h"

static struct node *substatement(struct parser *p)
{
    struct node *s;

    if (push_scope(p) == NULL)
        return NULL;
    s = parse_statement(p);
    pop_scope(p);
    return s;
}

static struct node *paren_expr(struct parser *p, const char *after)
{
    struct node *e;

    if (expect(p, P_LPAREN, after) < 0)
        return NULL;
    e = parse_expr(p);
    if (e == NULL || expect(p, P_RPAREN, "')'") < 0)
        return NULL;
    return e;
}

static struct node *if_statement(struct parser *p, struct tok *kw)
{
    struct node *n = new_node(p, N_IF, kw);

    if (n == NULL)
        return NULL;
    n->a = paren_expr(p, "'(' after 'if'");
    if (n->a == NULL)
        return NULL;
    n->b = substatement(p);
    if (n->b == NULL)
        return NULL;
    if (accept_keyword(p, KW_ELSE)) {
        n->c = substatement(p);
        if (n->c == NULL)
            return NULL;
    }
    return n;
}

static struct node *for_statement(struct parser *p, struct tok *kw)
{
    struct node *n = new_node(p, N_FOR, kw);

    if (n == NULL || expect(p, P_LPAREN, "'(' after 'for'") < 0)
        return NULL;
    if (starts_declaration(p)) {
        if (is_keyword(p, KW_STATIC_ASSERT)) {
            syntax(p, peek(p, 0), "_Static_assert is not allowed in a for statement");
            return NULL;
        }
        n->a = parse_declaration(p, 0, NULL);
        if (n->a == NULL)
            return NULL;
    } else {
        if (!is_punct(p, P_SEMI)) {
            struct tok *at = peek(p, 0);

            n->a = new_node(p, N_EXPR, at);
            if (n->a == NULL)
                return NULL;
            n->a->a = parse_expr(p);
            if (n->a->a == NULL)
                return NULL;
        }
        if (expect(p, P_SEMI, "';' in a for statement") < 0)
            return NULL;
    }
    if (!is_punct(p, P_SEMI)) {
        n->b = parse_expr(p);
        if (n->b == NULL)
            return NULL;
    }
    if (expect(p, P_SEMI, "';' in a for statement") < 0)
        return NULL;
    if (!is_punct(p, P_RPAREN)) {
        n->c = parse_expr(p);
        if (n->c == NULL)
            return NULL;
    }
    if (expect(p, P_RPAREN, "')' in a for statement") < 0)
        return NULL;
    n->d = substatement(p);
    return n->d != NULL ? n : NULL;
}

static struct node *jump_end(struct parser *p, struct node *n, const char *what)
{
    if (n == NULL || expect(p, P_SEMI, what) < 0)
        return NULL;
    return n;
}

static struct node *keyword_statement(struct parser *p, struct tok *t, int kw)
{
    struct node *n;

    switch (kw) {
    case KW_IF:
        (void)next(p);
        return if_statement(p, t);
    case KW_SWITCH: case KW_WHILE:
        (void)next(p);
        n = new_node(p, kw == KW_SWITCH ? N_SWITCH : N_WHILE, t);
        if (n == NULL)
            return NULL;
        n->a = paren_expr(p, kw == KW_SWITCH ? "'(' after 'switch'" : "'(' after 'while'");
        if (n->a == NULL)
            return NULL;
        n->b = substatement(p);
        return n->b != NULL ? n : NULL;
    case KW_DO:
        (void)next(p);
        n = new_node(p, N_DO, t);
        if (n == NULL)
            return NULL;
        n->b = substatement(p);
        if (n->b == NULL)
            return NULL;
        if (!accept_keyword(p, KW_WHILE)) {
            char buf[48];

            syntax(p, peek(p, 0), "expected 'while' after the body of 'do' before %s",
                   tok_spell(peek(p, 0), buf, sizeof buf));
            return NULL;
        }
        n->a = paren_expr(p, "'(' after 'while'");
        return jump_end(p, n->a != NULL ? n : NULL, "';' after 'do ... while (...)'");
    case KW_FOR:
        (void)next(p);
        if (push_scope(p) == NULL)
            return NULL;
        n = for_statement(p, t);
        pop_scope(p);
        return n;
    case KW_GOTO: {
        struct tok *name;

        (void)next(p);
        name = peek(p, 0);
        if (name->kind != TK_IDENT || name->id->keyword != KW_NONE) {
            char buf[48];

            syntax(p, name, "expected a label name after 'goto' before %s",
                   tok_spell(name, buf, sizeof buf));
            return NULL;
        }
        (void)next(p);
        n = new_node(p, N_GOTO, t);
        if (n != NULL)
            n->name = name->id;
        return jump_end(p, n, "';' after 'goto'");
    }
    case KW_CONTINUE:
        (void)next(p);
        return jump_end(p, new_node(p, N_CONTINUE, t), "';' after 'continue'");
    case KW_BREAK:
        (void)next(p);
        return jump_end(p, new_node(p, N_BREAK, t), "';' after 'break'");
    case KW_RETURN:
        (void)next(p);
        n = new_node(p, N_RETURN, t);
        if (n == NULL)
            return NULL;
        if (!is_punct(p, P_SEMI)) {
            n->a = parse_expr(p);
            if (n->a == NULL)
                return NULL;
        }
        return jump_end(p, n, "';' after 'return'");
    case KW_CASE:
        (void)next(p);
        n = new_node(p, N_CASE, t);
        if (n == NULL)
            return NULL;
        n->a = parse_const_expr(p);
        if (n->a == NULL || expect(p, P_COLON, "':' after 'case'") < 0)
            return NULL;
        n->b = parse_statement(p);
        return n->b != NULL ? n : NULL;
    case KW_DEFAULT:
        (void)next(p);
        n = new_node(p, N_DEFAULT, t);
        if (n == NULL || expect(p, P_COLON, "':' after 'default'") < 0)
            return NULL;
        n->b = parse_statement(p);
        return n->b != NULL ? n : NULL;
    case KW_ASM:
        return parse_asm_statement(p);
    default:
        return NULL;
    }
}

/* statement (C17 6.8) */
struct node *parse_statement(struct parser *p)
{
    struct tok *t = peek(p, 0);
    struct node *n;
    int kw = tok_keyword(t);

    if (enter(p, t, "statement") < 0)
        return NULL;
    if (t->kind == TK_IDENT && kw == KW_NONE && is_punct_tok(peek(p, 1), P_COLON)) {
        (void)next(p);
        (void)next(p);
        n = new_node(p, N_LABEL, t);
        if (n != NULL) {
            n->name = t->id;
            n->b = parse_statement(p);
            if (n->b == NULL)
                n = NULL;
        }
    } else if (is_punct_tok(t, P_LBRACE)) {
        if (push_scope(p) == NULL)
            n = NULL;
        else {
            n = parse_compound(p, NULL);
            pop_scope(p);
        }
    } else if (is_punct_tok(t, P_SEMI)) {
        (void)next(p);
        n = new_node(p, N_NULL, t);
    } else if (kw == KW_ATTRIBUTE) {
        struct attr *attrs = parse_attributes(p, NULL);

        n = attrs != NULL ? new_node(p, N_NULL, t) : NULL;
        if (n != NULL) {
            n->attrs = attrs;
            if (expect(p, P_SEMI, "';' after a statement attribute") < 0)
                n = NULL;
        }
    } else if (kw != KW_NONE && kw != KW_SIZEOF && kw != KW_ALIGNOF && kw != KW_GENERIC &&
               kw != KW_BUILTIN) {
        n = keyword_statement(p, t, kw);
        if (n == NULL && !p->pp->fatal) {
            char buf[48];

            syntax(p, t, "%s cannot start a statement here", tok_spell(t, buf, sizeof buf));
        }
    } else {
        n = new_node(p, N_EXPR, t);
        if (n != NULL) {
            n->a = parse_expr(p);
            if (n->a == NULL || expect(p, P_SEMI, "';' after an expression") < 0)
                n = NULL;
        }
    }
    leave(p);
    return n;
}

static void declare_func_name(struct parser *p, struct decl *func, struct tok *at)
{
    struct decl *d = cc_alloc(p, sizeof *d);
    struct type *c, *arr;

    if (d == NULL)
        return;
    /* C17 6.4.2.2: static const char __func__[] = "name"; */
    d->name = pp_intern(p->pp, "__func__", 8);
    c = qualify(p, new_type(p, TY_CHAR, at), Q_CONST);
    arr = derive(p, TY_ARRAY, c, at);
    if (d->name == NULL || arr == NULL)
        return;
    d->kind = D_VAR;
    d->storage = SC_STATIC;
    d->implicit = 1;
    d->type = arr;
    d->file = at->file;
    d->line = at->line;
    (void)func;
    bind_ordinary(p, d);
}

/*
 * compound-statement (C17 6.8.2); the caller has opened its scope. For a function
 * body `func` is the function (its parameters are already in scope).
 */
struct node *parse_compound(struct parser *p, struct decl *func)
{
    struct tok *lb = peek(p, 0);
    struct node *block, **saved = p->items;

    if (expect(p, P_LBRACE, "'{'") < 0)
        return NULL;
    block = new_node(p, N_BLOCK, lb);
    if (block == NULL)
        return NULL;
    if (func != NULL)
        declare_func_name(p, func, lb);
    p->items = &block->a;
    while (!is_punct(p, P_RBRACE)) {
        struct tok *t = peek(p, 0);
        struct node *item;

        if (t->kind == TK_EOF) {
            syntax(p, t, "expected '}' at end of input");
            break;
        }
        if (tok_keyword(t) == KW_ATTRIBUTE) {
            struct attr *attrs = parse_attributes(p, NULL);

            if (attrs == NULL)
                break;
            if (is_punct(p, P_SEMI)) {
                item = new_node(p, N_NULL, t);
                if (item != NULL)
                    item->attrs = attrs;
                (void)next(p);
            } else {
                item = parse_declaration(p, 0, attrs);
            }
        } else if (starts_declaration(p) &&
                   !(t->kind == TK_IDENT && is_punct_tok(peek(p, 1), P_COLON) &&
                     tok_keyword(t) == KW_NONE)) {
            item = parse_declaration(p, 0, NULL);
        } else {
            item = parse_statement(p);
        }
        if (item == NULL)
            break;
        add_item(p, item);
    }
    p->items = saved;
    if (p->pp->fatal || expect(p, P_RBRACE, "'}'") < 0)
        return NULL;
    return block;
}
