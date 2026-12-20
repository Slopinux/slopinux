/*
 * Binary, conditional and assignment operators (C17 6.5.5-6.5.16) of the expression
 * analysis (sexpr.c): the usual arithmetic conversions, pointer arithmetic and
 * comparisons, the conditional operator's type and assignment constraints.
 */

#include <string.h>

#include "sema.h"

/* ------------------------------------------------------------ binary */

static struct node *bad_operands(struct sema *s, struct node *n, const struct node *a,
                                 const struct node *b)
{
    static const char *const text[] = {
        "", "[", "]", "(", ")", "{", "}", ".", "->", "++", "--", "&", "*", "+", "-", "~",
        "!", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=", "^", "|", "&&",
        "||", "?", ":", ";", "...", "=", "*=", "/=", "%=", "+=", "-=", "<<=", ">>=",
        "&=", "^=", "|="
    };

    serr(s, n, "invalid operands to binary %s (have '%s' and '%s')",
         n->op < sizeof text / sizeof text[0] ? text[n->op] : "?", type_str(s, a->ety),
         type_str(s, b->ety));
    return efail(s, n);
}

/* Both operands converted to their common arithmetic type; returns that type. */
static struct type *arith_operands(struct sema *s, struct node *n)
{
    struct type *t = arith_result(s, ptype(s, n->a), ptype(s, n->b));

    n->a = convert(s, n->a, t, CV_ARITH);
    n->b = convert(s, n->b, t, CV_ARITH);
    return t;
}

static int object_pointer(const struct type *t)
{
    return is_pointer(t) && is_complete(t->base);
}

static int void_pointer(const struct type *t)
{
    return is_pointer(t) && is_void(t->base);
}

/* The pointer operands of == and != (6.5.9p2), converted to a common type: 1, or 0
 * if they are not allowed. */
static int equality_pointers(struct sema *s, struct node *n)
{
    struct node *a = n->a, *b = n->b;

    if (is_pointer(a->ety) && is_npc(b)) {
        n->b = new_conv(s, b, vtype(s, a), CV_NULL);
        return 1;
    }
    if (is_pointer(b->ety) && is_npc(a)) {
        n->a = new_conv(s, a, vtype(s, b), CV_NULL);
        return 1;
    }
    if (!is_pointer(a->ety) || !is_pointer(b->ety))
        return 0;
    if (compatible_unqual(a->ety->base, b->ety->base))
        return 1;
    if (void_pointer(a->ety) && b->ety->base->kind != TY_FUNC) {
        n->b = new_conv(s, b, vtype(s, a), CV_POINTER);
        return 1;
    }
    if (void_pointer(b->ety) && a->ety->base->kind != TY_FUNC) {
        n->a = new_conv(s, a, vtype(s, b), CV_POINTER);
        return 1;
    }
    return 0;
}

struct node *binary_expr(struct sema *s, struct node *n)
{
    struct node *a, *b;
    struct type *ta, *tb;
    int op = n->op;

    if (op == P_ANDAND || op == P_OROR) {
        n->a = scalar_cond(s, n->a, op == P_ANDAND ? "the operand of '&&'" : "the operand of '||'");
        n->b = scalar_cond(s, n->b, op == P_ANDAND ? "the operand of '&&'" : "the operand of '||'");
        if (is_error(n->a->ety) || is_error(n->b->ety))
            return efail(s, n);
        n->ety = basic_type(s, TY_INT);
        fold_binary(s, n);
        return n;
    }
    a = n->a = rexpr(s, n->a);
    b = n->b = rexpr(s, n->b);
    ta = a->ety;
    tb = b->ety;
    if (is_error(ta) || is_error(tb))
        return efail(s, n);
    switch (op) {
    case P_STAR: case P_SLASH:
        if (!is_arith(ta) || !is_arith(tb))
            return bad_operands(s, n, a, b);
        n->ety = arith_operands(s, n);
        break;
    case P_PERCENT: case P_AMP: case P_CARET: case P_PIPE:
        if (!is_integer(ta) || !is_integer(tb))
            return bad_operands(s, n, a, b);
        n->ety = arith_operands(s, n);
        break;
    case P_PLUS:
        if (is_arith(ta) && is_arith(tb)) {
            n->ety = arith_operands(s, n);
            break;
        }
        if (object_pointer(ta) && is_integer(tb)) {
            n->ety = vtype(s, a);
            return n;
        }
        if (is_integer(ta) && object_pointer(tb)) {
            n->ety = vtype(s, b);
            return n;
        }
        return bad_operands(s, n, a, b);
    case P_MINUS:
        if (is_arith(ta) && is_arith(tb)) {
            n->ety = arith_operands(s, n);
            break;
        }
        if (object_pointer(ta) && is_integer(tb)) {
            n->ety = vtype(s, a);
            return n;
        }
        if (object_pointer(ta) && object_pointer(tb) && compatible_unqual(ta->base, tb->base)) {
            n->ety = s->ptrdiff_type;
            return n;
        }
        return bad_operands(s, n, a, b);
    case P_SHL: case P_SHR:
        if (!is_integer(ta) || !is_integer(tb))
            return bad_operands(s, n, a, b);
        n->a = promote(s, a);
        n->b = promote(s, b);
        n->ety = vtype(s, n->a);
        break;
    case P_LT: case P_GT: case P_LE: case P_GE:
        n->ety = basic_type(s, TY_INT);
        if (is_arith(ta) && is_arith(tb)) {
            (void)arith_operands(s, n);
            break;
        }
        if (is_pointer(ta) && is_pointer(tb) && ta->base->kind != TY_FUNC &&
            tb->base->kind != TY_FUNC && compatible_unqual(ta->base, tb->base))
            return n;
        return bad_operands(s, n, a, b);
    case P_EQ: case P_NE:
        n->ety = basic_type(s, TY_INT);
        if (is_arith(ta) && is_arith(tb)) {
            (void)arith_operands(s, n);
            break;
        }
        if (equality_pointers(s, n))
            return n;
        return bad_operands(s, n, a, b);
    default:
        return bad_operands(s, n, a, b);
    }
    fold_binary(s, n);
    return n;
}

struct node *conditional_expr(struct sema *s, struct node *n)
{
    struct node *t, *f;
    struct type *tt, *tf;

    n->a = scalar_cond(s, n->a, "the condition of '?:'");
    t = n->b = rexpr(s, n->b);
    f = n->c = rexpr(s, n->c);
    tt = t->ety;
    tf = f->ety;
    if (is_error(n->a->ety) || is_error(tt) || is_error(tf))
        return efail(s, n);
    if (is_arith(tt) && is_arith(tf)) {
        struct type *r = arith_result(s, ptype(s, t), ptype(s, f));

        n->b = convert(s, t, r, CV_ARITH);
        n->c = convert(s, f, r, CV_ARITH);
        n->ety = r;
    } else if (is_struct_union(tt) && is_struct_union(tf) && compatible_unqual(tt, tf)) {
        n->ety = vtype(s, t);
    } else if (is_void(tt) && is_void(tf)) {
        n->ety = basic_type(s, TY_VOID);
    } else if (is_pointer(tt) && is_pointer(tf) && compatible_unqual(tt->base, tf->base)) {
        unsigned q = tt->base->quals | tf->base->quals;

        n->ety = pointer_to(s, with_quals(s, composite(s, unqual(s, tt->base),
                                                       unqual(s, tf->base)), q));
        n->b = convert(s, t, n->ety, CV_POINTER);
        n->c = convert(s, f, n->ety, CV_POINTER);
    } else if (is_pointer(tt) && is_npc(f)) {
        n->ety = vtype(s, t);
        n->c = new_conv(s, f, n->ety, CV_NULL);
    } else if (is_pointer(tf) && is_npc(t)) {
        n->ety = vtype(s, f);
        n->b = new_conv(s, t, n->ety, CV_NULL);
    } else if (is_pointer(tt) && is_pointer(tf) &&
               ((is_void(tt->base) && tf->base->kind != TY_FUNC) ||
                (is_void(tf->base) && tt->base->kind != TY_FUNC))) {
        unsigned q = (tt->base->quals | tf->base->quals) & ~Q_ATOMIC;

        n->ety = pointer_to(s, with_quals(s, basic_type(s, TY_VOID), q));
        n->b = convert(s, t, n->ety, CV_POINTER);
        n->c = convert(s, f, n->ety, CV_POINTER);
    } else {
        serr(s, n, "type mismatch in conditional expression ('%s' and '%s', C17 6.5.15p3)",
             type_str(s, tt), type_str(s, tf));
        return efail(s, n);
    }
    fold_cond(s, n);
    return n;
}

struct node *assignment_expr(struct sema *s, struct node *n)
{
    struct node *a = n->a = expr(s, n->a), *b;
    struct type *ta = a->ety, *tb;
    int op = n->op;

    if (is_error(ta)) {
        n->b = expr(s, n->b);
        return efail(s, n);
    }
    if (!a->lv) {
        n->b = expr(s, n->b);
        serr(s, n, "lvalue required as the left operand of assignment (C17 6.5.16p2)");
        return efail(s, n);
    }
    if (!is_modifiable(ta)) {
        n->b = expr(s, n->b);
        serr(s, n, "the left operand of assignment is not modifiable: %s (C17 6.5.16p2)",
             ta->kind == TY_ARRAY ? "it has array type" : (ta->quals & Q_CONST)
             ? "it is const-qualified" : !is_complete(ta) ? "it has incomplete type"
             : "it has a const-qualified member");
        return efail(s, n);
    }
    n->ety = vtype(s, a);
    if (op == P_ASSIGN) {
        n->b = assign_conv(s, expr(s, n->b), ta, "assigning to", n);
        if (is_error(n->b->ety))
            return efail(s, n);
        return n;
    }
    b = n->b = rexpr(s, n->b);
    tb = b->ety;
    if (is_error(tb))
        return efail(s, n);
    if (ta->quals & Q_ATOMIC) {
        /* an atomic read-modify-write (6.5.16.2p3), which no source uses (D-200) */
        sunsupported(s, n->file, n->line, "a compound assignment to an _Atomic object");
        return efail(s, n);
    }
    switch (op) {
    case P_ADD_ASSIGN: case P_SUB_ASSIGN:
        if (object_pointer(ta) && is_integer(tb)) {
            n->cty = n->ety;
            return n;
        }
        if (!is_arith(ta) || !is_arith(tb))
            break;
        n->cty = arith_result(s, ptype(s, a), ptype(s, b));
        n->b = convert(s, b, n->cty, CV_ARITH);
        return n;
    case P_MUL_ASSIGN: case P_DIV_ASSIGN:
        if (!is_arith(ta) || !is_arith(tb))
            break;
        n->cty = arith_result(s, ptype(s, a), ptype(s, b));
        n->b = convert(s, b, n->cty, CV_ARITH);
        return n;
    case P_SHL_ASSIGN: case P_SHR_ASSIGN:
        if (!is_integer(ta) || !is_integer(tb))
            break;
        n->cty = ptype(s, a);
        n->b = promote(s, b);
        return n;
    default: /* %= &= ^= |= */
        if (!is_integer(ta) || !is_integer(tb))
            break;
        n->cty = arith_result(s, ptype(s, a), ptype(s, b));
        n->b = convert(s, b, n->cty, CV_ARITH);
        return n;
    }
    return bad_operands(s, n, a, b);
}
