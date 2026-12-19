/*
 * Constant expressions (C17 6.6).
 *
 * Every analysed expression has a constant class (node->cst): CK_INT for an integer
 * constant expression (6.6p6: integer, enumeration and character constants, sizeof
 * and _Alignof, floating constants only as the immediate operand of a cast to an
 * integer type, no other casts from non-integer types), CK_ARITH for an arithmetic
 * constant expression that is not one (6.6p8: floating constants and casts between
 * arithmetic types), CK_NONE otherwise. Assignment, increment, decrement, calls and
 * the comma operator make an expression non-constant. The class is decided by the
 * form of the expression; the value of an integer constant expression is computed in
 * 128-bit arithmetic of its type (cint.c) and kept in ival/ihi. An evaluation that
 * C17 leaves undefined (signed overflow, division by zero, shifts out of range, a
 * floating constant out of range of the integer type) or a comma operator sets
 * node->cerr instead. Every conversion and operator passes on the cerr of an evaluated
 * operand, whatever the constant class of its result (`1.0 + 1 / 0` is an arithmetic
 * constant expression with CE_DIVZERO); operands that are not evaluated (the other
 * operand of && and || and the unselected operand of ?: when the condition decides)
 * do not. When that condition is floating, its value is not known in 14c: an error
 * in an operand it may skip is CE_UNDECIDED. The cerr is diagnosed only where a
 * constant expression is required (const_int(), initializers of objects with static
 * or thread storage duration: static_init_ok()), because elsewhere the expression is
 * evaluated at run time.
 *
 * Address constants (6.6p9) are recognised by their form when an initializer of an
 * object with static storage duration needs one (is_addr_const()). Floating values
 * are not computed in 14c: an arithmetic constant expression of floating type is
 * classified, and its value is computed by the code generator (14e).
 */

#include "sema.h"

struct cint node_value(const struct node *n)
{
    struct cint v;

    v.lo = n->ival;
    v.hi = n->ihi;
    return v;
}

void set_value(struct node *n, struct cint v)
{
    n->ival = v.lo;
    n->ihi = v.hi;
}

const char *cerr_text(int cerr)
{
    switch (cerr) {
    case CE_OVERFLOW: return "integer overflow in a constant expression";
    case CE_DIVZERO: return "division by zero in a constant expression";
    case CE_SHIFT: return "shift count negative or not less than the width of the type "
                          "in a constant expression";
    case CE_NEGSHIFT: return "left shift of a negative value in a constant expression";
    case CE_COMMA: return "comma operator in a constant expression (C17 6.6p3)";
    case CE_UNDECIDED: return "a constant expression whose invalid operand is evaluated "
                              "or not depending on a floating value";
    case CE_FLOAT_RANGE: return "floating constant out of the range of the integer type "
                                "in a constant expression";
    default: return "invalid constant expression";
    }
}

/* Diagnoses the cerr of e, a constant expression where one is required. */
static void cerr_report(struct sema *s, const struct node *e)
{
    if (e->cerr == CE_UNDECIDED)
        sunsupported(s, e->file, e->line, cerr_text(e->cerr));
    else
        serr(s, e, "%s", cerr_text(e->cerr));
}

/*
 * The value of an integer constant expression that is required (`what` names the
 * context for the diagnostic). 0, or -1 after a diagnostic.
 */
int const_int(struct sema *s, struct node *e, const char *what, struct cint *v)
{
    if (is_error(e->ety))
        return -1;
    if (!is_integer(e->ety) || e->cst != CK_INT) {
        serr(s, e, "%s is not an integer constant expression", what);
        return -1;
    }
    if (e->cerr != CE_NONE) {
        cerr_report(s, e);
        return -1;
    }
    *v = node_value(e);
    return 0;
}

static int value_signed(const struct node *n)
{
    return is_signed_kind(int_kind(n->ety));
}

/*
 * A null pointer constant (6.3.2.3p3): an integer constant expression with the value
 * 0, or such an expression cast to void *. One cast only: `(void *)(void *)0` and
 * `(void *)(char *)0` are null pointers but no null pointer constants, nor is a cast
 * to a pointer to qualified void. A cast's type is unqualified (6.5.4p5), so
 * `(void *const)0` is one.
 */
int is_npc(const struct node *e)
{
    if (e->kind == N_CAST && is_pointer(e->ety) && is_void(e->ety->base) &&
        e->ety->base->quals == 0)
        e = e->a;
    return is_integer(e->ety) && e->cst == CK_INT && e->cerr == CE_NONE &&
           ci_zero_p(node_value(e));
}

/*
 * 6.3.1.4p1 for a conversion of e to an integer type of `width` bits, signed or not (an
 * integer type other than _Bool, or a bit-field: 6.7.2.1p10), where e is a floating
 * constant under unary + and - operators: CE_FLOAT_RANGE if the integral part of its
 * value is out of the range, else CE_NONE. Any other floating expression needs floating
 * evaluation (14e): CE_NONE, not decided.
 */
int float_range(struct sema *s, const struct node *e, unsigned width, int is_signed)
{
    struct cint m;
    int neg = 0;

    while (e->kind == N_UNARY && (e->op == P_PLUS || e->op == P_MINUS)) {
        neg ^= e->op == P_MINUS;
        e = e->a;
    }
    if (e->kind != N_FLOAT)
        return CE_NONE;
    /* m, the integral part's magnitude: out of range at 2^128 or more */
    if (float_const_to_int(s, e->text, e->len, e->ety->kind, TY_UINT128, &m) != 0)
        return CE_FLOAT_RANGE;
    if (!neg || ci_zero_p(m))
        return ci_fits_value(m, 0, width, is_signed) ? CE_NONE : CE_FLOAT_RANGE;
    /* -m fits if the type is signed and m - 1 fits its positive range */
    if (!is_signed)
        return CE_FLOAT_RANGE;
    (void)ci_binary(P_MINUS, m, ci_u64(1), 128, 0, &m);
    return ci_fits_value(m, 0, width, 1) ? CE_NONE : CE_FLOAT_RANGE;
}

/*
 * The constant class and value of n, an implicit conversion or a cast of `from` to
 * n->ety (6.3.1). A cast of a floating constant to an integer type is an integer
 * constant expression whose value is computed exactly (sfloat.c). Other conversions of
 * a floating constant (under unary + and -) to an integer type other than _Bool are
 * arithmetic constants checked against the type's range (float_range).
 */
void fold_conv(struct sema *s, struct node *n, struct node *from)
{
    struct type *to = n->ety;

    n->cst = CK_NONE;
    n->cerr = CE_NONE;
    if (is_error(to) || is_error(from->ety))
        return;
    if (is_integer(to)) {
        int k = int_kind(to);

        if (from->cst == CK_INT && is_integer(from->ety)) {
            struct cint v = node_value(from);

            n->cst = CK_INT;
            n->cerr = from->cerr;
            if (k == TY_BOOL)
                v = ci_u64(ci_zero_p(v) ? 0 : 1);
            else
                v = ci_wrap(v, kind_width(k), is_signed_kind(k));
            set_value(n, v);
            return;
        }
        if (from->kind == N_FLOAT && n->kind == N_CAST) {
            struct cint v;
            int rc = float_const_to_int(s, from->text, from->len, from->ety->kind, k, &v);

            n->cst = CK_INT;
            if (rc < 0) {
                sunsupported(s, from->file, from->line, "a floating constant this small "
                             "converted to _Bool in a constant expression");
                n->cerr = CE_FLOAT_RANGE;
            } else if (rc != 0) {
                n->cerr = CE_FLOAT_RANGE;
            } else {
                set_value(n, v);
            }
            return;
        }
        if (from->cst != CK_NONE && is_arith(from->ety)) {
            n->cst = CK_ARITH;
            n->cerr = from->cerr;
            if (n->cerr == CE_NONE && k != TY_BOOL && is_floating(from->ety))
                n->cerr = (unsigned char)float_range(s, from, kind_width(k),
                                                     is_signed_kind(k));
        }
        return;
    }
    if (is_floating(to) && from->cst != CK_NONE && is_arith(from->ety)) {
        n->cst = CK_ARITH;
        n->cerr = from->cerr;
    }
}

/* ------------------------------------------------------------ operators */

/* Constant class of a unary + - ~ ! node n over its converted operand. */
void fold_unary(struct sema *s, struct node *n)
{
    struct node *a = n->a;

    (void)s;
    n->cst = CK_NONE;
    n->cerr = CE_NONE;
    if (a->cst == CK_NONE || is_error(n->ety))
        return;
    n->cerr = a->cerr;
    if (a->cst == CK_ARITH || !is_integer(a->ety)) {
        n->cst = CK_ARITH;
        return;
    }
    n->cst = CK_INT;
    {
        struct cint v = node_value(a), r = v;
        int k = int_kind(n->ety);
        unsigned w = kind_width(k);
        int sg = is_signed_kind(k);

        switch (n->op) {
        case P_MINUS: {
            int rc = ci_binary(P_MINUS, ci_u64(0), v, w, sg, &r);

            if (rc != CE_NONE && n->cerr == CE_NONE)
                n->cerr = (unsigned char)rc;
            break;
        }
        case P_TILDE:
            r.lo = ~v.lo;
            r.hi = ~v.hi;
            r = ci_wrap(r, w, sg);
            break;
        case P_NOT:
            r = ci_u64(ci_zero_p(v) ? 1 : 0);
            break;
        default:
            break;
        }
        set_value(n, r);
    }
}

/* Whether c, a constant condition without cerr, has a value known here: an integer
 * constant expression (a floating one is computed by 14e). */
static int known_condition(const struct node *c)
{
    return c->cst == CK_INT && is_integer(c->ety);
}

/* The cerr of an operator whose operand `may` is evaluated or not depending on a
 * floating condition without cerr: CE_UNDECIDED if `may` has one. */
static unsigned char undecided(const struct node *may)
{
    return may->cerr != CE_NONE ? CE_UNDECIDED : CE_NONE;
}

/*
 * Constant class of a binary node n over its converted operands a and b (n->op:
 * arithmetic, shift, comparison, bitwise or logical operator).
 */
void fold_binary(struct sema *s, struct node *n)
{
    struct node *a = n->a, *b = n->b;
    int op = n->op;

    (void)s;
    n->cst = CK_NONE;
    n->cerr = CE_NONE;
    if (is_error(n->ety) || a->cst == CK_NONE || b->cst == CK_NONE)
        return;
    if (!is_arith(a->ety) || !is_arith(b->ety))
        return; /* pointer arithmetic and comparisons: address constants at most */
    if (op == P_ANDAND || op == P_OROR) {
        /* a is evaluated; b only if a does not decide (6.5.13p4, 6.5.14p4) */
        int known = known_condition(a), left = known && !ci_zero_p(node_value(a));
        int skip = known && (op == P_ANDAND ? !left : left);

        n->cst = known && b->cst == CK_INT && is_integer(b->ety) ? CK_INT : CK_ARITH;
        n->cerr = a->cerr != CE_NONE ? a->cerr : skip ? CE_NONE : known ? b->cerr
                  : undecided(b);
        if (n->cst == CK_INT && n->cerr == CE_NONE)
            set_value(n, ci_u64(skip ? left : !ci_zero_p(node_value(b))));
        return;
    }
    n->cerr = a->cerr != CE_NONE ? a->cerr : b->cerr;
    if (a->cst == CK_ARITH || b->cst == CK_ARITH || !is_integer(n->ety) ||
        !is_integer(a->ety) || !is_integer(b->ety)) {
        n->cst = CK_ARITH;
        return;
    }
    n->cst = CK_INT;
    {
        struct cint va = node_value(a), vb = node_value(b), r = ci_u64(0);
        int k = int_kind(a->ety), sg = is_signed_kind(k), rc = CE_NONE;
        unsigned w = kind_width(k);

        switch (op) {
        case P_SHL: case P_SHR:
            rc = ci_shift(op, va, vb, value_signed(b), w, sg, &r);
            break;
        case P_LT: case P_GT: case P_LE: case P_GE: case P_EQ: case P_NE: {
            int c = ci_cmp(va, vb, sg), t;

            t = op == P_LT ? c < 0 : op == P_GT ? c > 0 : op == P_LE ? c <= 0 :
                op == P_GE ? c >= 0 : op == P_EQ ? c == 0 : c != 0;
            r = ci_u64(t ? 1 : 0);
            break;
        }
        default:
            rc = ci_binary(op, va, vb, w, sg, &r);
            break;
        }
        if (rc != CE_NONE && n->cerr == CE_NONE)
            n->cerr = (unsigned char)rc;
        set_value(n, r);
    }
}

/* Constant class of c ? b : x (n->a, n->b, n->c already converted). */
void fold_cond(struct sema *s, struct node *n)
{
    struct node *c = n->a, *t = n->b, *f = n->c;

    (void)s;
    n->cst = CK_NONE;
    n->cerr = CE_NONE;
    if (is_error(n->ety) || c->cst == CK_NONE || t->cst == CK_NONE || f->cst == CK_NONE ||
        !is_arith(n->ety))
        return;
    n->cst = known_condition(c) && t->cst == CK_INT && f->cst == CK_INT &&
             is_integer(n->ety) ? CK_INT : CK_ARITH;
    if (c->cerr != CE_NONE) {
        n->cerr = c->cerr;
        return;
    }
    if (known_condition(c)) {
        /* only the selected operand is evaluated (6.5.15p4) */
        struct node *sel = ci_zero_p(node_value(c)) ? f : t;

        n->cerr = sel->cerr;
        if (n->cst == CK_INT)
            set_value(n, node_value(sel));
        return;
    }
    /* a floating condition: one of the two is evaluated, which one is not known yet */
    n->cerr = t->cerr != CE_NONE && f->cerr != CE_NONE ? t->cerr
              : t->cerr != CE_NONE ? undecided(t) : undecided(f);
}

/* ------------------------------------------------------ address constants */

static int addr_const(const struct node *e);

/* Whether lvalue e designates an object of static storage duration (or a function),
 * by a form allowed in an address constant (6.6p9). */
static int static_lvalue(const struct node *e)
{
    switch (e->kind) {
    case N_IDENT:
        return e->decl != NULL && (e->decl->kind == D_FUNC ||
                                   (e->decl->duration == SD_STATIC &&
                                    (e->decl->kind == D_VAR)));
    case N_STRING:
        return 1;
    case N_COMPOUND:
        return e->decl != NULL && e->decl->duration == SD_STATIC;
    case N_MEMBER:
        return e->op == P_DOT ? static_lvalue(e->a) : addr_const(e->a);
    case N_INDEX: {
        const struct node *ptr = is_pointer(e->a->ety) ? e->a : e->b;
        const struct node *idx = ptr == e->a ? e->b : e->a;

        return addr_const(ptr) && idx->cst == CK_INT && idx->cerr == CE_NONE;
    }
    case N_UNARY:
        return e->op == P_STAR && addr_const(e->a);
    case N_GENERIC:
        return e->c != NULL && static_lvalue(e->c);
    default:
        return 0;
    }
}

static int addr_const(const struct node *e)
{
    if (is_npc(e))
        return 1;
    switch (e->kind) {
    case N_CONV:
        if (e->op == CV_DECAY || e->op == CV_FUNC)
            return static_lvalue(e->a);
        if (e->op == CV_NULL)
            return 1;
        if (is_pointer(e->ety) && is_pointer(e->a->ety))
            return addr_const(e->a);
        return 0;
    case N_CAST:
        if (!is_pointer(e->ety))
            return 0;
        if (is_integer(e->a->ety))
            return e->a->cst == CK_INT && e->a->cerr == CE_NONE;
        return is_pointer(e->a->ety) && addr_const(e->a);
    case N_UNARY:
        return e->op == P_AMP && static_lvalue(e->a);
    case N_BINARY:
        if (e->op == P_PLUS || e->op == P_MINUS) {
            const struct node *ptr = is_pointer(e->a->ety) ? e->a : e->b;
            const struct node *idx = ptr == e->a ? e->b : e->a;

            if (!is_pointer(ptr->ety) || is_pointer(idx->ety) ||
                (e->op == P_MINUS && ptr != e->a))
                return 0;
            return addr_const(ptr) && idx->cst == CK_INT && idx->cerr == CE_NONE;
        }
        return 0;
    case N_GENERIC:
        return e->c != NULL && addr_const(e->c);
    default:
        return 0;
    }
}

int is_addr_const(struct sema *s, const struct node *e)
{
    (void)s;
    return is_pointer(e->ety) && addr_const(e);
}

/*
 * Whether the converted scalar initializer e of an object with static or thread
 * storage duration is a constant expression of a form 6.6p7 allows for an object of
 * type `to`; diagnoses it if not. 1 or 0.
 */
int static_init_ok(struct sema *s, struct node *e, struct type *to)
{
    if (is_error(e->ety) || is_error(to))
        return 1;
    if (is_arith(to) && e->cst != CK_NONE) {
        if (e->cerr != CE_NONE) {
            cerr_report(s, e);
            return 0;
        }
        return 1;
    }
    if (is_pointer(to) && is_addr_const(s, e))
        return 1;
    /* `_Bool b = &x;`: the initializer is an address constant, converted as if by
     * assignment (6.7.9p11); its value is 1, or 0 for a null pointer. A cast like
     * `(_Bool)&x` is not a constant expression (6.6p8) */
    if (to->kind == TY_BOOL && e->kind == N_CONV && is_addr_const(s, e->a))
        return 1;
    serr(s, e, "initializer element is not a constant expression (C17 6.7.9p4)");
    return 0;
}
