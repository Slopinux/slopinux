/*
 * Expressions (C17 6.3, 6.5): every expression node gets its type (node->ety, with
 * qualifiers for an lvalue), whether it is an lvalue (node->lv) and its constant class
 * (sconst.c). Implicit conversions become N_CONV nodes above the converted operand:
 * array and function decay, integer promotions, the usual arithmetic conversions,
 * conversions as if by assignment (assignment, initialization, arguments, return),
 * default argument promotions and null pointer constants converted to pointers. The
 * operand keeps its own type below the conversion. Lvalue conversion (reading the
 * value) is not a node: an lvalue used as a value is read, and its value has the
 * unqualified type.
 *
 * The constraints of 6.5 are checked here and reported with the node's location; an
 * expression with an error gets the error type, which suppresses further reports
 * about it.
 */

#include <string.h>

#include "sema.h"

/* ----------------------------------------------------------- primary */

static struct type *string_type(struct sema *s, const struct node *n)
{
    int k;
    uint64_t len = n->str->count + 1;

    switch (n->str->prefix) {
    case SP_L: k = TY_INT; break;           /* wchar_t */
    case SP_U16: k = TY_USHORT; break;      /* char16_t */
    case SP_U32: k = TY_UINT; break;        /* char32_t */
    default: k = TY_CHAR; break;            /* plain and u8 (C17 6.4.5p6) */
    }
    return array_of(s, basic_type(s, k), len);
}

static struct node *ident(struct sema *s, struct node *n)
{
    struct decl *d = n->decl;

    if (d == NULL)
        return efail(s, n);
    switch (d->kind) {
    case D_ENUMCONST: {
        int64_t v;

        if (enum_value(s, d, &v) < 0)
            return efail(s, n);
        n->ety = basic_type(s, TY_INT);
        n->cst = CK_INT;
        set_value(n, ci_i64(v));
        return n;
    }
    case D_FUNC:
        n->ety = d->type;
        break;
    case D_VAR: case D_PARAM:
        if (is_error(d->type))
            return efail(s, n);
        n->ety = d->type;
        n->lv = !is_void(d->type); /* not an lvalue: void is not an object type */
        break;
    default:
        serr(s, n, "'%s' is not a value", d->name != NULL ? d->name->name : "?");
        return efail(s, n);
    }
    if (d->linkage != L_NONE && s->unevaluated == 0) {
        struct decl *e = d->entity != NULL ? d->entity : d;

        e->used = 1;
    }
    /* any reference, also in sizeof (6.7.4p3); reported if f stays inline */
    if (s->inline_func != NULL && d->linkage == L_INTERNAL)
        inline_issue(s, n->file, n->line, 1, d->name->name);
    return n;
}

static struct node *generic(struct sema *s, struct node *n)
{
    struct node *ctrl, *a, *sel = NULL, *dflt = NULL;
    struct type *t;
    unsigned count = 0;

    for (a = n->b; a != NULL; a = a->next) {
        if (++count > SEMA_MAX_GENERIC) {
            serr(s, a, "more than %d associations in one _Generic selection",
                 SEMA_MAX_GENERIC);
            return efail(s, n);
        }
    }
    s->unevaluated++;
    ctrl = rexpr(s, n->a);
    s->unevaluated--;
    n->a = ctrl;
    t = vtype(s, ctrl);
    for (a = n->b; a != NULL; a = a->next) {
        struct node *b;

        a->a = expr(s, a->a);
        if (a->type == NULL) {
            if (dflt != NULL) {
                serr(s, a, "duplicate default association in _Generic (C17 6.5.1.1p2)");
                return efail(s, n);
            }
            dflt = a;
            continue;
        }
        if (check_type(s, a->type, a->file, a->line) < 0)
            return efail(s, n);
        if (!is_complete(a->type) || a->type->kind == TY_FUNC) {
            serr(s, a, "_Generic association has type '%s', which is not a complete object "
                 "type (C17 6.5.1.1p2)", type_str(s, a->type));
            return efail(s, n);
        }
        for (b = n->b; b != a; b = b->next) {
            if (b->type != NULL && compatible(b->type, a->type)) {
                serr(s, a, "_Generic association types '%s' and '%s' are compatible "
                     "(C17 6.5.1.1p2)", type_str(s, b->type), type_str(s, a->type));
                return efail(s, n);
            }
        }
        if (!is_error(t) && compatible(t, a->type))
            sel = a;
    }
    if (is_error(t))
        return efail(s, n);
    if (sel == NULL)
        sel = dflt;
    if (sel == NULL) {
        serr(s, n, "_Generic selector of type '%s' is not compatible with any association "
             "(C17 6.5.1.1p2)", type_str(s, t));
        return efail(s, n);
    }
    n->c = sel->a;
    n->ety = sel->a->ety;
    n->lv = sel->a->lv;
    n->cst = sel->a->cst;
    n->cerr = sel->a->cerr;
    n->ival = sel->a->ival;
    n->ihi = sel->a->ihi;
    n->known = sel->a->known;
    return n;
}

/* ----------------------------------------------------------- postfix */

static struct node *call(struct sema *s, struct node *n)
{
    struct node *f = rexpr(s, n->a), *arg, **link;
    struct type *ft;
    struct decl *param;
    unsigned i = 0;

    n->a = f;
    if (is_error(f->ety))
        return efail(s, n);
    if (!is_pointer(f->ety) || f->ety->base->kind != TY_FUNC) {
        serr(s, n, "called object of type '%s' is not a function or function pointer "
             "(C17 6.5.2.2p1)", type_str(s, f->ety));
        return efail(s, n);
    }
    ft = f->ety->base;
    param = ft->proto == FN_PROTOTYPE ? ft->params : NULL;
    for (link = &n->b; *link != NULL; link = &(*link)->next, i++) {
        arg = *link;
        if (param != NULL) {
            char what[64];

            (void)snprintf(what, sizeof what, "passing argument %u of", i + 1);
            arg = assign_conv(s, expr(s, arg), param->type, what, arg);
            param = param->next;
        } else if (!ft->variadic && ft->proto == FN_PROTOTYPE) {
            serr(s, arg, "too many arguments to function call, expected %u (C17 6.5.2.2p2)",
                 ft->nparams);
            return efail(s, n);
        } else {
            /* after the `...`, or any argument without a prototype (6.5.2.2p6-7): the
             * default argument promotions; the count is not checked without one */
            arg = rexpr(s, arg);
            if (is_error(arg->ety)) {
                ;
            } else if (is_void(arg->ety) || !is_complete(arg->ety)) {
                serr(s, arg, "argument %u has %s type '%s'", i + 1,
                     is_void(arg->ety) ? "void" : "incomplete", type_str(s, arg->ety));
                arg = efail(s, arg);
            } else if (arg->ety->kind == TY_FLOAT) {
                arg = new_conv(s, arg, basic_type(s, TY_DOUBLE), CV_DEFAULT_ARG);
            } else if (is_integer(arg->ety)) {
                arg = convert(s, arg, ptype(s, arg), CV_DEFAULT_ARG);
            }
        }
        *link = arg;
    }
    if (param != NULL) {
        serr(s, n, "too few arguments to function call, expected %u, have %u "
             "(C17 6.5.2.2p2)", ft->nparams, i);
        return efail(s, n);
    }
    if (!is_void(ft->base) && !is_complete(ft->base)) {
        serr(s, n, "calling a function with incomplete return type '%s' (C17 6.5.2.2p1)",
             type_str(s, ft->base));
        return efail(s, n);
    }
    n->ety = unqual(s, ft->base);
    return n;
}

static struct node *subscript(struct sema *s, struct node *n)
{
    struct node *a = rexpr(s, n->a), *b = rexpr(s, n->b), *ptr, *idx;

    n->a = a;
    n->b = b;
    if (is_error(a->ety) || is_error(b->ety))
        return efail(s, n);
    ptr = is_pointer(a->ety) ? a : b;
    idx = ptr == a ? b : a;
    if (!is_pointer(ptr->ety) || !is_integer(idx->ety)) {
        serr(s, n, "subscripted value is not an array or pointer, or the subscript is not "
             "an integer (have '%s' and '%s', C17 6.5.2.1p1)", type_str(s, a->ety),
             type_str(s, b->ety));
        return efail(s, n);
    }
    if (!is_complete(ptr->ety->base)) {
        serr(s, n, "subscript of a pointer to %s type '%s' (C17 6.5.2.1p1)",
             ptr->ety->base->kind == TY_FUNC ? "function" : "incomplete",
             type_str(s, ptr->ety->base));
        return efail(s, n);
    }
    n->ety = ptr->ety->base;
    n->lv = 1;
    return n;
}

static struct node *member(struct sema *s, struct node *n)
{
    struct node *a = n->op == P_DOT ? expr(s, n->a) : rexpr(s, n->a);
    const struct type *t;
    const struct member_ref *m;
    unsigned quals;

    n->a = a;
    if (is_error(a->ety))
        return efail(s, n);
    if (n->op == P_DOT) {
        t = a->ety;
        if (!is_struct_union(t)) {
            serr(s, n, "request for member '%s' in something of type '%s', which is not a "
                 "struct or union (C17 6.5.2.3p1)", n->name->name, type_str(s, t));
            return efail(s, n);
        }
    } else {
        if (!is_pointer(a->ety) || !is_struct_union(a->ety->base)) {
            serr(s, n, "the operand of '->' has type '%s', which is not a pointer to a "
                 "struct or union (C17 6.5.2.3p2)", type_str(s, a->ety));
            return efail(s, n);
        }
        t = a->ety->base;
    }
    if (!t->tag->complete) {
        serr(s, n, "member access '%s' into incomplete type '%s'", n->name->name,
             type_str(s, t));
        return efail(s, n);
    }
    m = find_member(t->tag, n->name);
    if (m == NULL) {
        serr(s, n, "'%s' has no member named '%s'", type_str(s, t), n->name->name);
        return efail(s, n);
    }
    quals = t->quals | m->quals;
    n->decl = m->member;
    n->off = m->offset;
    n->ety = with_quals(s, m->member->type, m->member->type->quals | quals);
    n->lv = n->op == P_DOT ? a->lv : 1;
    return n;
}

/* ++ and -- (6.5.2.4, 6.5.3.1) */
static struct node *incdec(struct sema *s, struct node *n, const char *what)
{
    struct node *a = expr(s, n->a);

    n->a = a;
    if (is_error(a->ety))
        return efail(s, n);
    if (!a->lv || !is_modifiable(a->ety)) {
        serr(s, n, "the operand of %s is not a modifiable lvalue (C17 6.5.2.4p1)", what);
        return efail(s, n);
    }
    if (!is_arith(a->ety) && !(is_pointer(a->ety) && is_complete(a->ety->base))) {
        serr(s, n, "the operand of %s has type '%s', not a real or pointer-to-object type",
             what, type_str(s, a->ety));
        return efail(s, n);
    }
    if (a->ety->quals & Q_ATOMIC) {
        char text[48];

        /* an atomic read-modify-write (6.5.2.4p2), which no source uses (D-200) */
        (void)snprintf(text, sizeof text, "%s on an _Atomic object", what);
        sunsupported(s, n->file, n->line, text);
        return efail(s, n);
    }
    n->ety = vtype(s, a);
    return n;
}

struct node *compound_literal(struct sema *s, struct node *n)
{
    struct decl *d = salloc(s, sizeof *d);

    if (d == NULL)
        return efail(s, n);
    if (check_type(s, n->type, n->file, n->line) < 0)
        return efail(s, n);
    if (n->type->kind == TY_FUNC ||
        (!is_complete(n->type) &&
         !(n->type->kind == TY_ARRAY && !n->type->alen_known && is_complete(n->type->base)))) {
        serr(s, n, "compound literal has type '%s', not a complete object type or an array "
             "of unknown size (C17 6.5.2.5p1)", type_str(s, n->type));
        return efail(s, n);
    }
    d->kind = D_VAR;
    d->type = n->type;
    d->file = n->file;
    d->line = n->line;
    d->init = n->b;
    d->implicit = 1;
    d->analysed = 1;
    d->duration = s->func == NULL ? SD_STATIC : SD_AUTO;
    check_initializer(s, d, d->duration == SD_STATIC);
    n->decl = d;
    n->ety = d->type;
    n->lv = 1;
    return n;
}

/* ------------------------------------------------------------- unary */

static struct node *address(struct sema *s, struct node *n)
{
    struct node *a = expr(s, n->a);

    n->a = a;
    if (is_error(a->ety))
        return efail(s, n);
    if (a->kind == N_MEMBER && a->decl != NULL && a->decl->bitfield) {
        serr(s, n, "cannot take the address of bit-field '%s' (C17 6.5.3.2p1)",
             a->name->name);
        return efail(s, n);
    }
    if (!(a->lv || a->ety->kind == TY_FUNC || (a->kind == N_UNARY && a->op == P_STAR))) {
        serr(s, n, "the operand of unary '&' is not an lvalue or function designator "
             "(C17 6.5.3.2p1)");
        return efail(s, n);
    }
    if (is_register(a)) {
        serr(s, n, "address of register variable requested (C17 6.5.3.2p1)");
        return efail(s, n);
    }
    n->ety = pointer_to(s, a->ety);
    return n;
}

static struct node *unary(struct sema *s, struct node *n)
{
    struct node *a;

    switch (n->op) {
    case P_AMP:
        return address(s, n);
    case P_INC: case P_DEC:
        return incdec(s, n, n->op == P_INC ? "'++'" : "'--'");
    case P_STAR:
        a = rexpr(s, n->a);
        n->a = a;
        if (is_error(a->ety))
            return efail(s, n);
        if (!is_pointer(a->ety)) {
            serr(s, n, "the operand of unary '*' has type '%s', not a pointer "
                 "(C17 6.5.3.2p2)", type_str(s, a->ety));
            return efail(s, n);
        }
        n->ety = a->ety->base;
        n->lv = n->ety->kind != TY_FUNC && !is_void(n->ety);
        return n;
    case P_NOT:
        a = scalar_cond(s, n->a, "the operand of '!'");
        n->a = a;
        if (is_error(a->ety))
            return efail(s, n);
        n->ety = basic_type(s, TY_INT);
        fold_unary(s, n);
        return n;
    default: /* + - ~ */
        a = rexpr(s, n->a);
        if (is_error(a->ety)) {
            n->a = a;
            return efail(s, n);
        }
        if (n->op == P_TILDE ? !is_integer(a->ety) : !is_arith(a->ety)) {
            n->a = a;
            serr(s, n, "wrong type argument to unary '%s' ('%s', C17 6.5.3.3p1)",
                 n->op == P_PLUS ? "+" : n->op == P_MINUS ? "-" : "~", type_str(s, a->ety));
            return efail(s, n);
        }
        a = promote(s, a);
        n->a = a;
        n->ety = vtype(s, a);
        fold_unary(s, n);
        return n;
    }
}

static int size_operand(struct sema *s, struct node *at, struct type *t, const char *op,
                        uint64_t *size)
{
    if (is_error(t))
        return -1;
    if (t->kind == TY_FUNC || !is_complete(t)) {
        serr(s, at, "invalid application of '%s' to %s type '%s' (C17 6.5.3.4p1)", op,
             t->kind == TY_FUNC ? "a function" : "an incomplete", type_str(s, t));
        return -1;
    }
    if (size != NULL && type_size(t, size) < 0) {
        serr(s, at, "'%s' of a type that is too large", op);
        return -1;
    }
    return 0;
}

static struct node *size_of(struct sema *s, struct node *n)
{
    uint64_t size;
    struct type *t;

    if (n->kind == N_SIZEOF_EXPR) {
        struct node *a;

        s->unevaluated++;
        a = expr(s, n->a);
        s->unevaluated--;
        n->a = a;
        if (a->kind == N_MEMBER && a->decl != NULL && a->decl->bitfield) {
            serr(s, n, "'sizeof' applied to a bit-field (C17 6.5.3.4p1)");
            return efail(s, n);
        }
        t = a->ety;
    } else {
        t = n->type;
        if (check_type(s, t, n->file, n->line) < 0)
            return efail(s, n);
    }
    if (size_operand(s, n, t, n->kind == N_ALIGNOF ? "_Alignof" : "sizeof",
                     n->kind == N_ALIGNOF ? NULL : &size) < 0)
        return efail(s, n);
    n->ety = s->size_t_type;
    n->cst = CK_INT;
    set_value(n, ci_u64(n->kind == N_ALIGNOF ? type_align(t) : size));
    return n;
}

static struct node *cast(struct sema *s, struct node *n)
{
    struct node *a;
    struct type *to = n->type;

    if (check_type(s, to, n->file, n->line) < 0) {
        n->a = expr(s, n->a);
        return efail(s, n);
    }
    a = rexpr(s, n->a);
    n->a = a;
    if (is_error(a->ety))
        return efail(s, n);
    if (is_void(to)) {
        n->ety = basic_type(s, TY_VOID);
        return n;
    }
    if (!is_scalar(to)) {
        serr(s, n, "conversion to non-scalar type '%s' requested (C17 6.5.4p2)",
             type_str(s, to));
        return efail(s, n);
    }
    if (!is_scalar(a->ety)) {
        serr(s, n, "cannot cast an operand of type '%s' to '%s' (C17 6.5.4p2)",
             type_str(s, a->ety), type_str(s, to));
        return efail(s, n);
    }
    if ((is_pointer(to) && is_floating(a->ety)) || (is_floating(to) && is_pointer(a->ety))) {
        serr(s, n, "cannot cast between a pointer and a floating type ('%s' to '%s', "
             "C17 6.5.4p4)", type_str(s, a->ety), type_str(s, to));
        return efail(s, n);
    }
    n->ety = unqual(s, to);
    fold_conv(s, n, a);
    return n;
}

/* ------------------------------------------------------------ dispatch */

/* Analyses expression n; returns it (its operands may have been wrapped). A missing
 * operand (after a parse error) is an error expression: never NULL. */
struct node *expr(struct sema *s, struct node *n)
{
    if (n == NULL) {
        n = salloc(s, sizeof *n);
        if (n == NULL) {
            s->none.kind = N_ERROR;
            s->none.ety = s->err;
            s->none.analysed = 1;
            s->none.next = NULL;
            return &s->none;
        }
        n->kind = N_ERROR;
    }
    if (n->analysed)
        return n;
    n->analysed = 1;
    n->cst = CK_NONE;
    n->lv = 0;
    if (sema_stopped(s))
        return efail(s, n);
    switch (n->kind) {
    case N_IDENT:
        return ident(s, n);
    case N_INT:
        n->ety = n->type;
        n->cst = CK_INT;
        n->ihi = 0;
        return n;
    case N_CHAR:
        n->ety = n->type;
        n->cst = CK_INT;
        n->ihi = n->type->kind == TY_INT && (n->ival >> 63) != 0 ? ~(uint64_t)0 : 0;
        return n;
    case N_FLOAT:
        n->ety = n->type;
        n->cst = CK_ARITH;
        fold_float_const(s, n);
        return n;
    case N_STRING:
        n->ety = string_type(s, n);
        n->lv = 1;
        return n;
    case N_GENERIC:
        return generic(s, n);
    case N_CALL:
        return call(s, n);
    case N_INDEX:
        return subscript(s, n);
    case N_MEMBER:
        return member(s, n);
    case N_POSTINC: case N_POSTDEC:
        return incdec(s, n, n->kind == N_POSTINC ? "'++'" : "'--'");
    case N_COMPOUND:
        return compound_literal(s, n);
    case N_UNARY:
        return unary(s, n);
    case N_SIZEOF_EXPR: case N_SIZEOF_TYPE: case N_ALIGNOF:
        return size_of(s, n);
    case N_CAST:
        return cast(s, n);
    case N_BINARY:
        return binary_expr(s, n);
    case N_COND:
        return conditional_expr(s, n);
    case N_ASSIGN:
        return assignment_expr(s, n);
    case N_COMMA:
        n->a = expr(s, n->a);
        n->b = rexpr(s, n->b);
        if (is_error(n->a->ety) || is_error(n->b->ety))
            return efail(s, n);
        n->ety = vtype(s, n->b);
        /* with constant operands the value is known, but a comma may only be in a
         * part of a constant expression that is not evaluated (6.6p3): CE_COMMA, in
         * the constant class of the right operand */
        if (n->a->cst != CK_NONE && n->b->cst != CK_NONE && is_arith(n->ety)) {
            n->cst = n->b->cst;
            n->cerr = CE_COMMA;
            n->ival = n->b->ival;
            n->ihi = n->b->ihi;
            n->known = n->b->known;
        }
        return n;
    case N_BUILTIN:
        return builtin_call(s, n);
    case N_INIT_LIST:
        serr(s, n, "braced initializer list used as an expression");
        return efail(s, n);
    default:
        return efail(s, n);
    }
}
