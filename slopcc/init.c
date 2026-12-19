/*
 * Initializers with designators (C17 6.7.9), _Static_assert (6.7.10) and _Alignas
 * (6.7.5).
 */

#include "cc.h"

/* _Alignas ( type-name ) or _Alignas ( constant-expression ); at the keyword. One
 * level of nesting: a type name can contain _Alignas again. */
struct node *parse_alignas(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_ALIGNAS, kw);
    unsigned depth;

    if (n == NULL || enter(p, kw, "_Alignas") < 0)
        return NULL;
    if (expect(p, P_LPAREN, "'(' after '_Alignas'") < 0)
        return NULL;
    if (starts_type_name(p, 0)) {
        n->type = parse_type_name(p, NULL);
        if (n->type == NULL)
            return NULL;
        depth = n->type->depth;
    } else {
        n->a = parse_const_expr(p);
        if (n->a == NULL)
            return NULL;
        depth = n->a->depth;
    }
    leave(p);
    if (expect(p, P_RPAREN, "')'") < 0)
        return NULL;
    if (depth + 1u > CC_MAX_TREE_DEPTH) {
        syntax(p, kw, "_Alignas too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
        return NULL;
    }
    n->depth = depth + 1u;
    return n;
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
                des->depth = des->a->depth + 1u;
                if (des->depth > item->depth)
                    item->depth = des->depth;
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
        /* item: 1 + its deepest designator or value; list: 1 + its deepest item */
        if (item->b->depth > item->depth)
            item->depth = item->b->depth;
        item->depth++;
        if (item->depth + 1u > depth)
            depth = item->depth + 1u;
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

