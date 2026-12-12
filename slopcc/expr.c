/*
 * Expressions (C17 6.5): precedence climbing for the binary operators, recursive
 * descent for the rest.
 *
 * Grammar points that depend on typedef names: `( type-name )` starts a cast or a
 * compound literal; `sizeof ( type-name )` is the size of a type unless a `{` follows
 * (then it is the size of a compound literal); an identifier that names a typedef is
 * not an expression. The left operand of an assignment must be a unary expression
 * (6.5.16): `a + b = c` and `c ? a : b = d` are syntax errors, `(a + b) = c` is left
 * to 14c (not an lvalue).
 *
 * Every node records the depth of the tree below it; CC_MAX_TREE_DEPTH bounds it, so
 * no later recursive walk over an expression can exhaust the stack.
 */

#include <string.h>

#include "cc.h"

static struct node *parse_cast(struct parser *p);
static struct node *parse_unary(struct parser *p);
static struct node *postfix_tail(struct parser *p, struct node *e);

static int set_depth(struct parser *p, struct node *n, unsigned below, const struct tok *at)
{
    if (below + 1u > n->depth)
        n->depth = below + 1u;
    if (n->depth > CC_MAX_TREE_DEPTH) {
        syntax(p, at, "expression too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
        return -1;
    }
    return 0;
}

/* A node over operands a and b, with its depth. */
struct node *new_expr(struct parser *p, int kind, const struct tok *at, struct node *a,
                      struct node *b)
{
    struct node *n = new_node(p, kind, at);
    unsigned d = 0;

    if (n == NULL)
        return NULL;
    n->a = a;
    n->b = b;
    if (a != NULL)
        d = a->depth;
    if (b != NULL && b->depth > d)
        d = b->depth;
    if (set_depth(p, n, d, at) < 0)
        return NULL;
    return n;
}

static int type_depth(struct parser *p, struct node *n, const struct type *t,
                      const struct tok *at)
{
    return t == NULL ? 0 : set_depth(p, n, t->depth, at);
}

static struct node *expected_expression(struct parser *p, struct tok *t)
{
    char buf[48];

    if (t->kind == TK_EOF)
        syntax(p, t, "expected an expression at end of input");
    else if (typedef_name(p, t) != NULL)
        syntax(p, t, "unexpected type name %s: expected an expression",
               tok_spell(t, buf, sizeof buf));
    else
        syntax(p, t, "expected an expression before %s", tok_spell(t, buf, sizeof buf));
    return NULL;
}

/* _Generic ( assignment-expression , generic-assoc-list ); at the keyword. */
static struct node *generic_selection(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_GENERIC, kw), *tail = NULL;
    unsigned d;

    if (n == NULL || expect(p, P_LPAREN, "'(' after '_Generic'") < 0)
        return NULL;
    n->a = parse_assign(p);
    if (n->a == NULL)
        return NULL;
    d = n->a->depth;
    do {
        struct tok *at;
        struct node *assoc;

        if (expect(p, P_COMMA, "',' in _Generic") < 0)
            return NULL;
        at = peek(p, 0);
        assoc = new_node(p, N_ASSOC, at);
        if (assoc == NULL)
            return NULL;
        if (!accept_keyword(p, KW_DEFAULT)) {
            assoc->type = parse_type_name(p, NULL);
            if (assoc->type == NULL)
                return NULL;
        }
        if (expect(p, P_COLON, "':' in a _Generic association") < 0)
            return NULL;
        assoc->a = parse_assign(p);
        if (assoc->a == NULL || set_depth(p, assoc, assoc->a->depth, at) < 0 ||
            type_depth(p, assoc, assoc->type, at) < 0)
            return NULL;
        if (assoc->depth > d)
            d = assoc->depth;
        (void)node_list_append(&n->b, &tail, assoc);
    } while (is_punct(p, P_COMMA));
    /* 1 + the deeper of the controlling expression and the associations */
    if (expect(p, P_RPAREN, "')'") < 0 || set_depth(p, n, d, kw) < 0)
        return NULL;
    return n;
}

/* ( type-name ) { initializer-list } with the type already read; at '{'. */
static struct node *compound_literal(struct parser *p, struct tok *lp, struct type *type)
{
    struct node *n = new_node(p, N_COMPOUND, lp);

    if (n == NULL)
        return NULL;
    n->type = type;
    n->b = parse_initializer(p);
    if (n->b == NULL || set_depth(p, n, n->b->depth, lp) < 0 || type_depth(p, n, type, lp) < 0)
        return NULL;
    return n;
}

static struct node *parse_primary(struct parser *p)
{
    struct tok *t = peek(p, 0);
    struct node *n;

    switch (t->kind) {
    case TK_IDENT:
        if (t->id->keyword == KW_BUILTIN)
            return parse_builtin(p);
        if (t->id->keyword == KW_GENERIC)
            return generic_selection(p);
        if (t->id->keyword != KW_NONE || typedef_name(p, t) != NULL)
            return expected_expression(p, t);
        (void)next(p);
        n = new_node(p, N_IDENT, t);
        if (n == NULL)
            return NULL;
        n->name = t->id;
        n->decl = lookup_ordinary(p, t->id);
        if (n->decl == NULL)
            error_at(p, t, "'%s' undeclared", t->id->name);
        return n;
    case TK_NUMBER:
        (void)next(p);
        return parse_number(p, t);
    case TK_CHAR:
        (void)next(p);
        return parse_char_const(p, t);
    case TK_STRING:
        return parse_strings(p);
    case TK_PUNCT:
        if (t->punct == P_LPAREN) {
            (void)next(p);
            if (starts_type_name(p, 0)) {
                struct type *type = parse_type_name(p, NULL);

                if (type == NULL || expect(p, P_RPAREN, "')'") < 0)
                    return NULL;
                if (!is_punct(p, P_LBRACE)) {
                    syntax(p, peek(p, 0), "a cast is not allowed here (only a unary "
                           "expression)");
                    return NULL;
                }
                return compound_literal(p, t, type);
            }
            n = parse_expr(p);
            if (n == NULL || expect(p, P_RPAREN, "')'") < 0)
                return NULL;
            n->paren = 1;
            return n;
        }
        return expected_expression(p, t);
    default:
        return expected_expression(p, t);
    }
}

static struct node *member_name(struct parser *p, struct node *e, struct tok *op)
{
    struct tok *name = peek(p, 0);
    struct node *n;
    char buf[48];

    if (name->kind != TK_IDENT || name->id->keyword != KW_NONE) {
        syntax(p, name, "expected a member name after %s before %s",
               op->punct == P_DOT ? "'.'" : "'->'", tok_spell(name, buf, sizeof buf));
        return NULL;
    }
    (void)next(p);
    n = new_expr(p, N_MEMBER, op, e, NULL);
    if (n == NULL)
        return NULL;
    n->op = op->punct;
    n->name = name->id;
    return n;
}

static struct node *call(struct parser *p, struct node *fn, struct tok *lp)
{
    struct node *n = new_expr(p, N_CALL, lp, fn, NULL), *tail = NULL;
    unsigned count = 0;

    if (n == NULL)
        return NULL;
    if (!is_punct(p, P_RPAREN)) {
        do {
            struct node *arg = parse_assign(p);

            if (arg == NULL)
                return NULL;
            if (++count > CC_MAX_ARGS) {
                syntax(p, lp, "more than %u arguments in a call", CC_MAX_ARGS);
                return NULL;
            }
            if (set_depth(p, n, arg->depth, lp) < 0)
                return NULL;
            (void)node_list_append(&n->b, &tail, arg);
        } while (accept(p, P_COMMA));
    }
    if (expect(p, P_RPAREN, "')' after the arguments") < 0)
        return NULL;
    return n;
}

static struct node *postfix_tail(struct parser *p, struct node *e)
{
    while (e != NULL) {
        struct tok *t = peek(p, 0);

        if (t->kind != TK_PUNCT)
            return e;
        switch (t->punct) {
        case P_LBRACKET:
            (void)next(p);
            {
                struct node *index = parse_expr(p);

                if (index == NULL || expect(p, P_RBRACKET, "']'") < 0)
                    return NULL;
                e = new_expr(p, N_INDEX, t, e, index);
            }
            break;
        case P_LPAREN:
            (void)next(p);
            e = call(p, e, t);
            break;
        case P_DOT: case P_ARROW:
            (void)next(p);
            e = member_name(p, e, t);
            break;
        case P_INC: case P_DEC:
            (void)next(p);
            e = new_expr(p, t->punct == P_INC ? N_POSTINC : N_POSTDEC, t, e, NULL);
            break;
        default:
            return e;
        }
    }
    return NULL;
}

static struct node *sizeof_expr(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n;

    if (is_punct(p, P_LPAREN) && starts_type_name(p, 1)) {
        struct tok *lp = next(p);
        struct type *type = parse_type_name(p, NULL);

        if (type == NULL || expect(p, P_RPAREN, "')'") < 0)
            return NULL;
        if (is_punct(p, P_LBRACE)) {
            struct node *lit = postfix_tail(p, compound_literal(p, lp, type));

            return lit == NULL ? NULL : new_expr(p, N_SIZEOF_EXPR, kw, lit, NULL);
        }
        n = new_node(p, N_SIZEOF_TYPE, kw);
        if (n == NULL || type_depth(p, n, type, kw) < 0)
            return NULL;
        n->type = type;
        return n;
    }
    n = parse_unary(p);
    return n == NULL ? NULL : new_expr(p, N_SIZEOF_EXPR, kw, n, NULL);
}

static struct node *alignof_expr(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_ALIGNOF, kw);

    if (n == NULL || expect(p, P_LPAREN, "'(' and a type name after '_Alignof'") < 0)
        return NULL;
    n->type = parse_type_name(p, NULL);
    if (n->type == NULL || expect(p, P_RPAREN, "')'") < 0 ||
        type_depth(p, n, n->type, kw) < 0)
        return NULL;
    return n;
}

/* unary-expression (C17 6.5.3), without its nesting level (parse_unary). */
static struct node *unary_body(struct parser *p)
{
    struct tok *t = peek(p, 0);
    struct node *n, *operand;

    if (t->kind == TK_IDENT) {
        if (t->id->keyword == KW_SIZEOF)
            return sizeof_expr(p);
        if (t->id->keyword == KW_ALIGNOF)
            return alignof_expr(p);
    }
    if (t->kind == TK_PUNCT) {
        switch (t->punct) {
        case P_INC: case P_DEC:
            (void)next(p);
            operand = parse_unary(p);
            break;
        case P_AMP: case P_STAR: case P_PLUS: case P_MINUS: case P_TILDE: case P_NOT:
            (void)next(p);
            operand = parse_cast(p);
            break;
        default:
            return postfix_tail(p, parse_primary(p));
        }
        if (operand == NULL)
            return NULL;
        n = new_expr(p, N_UNARY, t, operand, NULL);
        if (n != NULL)
            n->op = t->punct;
        return n;
    }
    return postfix_tail(p, parse_primary(p));
}

/* unary-expression: one level of nesting (sizeof, ++ and -- recurse here). */
static struct node *parse_unary(struct parser *p)
{
    struct node *n;

    if (enter(p, peek(p, 0), "expression") < 0)
        return NULL;
    n = unary_body(p);
    leave(p);
    return n;
}

/* cast-expression (C17 6.5.4) */
static struct node *parse_cast(struct parser *p)
{
    struct tok *t = peek(p, 0);
    struct node *n = NULL;

    if (enter(p, t, "expression") < 0)
        return NULL;
    if (is_punct_tok(t, P_LPAREN) && starts_type_name(p, 1)) {
        struct type *type;

        (void)next(p);
        type = parse_type_name(p, NULL);
        if (type != NULL && expect(p, P_RPAREN, "')'") == 0) {
            if (is_punct(p, P_LBRACE)) {
                n = postfix_tail(p, compound_literal(p, t, type));
            } else {
                struct node *operand = parse_cast(p);

                if (operand != NULL) {
                    n = new_expr(p, N_CAST, t, operand, NULL);
                    if (n != NULL) {
                        n->type = type;
                        if (type_depth(p, n, type, t) < 0)
                            n = NULL;
                    }
                }
            }
        }
    } else {
        n = parse_unary(p);
    }
    leave(p);
    return n;
}

static int binary_precedence(const struct tok *t)
{
    if (t->kind != TK_PUNCT)
        return 0;
    switch (t->punct) {
    case P_STAR: case P_SLASH: case P_PERCENT: return 10;
    case P_PLUS: case P_MINUS: return 9;
    case P_SHL: case P_SHR: return 8;
    case P_LT: case P_GT: case P_LE: case P_GE: return 7;
    case P_EQ: case P_NE: return 6;
    case P_AMP: return 5;
    case P_CARET: return 4;
    case P_PIPE: return 3;
    case P_ANDAND: return 2;
    case P_OROR: return 1;
    default: return 0;
    }
}

/* Binary operators of precedence >= min, all left-associative (C17 6.5.5-6.5.14). */
static struct node *parse_binary(struct parser *p, int min)
{
    struct node *left = parse_cast(p);

    while (left != NULL) {
        struct tok *op = peek(p, 0);
        int prec = binary_precedence(op);
        struct node *right;

        if (prec == 0 || prec < min)
            return left;
        (void)next(p);
        right = parse_binary(p, prec + 1);
        if (right == NULL)
            return NULL;
        left = new_expr(p, N_BINARY, op, left, right);
        if (left != NULL)
            left->op = op->punct;
    }
    return NULL;
}

/* conditional-expression (C17 6.5.15) */
static struct node *parse_cond(struct parser *p)
{
    struct node *c = parse_binary(p, 1), *n;
    struct tok *q = peek(p, 0);

    if (c == NULL || !is_punct_tok(q, P_QUESTION))
        return c;
    (void)next(p);
    n = new_expr(p, N_COND, q, c, parse_expr(p));
    if (n == NULL || n->b == NULL || expect(p, P_COLON, "':' in a conditional expression") < 0)
        return NULL;
    if (enter(p, q, "expression") < 0)
        return NULL;
    n->c = parse_cond(p);
    leave(p);
    if (n->c == NULL || set_depth(p, n, n->c->depth, q) < 0)
        return NULL;
    return n;
}

static int is_assign_op(const struct tok *t)
{
    if (t->kind != TK_PUNCT)
        return 0;
    switch (t->punct) {
    case P_ASSIGN: case P_MUL_ASSIGN: case P_DIV_ASSIGN: case P_MOD_ASSIGN:
    case P_ADD_ASSIGN: case P_SUB_ASSIGN: case P_SHL_ASSIGN: case P_SHR_ASSIGN:
    case P_AND_ASSIGN: case P_XOR_ASSIGN: case P_OR_ASSIGN:
        return 1;
    default:
        return 0;
    }
}

/* Whether e is a unary-expression of the grammar (C17 6.5.3) or parenthesized. */
static int is_unary_expression(const struct node *e)
{
    if (e->paren)
        return 1;
    switch (e->kind) {
    case N_CAST: case N_BINARY: case N_COND: case N_ASSIGN: case N_COMMA:
        return 0;
    default:
        return 1;
    }
}

/* assignment-expression (C17 6.5.16) */
struct node *parse_assign(struct parser *p)
{
    struct tok *at = peek(p, 0), *op;
    struct node *left, *right, *n;

    if (enter(p, at, "expression") < 0)
        return NULL;
    left = parse_cond(p);
    op = peek(p, 0);
    if (left == NULL || !is_assign_op(op)) {
        leave(p);
        return left;
    }
    if (!is_unary_expression(left)) {
        char buf[48];

        syntax(p, op, "the left operand of %s is not a unary expression",
               tok_spell(op, buf, sizeof buf));
        return NULL;
    }
    (void)next(p);
    right = parse_assign(p);
    leave(p);
    if (right == NULL)
        return NULL;
    n = new_expr(p, N_ASSIGN, op, left, right);
    if (n != NULL)
        n->op = op->punct;
    return n;
}

/* expression (C17 6.5.17) */
struct node *parse_expr(struct parser *p)
{
    struct node *e = parse_assign(p);

    while (e != NULL && is_punct(p, P_COMMA)) {
        struct tok *op = next(p);
        struct node *right = parse_assign(p);

        if (right == NULL)
            return NULL;
        e = new_expr(p, N_COMMA, op, e, right);
    }
    return e;
}

/* constant-expression (C17 6.6): a conditional expression; evaluated in 14c. */
struct node *parse_const_expr(struct parser *p)
{
    struct tok *at = peek(p, 0);
    struct node *e;

    if (enter(p, at, "expression") < 0)
        return NULL;
    e = parse_cond(p);
    leave(p);
    return e;
}
