/*
 * Statements and blocks (C17 6.8).
 *
 * A block item that starts with an identifier followed by ':' is a labeled
 * statement even when the identifier names a typedef (labels have their own name
 * space, 6.2.3); otherwise a typedef name starts a declaration. `else` binds to the
 * nearest `if` (6.8.4.1). Selection and iteration statements and each of their
 * substatements are blocks with their own scope (6.8.4p3, 6.8.5p5): every if, switch,
 * while, do and for opens one around the whole statement, and substatement() one
 * around each substatement.
 *
 * Sequences are parsed in loops, not by recursion, and kept flat in the tree: an
 * `else if` chain is one N_IF with its further arms in d, and a run of labels before
 * one statement is one label node with the others in d (cc.h).
 */

#include <string.h>

#include "cc.h"

static struct node *substatement(struct parser *p)
{
    struct node *s;

    if (push_scope(p, SK_STATEMENT, peek(p, 0)) == NULL)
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

/* if, with `else if` arms read in a loop; the caller has opened the statement's
 * scope. Each `else if` opens two more scopes (the else-substatement and the inner
 * if statement) that stay open to the end of the chain, as in the nested reading. */
static struct node *if_statement(struct parser *p, struct tok *kw)
{
    struct node *n = new_node(p, N_IF, kw), *arm = n, *tail = NULL;
    unsigned pushed = 0;

    while (arm != NULL) {
        arm->a = paren_expr(p, "'(' after 'if'");
        if (arm->a == NULL)
            break;
        arm->b = substatement(p);
        if (arm->b == NULL) {
            arm = NULL;
            break;
        }
        if (!accept_keyword(p, KW_ELSE))
            break;
        if (is_keyword(p, KW_IF)) {
            struct tok *at = peek(p, 0);

            if (push_scope(p, SK_STATEMENT, at) == NULL ||
                push_scope(p, SK_STATEMENT, at) == NULL) {
                arm = NULL;
                break;
            }
            pushed += 2;
            (void)next(p);
            arm = new_node(p, N_IF, at);
            (void)node_list_append(&n->d, &tail, arm);
            continue;
        }
        n->c = substatement(p);
        if (n->c == NULL)
            arm = NULL;
        break;
    }
    while (pushed-- > 0)
        pop_scope(p);
    return arm != NULL && !p->pp->fatal ? n : NULL;
}

static struct node *for_statement(struct parser *p, struct tok *kw)
{
    struct node *n = new_node(p, N_FOR, kw);

    if (n == NULL || expect(p, P_LPAREN, "'(' after 'for'") < 0)
        return NULL;
    n->scope = p->scope; /* its own (keyword_statement): what its declaration declares */
    if (starts_declaration(p)) {
        /* a declaration with its ';', or a static assertion (an N_STATIC_ASSERT: it
         * is a declaration, 6.7, and itself declares no identifier, so 6.8.5p3 allows
         * it; a tag or enumeration constant inside its expression, as inside any
         * expression of the declaration, is in for_decl and refused by 14c) */
        n->a = parse_declaration(p, 0, NULL);
        if (n->a == NULL)
            return NULL;
        n->scope->for_decl = p->scope->bindings;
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

/* if, switch, while, do and for after the keyword, inside the statement's scope. */
static struct node *scoped_statement(struct parser *p, struct tok *t, int kw)
{
    struct node *n;

    switch (kw) {
    case KW_IF:
        return if_statement(p, t);
    case KW_FOR:
        return for_statement(p, t);
    case KW_DO:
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
    default:
        n = new_node(p, kw == KW_SWITCH ? N_SWITCH : N_WHILE, t);
        if (n == NULL)
            return NULL;
        n->a = paren_expr(p, kw == KW_SWITCH ? "'(' after 'switch'" : "'(' after 'while'");
        if (n->a == NULL)
            return NULL;
        n->b = substatement(p);
        return n->b != NULL ? n : NULL;
    }
}

static int starts_label(struct parser *p)
{
    struct tok *t = peek(p, 0);
    int kw = tok_keyword(t);

    if (kw == KW_CASE || kw == KW_DEFAULT)
        return 1;
    return t->kind == TK_IDENT && kw == KW_NONE && is_punct_tok(peek(p, 1), P_COLON);
}

/* A run of labels and the statement they label (C17 6.8.1), read in a loop. */
static struct node *labeled_statement(struct parser *p)
{
    struct node *first = NULL, *tail = NULL;

    while (starts_label(p)) {
        struct tok *t = next(p);
        int kw = tok_keyword(t);
        struct node *l = new_node(p, kw == KW_CASE ? N_CASE : kw == KW_DEFAULT ? N_DEFAULT
                                                                             : N_LABEL, t);

        if (l == NULL)
            return NULL;
        if (kw == KW_CASE) {
            l->a = parse_const_expr(p);
            if (l->a == NULL || expect(p, P_COLON, "':' after 'case'") < 0)
                return NULL;
        } else if (kw == KW_DEFAULT) {
            if (expect(p, P_COLON, "':' after 'default'") < 0)
                return NULL;
        } else {
            l->name = t->id;
            (void)next(p); /* the ':' */
        }
        if (first == NULL)
            first = l;
        else if (tail == NULL)
            first->d = tail = l;
        else
            tail = tail->d = l;
    }
    if (first == NULL)
        return NULL;
    first->b = parse_statement(p);
    return first->b != NULL ? first : NULL;
}

static struct node *keyword_statement(struct parser *p, struct tok *t, int kw)
{
    struct node *n;

    switch (kw) {
    case KW_IF: case KW_SWITCH: case KW_WHILE: case KW_DO: case KW_FOR:
        /* each is a block (C17 6.8.4p3, 6.8.5p5) */
        (void)next(p);
        if (push_scope(p, SK_STATEMENT, t) == NULL)
            return NULL;
        n = scoped_statement(p, t, kw);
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
    if (starts_label(p)) {
        n = labeled_statement(p);
    } else if (is_punct_tok(t, P_LBRACE)) {
        if (push_scope(p, SK_BLOCK, t) == NULL)
            n = NULL;
        else {
            n = parse_compound(p, NULL);
            pop_scope(p);
        }
    } else if (is_punct_tok(t, P_SEMI)) {
        (void)next(p);
        n = new_node(p, N_NULL, t);
    } else if (kw == KW_ATTRIBUTE) {
        struct attr *attrs = NULL, **tail = &attrs;

        n = parse_attributes(p, &tail) == 0 ? new_node(p, N_NULL, t) : NULL;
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

/* C17 6.4.2.2: `static const char __func__[] = "name";` at the opening brace of a
 * function body, complete: the size and the initializer are the function's name. */
static int declare_func_name(struct parser *p, struct node *block, struct decl *func,
                             struct tok *at)
{
    struct decl *d = cc_alloc(p, sizeof *d);
    struct node *size = new_node(p, N_INT, at), *init = new_node(p, N_STRING, at);
    struct strlit *str = cc_alloc(p, sizeof *str);
    size_t len = func->name->len, i;
    struct type *c, *arr;

    if (d == NULL || size == NULL || init == NULL || str == NULL)
        return -1;
    d->name = pp_intern(p->pp, "__func__", 8);
    c = qualify(p, new_type(p, TY_CHAR, at), Q_CONST);
    arr = derive(p, TY_ARRAY, c, at);
    str->units = cc_alloc(p, (len + 1) * sizeof *str->units);
    if (d->name == NULL || arr == NULL || str->units == NULL)
        return -1;
    for (i = 0; i < len; i++)
        str->units[i] = (unsigned char)func->name->name[i];
    str->count = len;
    init->str = str;
    size->ival = len + 1;
    size->type = new_type(p, TY_INT, at);
    arr->size = size;
    arr->depth = 2;
    d->kind = D_VAR;
    d->storage = SC_STATIC;
    d->implicit = 1;
    d->type = arr;
    d->init = init;
    d->file = at->file;
    d->line = at->line;
    bind_ordinary(p, d);
    block->decl = d;
    return 0;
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
    block->scope = p->scope;
    if (func != NULL && declare_func_name(p, block, func, lb) < 0)
        return NULL;
    p->items = &block->a;
    while (!is_punct(p, P_RBRACE)) {
        struct tok *t = peek(p, 0);
        struct node *item;

        if (t->kind == TK_EOF) {
            syntax(p, t, "expected '}' at end of input");
            break;
        }
        if (tok_keyword(t) == KW_ATTRIBUTE) {
            struct attr *attrs = NULL, **tail = &attrs;

            if (parse_attributes(p, &tail) < 0)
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
