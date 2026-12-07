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

static struct node *fail(struct sema *s, struct node *n)
{
    n->ety = s->err;
    n->lv = 0;
    n->cst = CK_NONE;
    return n;
}

struct node *new_conv(struct sema *s, struct node *e, struct type *to, int reason)
{
    struct node *c = salloc(s, sizeof *c);

    if (c == NULL)
        return e;
    c->kind = N_CONV;
    c->op = (unsigned char)reason;
    c->file = e->file;
    c->line = e->line;
    c->depth = e->depth + 1u;
    c->a = e;
    c->next = e->next;
    e->next = NULL;
    c->ety = to;
    c->analysed = 1;
    fold_conv(s, c, e);
    return c;
}

/* The declaration an lvalue's storage comes from through '.' and '[]' of an array. */
static const struct decl *base_object(const struct node *e)
{
    for (;;) {
        if (e->kind == N_IDENT)
            return e->decl;
        if (e->kind == N_MEMBER && e->op == P_DOT)
            e = e->a;
        else if (e->kind == N_INDEX && e->a->kind == N_CONV && e->a->op == CV_DECAY)
            e = e->a->a;
        else
            return NULL;
    }
}

static int is_register(const struct node *e)
{
    const struct decl *d = base_object(e);

    return d != NULL && d->storage == SC_REGISTER && (d->kind == D_VAR || d->kind == D_PARAM);
}

/* Array and function decay (6.3.2.1p3-4); other expressions are returned as they are. */
struct node *rvalue(struct sema *s, struct node *e)
{
    struct type *t = e->ety;

    if (is_error(t))
        return e;
    if (t->kind == TY_ARRAY) {
        if (is_register(e)) {
            serr(s, e, "address of register variable requested (array decay, C17 6.3.2.1p3)");
            return fail(s, e);
        }
        return new_conv(s, e, pointer_to(s, t->base), CV_DECAY);
    }
    if (t->kind == TY_FUNC)
        return new_conv(s, e, pointer_to(s, t), CV_FUNC);
    return e;
}

struct node *rexpr(struct sema *s, struct node *n)
{
    return rvalue(s, expr(s, n));
}

/* The value type of an analysed rvalue. */
static struct type *vtype(struct sema *s, const struct node *e)
{
    return unqual(s, e->ety);
}

/* Converts e (an rvalue) to `to` unless the types are already compatible. */
struct node *convert(struct sema *s, struct node *e, struct type *to, int reason)
{
    if (is_error(e->ety) || is_error(to))
        return e;
    if (compatible_unqual(e->ety, to) && e->ety->kind == to->kind &&
        (e->ety->kind != TY_POINTER || compatible(e->ety->base, to->base)))
        return e;
    return new_conv(s, e, unqual(s, to), reason);
}

/* The integer-promoted type of e, a bit-field's width considered (6.3.1.1p2). */
static struct type *ptype(struct sema *s, const struct node *e)
{
    const struct node *m = e;

    while (m->kind == N_GENERIC && m->c != NULL)
        m = m->c;
    if (m->kind == N_MEMBER && m->decl != NULL && m->decl->bitfield && is_integer(e->ety)) {
        unsigned w = m->decl->bwidth;

        if (w < 32 || int_kind(e->ety) == TY_INT || int_kind(e->ety) == TY_BOOL)
            return basic_type(s, TY_INT);
        return basic_type(s, TY_UINT);
    }
    return promoted(s, e->ety);
}

static struct node *promote(struct sema *s, struct node *e)
{
    return convert(s, e, ptype(s, e), CV_PROMOTE);
}

/* -------------------------------------------------------- assignment rules */

static int quals_kept(const struct type *to, const struct type *from)
{
    return (object_quals(from) & ~object_quals(to)) == 0;
}

/*
 * e (analysed, not yet decayed) converted as if by assignment to the unqualified
 * version of `to` (6.5.16.1p1), for assignment, initialization, argument passing and
 * return; `what` describes the context in the diagnostic.
 */
struct node *assign_conv(struct sema *s, struct node *e, struct type *to,
                         const char *what, const struct node *at)
{
    struct type *from;

    e = rvalue(s, e);
    from = e->ety;
    if (is_error(from) || is_error(to))
        return e;
    to = unqual(s, to);
    if (is_arith(to) && is_arith(from))
        return convert(s, e, to, CV_ASSIGN);
    if (is_struct_union(to) && is_struct_union(from) && compatible_unqual(to, from)) {
        if (!is_complete(from)) {
            serr(s, at, "%s an object of incomplete type '%s'", what, type_str(s, from));
            return fail(s, e);
        }
        return e;
    }
    if (is_pointer(to)) {
        if (is_npc(e))
            return new_conv(s, e, to, CV_NULL);
        if (is_pointer(from)) {
            struct type *l = to->base, *r = from->base;

            if (compatible_unqual(l, r) ||
                (is_void(l) && r->kind != TY_FUNC) || (is_void(r) && l->kind != TY_FUNC)) {
                if (!quals_kept(l, r)) {
                    serr(s, at, "%s '%s' from '%s' discards qualifiers of the pointed-to "
                         "type (C17 6.5.16.1p1)", what, type_str(s, to), type_str(s, from));
                    return fail(s, e);
                }
                return convert(s, e, to, CV_ASSIGN);
            }
            serr(s, at, "incompatible pointer types %s '%s' from '%s' (C17 6.5.16.1p1)",
                 what, type_str(s, to), type_str(s, from));
            return fail(s, e);
        }
    }
    if (to->kind == TY_BOOL && is_pointer(from))
        return convert(s, e, to, CV_ASSIGN);
    serr(s, at, "incompatible types %s '%s' from '%s' (C17 6.5.16.1p1)", what,
         type_str(s, to), type_str(s, from));
    return fail(s, e);
}

/* A controlling expression or && || ! operand: scalar (6.8.4.1p1, 6.8.5p2, 6.5.13). */
struct node *scalar_cond(struct sema *s, struct node *e, const char *what)
{
    e = rexpr(s, e);
    if (!is_error(e->ety) && !is_scalar(e->ety)) {
        serr(s, e, "%s has type '%s', which is not a scalar type", what, type_str(s, e->ety));
        return fail(s, e);
    }
    return e;
}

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
        return fail(s, n);
    switch (d->kind) {
    case D_ENUMCONST: {
        int64_t v;

        if (enum_value(s, d, &v) < 0)
            return fail(s, n);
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
            return fail(s, n);
        n->ety = d->type;
        n->lv = !is_void(d->type); /* not an lvalue: void is not an object type */
        break;
    default:
        serr(s, n, "'%s' is not a value", d->name != NULL ? d->name->name : "?");
        return fail(s, n);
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
            return fail(s, n);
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
                return fail(s, n);
            }
            dflt = a;
            continue;
        }
        if (check_type(s, a->type, a->file, a->line) < 0)
            return fail(s, n);
        if (!is_complete(a->type) || a->type->kind == TY_FUNC) {
            serr(s, a, "_Generic association has type '%s', which is not a complete object "
                 "type (C17 6.5.1.1p2)", type_str(s, a->type));
            return fail(s, n);
        }
        for (b = n->b; b != a; b = b->next) {
            if (b->type != NULL && compatible(b->type, a->type)) {
                serr(s, a, "_Generic association types '%s' and '%s' are compatible "
                     "(C17 6.5.1.1p2)", type_str(s, b->type), type_str(s, a->type));
                return fail(s, n);
            }
        }
        if (!is_error(t) && compatible(t, a->type))
            sel = a;
    }
    if (is_error(t))
        return fail(s, n);
    if (sel == NULL)
        sel = dflt;
    if (sel == NULL) {
        serr(s, n, "_Generic selector of type '%s' is not compatible with any association "
             "(C17 6.5.1.1p2)", type_str(s, t));
        return fail(s, n);
    }
    n->c = sel->a;
    n->ety = sel->a->ety;
    n->lv = sel->a->lv;
    n->cst = sel->a->cst;
    n->cerr = sel->a->cerr;
    n->ival = sel->a->ival;
    n->ihi = sel->a->ihi;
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
        return fail(s, n);
    if (!is_pointer(f->ety) || f->ety->base->kind != TY_FUNC) {
        serr(s, n, "called object of type '%s' is not a function or function pointer "
             "(C17 6.5.2.2p1)", type_str(s, f->ety));
        return fail(s, n);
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
            return fail(s, n);
        } else {
            /* after the `...`, or any argument without a prototype (6.5.2.2p6-7): the
             * default argument promotions; the count is not checked without one */
            arg = rexpr(s, arg);
            if (is_error(arg->ety)) {
                ;
            } else if (is_void(arg->ety) || !is_complete(arg->ety)) {
                serr(s, arg, "argument %u has %s type '%s'", i + 1,
                     is_void(arg->ety) ? "void" : "incomplete", type_str(s, arg->ety));
                arg = fail(s, arg);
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
        return fail(s, n);
    }
    if (!is_void(ft->base) && !is_complete(ft->base)) {
        serr(s, n, "calling a function with incomplete return type '%s' (C17 6.5.2.2p1)",
             type_str(s, ft->base));
        return fail(s, n);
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
        return fail(s, n);
    ptr = is_pointer(a->ety) ? a : b;
    idx = ptr == a ? b : a;
    if (!is_pointer(ptr->ety) || !is_integer(idx->ety)) {
        serr(s, n, "subscripted value is not an array or pointer, or the subscript is not "
             "an integer (have '%s' and '%s', C17 6.5.2.1p1)", type_str(s, a->ety),
             type_str(s, b->ety));
        return fail(s, n);
    }
    if (!is_complete(ptr->ety->base)) {
        serr(s, n, "subscript of a pointer to %s type '%s' (C17 6.5.2.1p1)",
             ptr->ety->base->kind == TY_FUNC ? "function" : "incomplete",
             type_str(s, ptr->ety->base));
        return fail(s, n);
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
        return fail(s, n);
    if (n->op == P_DOT) {
        t = a->ety;
        if (!is_struct_union(t)) {
            serr(s, n, "request for member '%s' in something of type '%s', which is not a "
                 "struct or union (C17 6.5.2.3p1)", n->name->name, type_str(s, t));
            return fail(s, n);
        }
    } else {
        if (!is_pointer(a->ety) || !is_struct_union(a->ety->base)) {
            serr(s, n, "the operand of '->' has type '%s', which is not a pointer to a "
                 "struct or union (C17 6.5.2.3p2)", type_str(s, a->ety));
            return fail(s, n);
        }
        t = a->ety->base;
    }
    if (!t->tag->complete) {
        serr(s, n, "member access '%s' into incomplete type '%s'", n->name->name,
             type_str(s, t));
        return fail(s, n);
    }
    m = find_member(t->tag, n->name);
    if (m == NULL) {
        serr(s, n, "'%s' has no member named '%s'", type_str(s, t), n->name->name);
        return fail(s, n);
    }
    quals = t->quals;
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
        return fail(s, n);
    if (!a->lv || !is_modifiable(a->ety)) {
        serr(s, n, "the operand of %s is not a modifiable lvalue (C17 6.5.2.4p1)", what);
        return fail(s, n);
    }
    if (!is_arith(a->ety) && !(is_pointer(a->ety) && is_complete(a->ety->base))) {
        serr(s, n, "the operand of %s has type '%s', not a real or pointer-to-object type",
             what, type_str(s, a->ety));
        return fail(s, n);
    }
    n->ety = vtype(s, a);
    return n;
}

struct node *compound_literal(struct sema *s, struct node *n)
{
    struct decl *d = salloc(s, sizeof *d);

    if (d == NULL)
        return fail(s, n);
    if (check_type(s, n->type, n->file, n->line) < 0)
        return fail(s, n);
    if (n->type->kind == TY_FUNC ||
        (!is_complete(n->type) &&
         !(n->type->kind == TY_ARRAY && !n->type->alen_known && is_complete(n->type->base)))) {
        serr(s, n, "compound literal has type '%s', not a complete object type or an array "
             "of unknown size (C17 6.5.2.5p1)", type_str(s, n->type));
        return fail(s, n);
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
        return fail(s, n);
    if (a->kind == N_MEMBER && a->decl != NULL && a->decl->bitfield) {
        serr(s, n, "cannot take the address of bit-field '%s' (C17 6.5.3.2p1)",
             a->name->name);
        return fail(s, n);
    }
    if (!(a->lv || a->ety->kind == TY_FUNC || (a->kind == N_UNARY && a->op == P_STAR))) {
        serr(s, n, "the operand of unary '&' is not an lvalue or function designator "
             "(C17 6.5.3.2p1)");
        return fail(s, n);
    }
    if (is_register(a)) {
        serr(s, n, "address of register variable requested (C17 6.5.3.2p1)");
        return fail(s, n);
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
            return fail(s, n);
        if (!is_pointer(a->ety)) {
            serr(s, n, "the operand of unary '*' has type '%s', not a pointer "
                 "(C17 6.5.3.2p2)", type_str(s, a->ety));
            return fail(s, n);
        }
        n->ety = a->ety->base;
        n->lv = n->ety->kind != TY_FUNC && !is_void(n->ety);
        return n;
    case P_NOT:
        a = scalar_cond(s, n->a, "the operand of '!'");
        n->a = a;
        if (is_error(a->ety))
            return fail(s, n);
        n->ety = basic_type(s, TY_INT);
        fold_unary(s, n);
        return n;
    default: /* + - ~ */
        a = rexpr(s, n->a);
        if (is_error(a->ety)) {
            n->a = a;
            return fail(s, n);
        }
        if (n->op == P_TILDE ? !is_integer(a->ety) : !is_arith(a->ety)) {
            n->a = a;
            serr(s, n, "wrong type argument to unary '%s' ('%s', C17 6.5.3.3p1)",
                 n->op == P_PLUS ? "+" : n->op == P_MINUS ? "-" : "~", type_str(s, a->ety));
            return fail(s, n);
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
            return fail(s, n);
        }
        t = a->ety;
    } else {
        t = n->type;
        if (check_type(s, t, n->file, n->line) < 0)
            return fail(s, n);
    }
    if (size_operand(s, n, t, n->kind == N_ALIGNOF ? "_Alignof" : "sizeof",
                     n->kind == N_ALIGNOF ? NULL : &size) < 0)
        return fail(s, n);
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
        return fail(s, n);
    }
    a = rexpr(s, n->a);
    n->a = a;
    if (is_error(a->ety))
        return fail(s, n);
    if (is_void(to)) {
        n->ety = basic_type(s, TY_VOID);
        return n;
    }
    if (!is_scalar(to)) {
        serr(s, n, "conversion to non-scalar type '%s' requested (C17 6.5.4p2)",
             type_str(s, to));
        return fail(s, n);
    }
    if (!is_scalar(a->ety)) {
        serr(s, n, "cannot cast an operand of type '%s' to '%s' (C17 6.5.4p2)",
             type_str(s, a->ety), type_str(s, to));
        return fail(s, n);
    }
    if ((is_pointer(to) && is_floating(a->ety)) || (is_floating(to) && is_pointer(a->ety))) {
        serr(s, n, "cannot cast between a pointer and a floating type ('%s' to '%s', "
             "C17 6.5.4p4)", type_str(s, a->ety), type_str(s, to));
        return fail(s, n);
    }
    n->ety = unqual(s, to);
    fold_conv(s, n, a);
    return n;
}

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
    return fail(s, n);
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

static struct node *equality_pointers(struct sema *s, struct node *n)
{
    struct node *a = n->a, *b = n->b;

    if (is_pointer(a->ety) && is_npc(b)) {
        n->b = new_conv(s, b, vtype(s, a), CV_NULL);
        return n;
    }
    if (is_pointer(b->ety) && is_npc(a)) {
        n->a = new_conv(s, a, vtype(s, b), CV_NULL);
        return n;
    }
    if (!is_pointer(a->ety) || !is_pointer(b->ety))
        return NULL;
    if (compatible_unqual(a->ety->base, b->ety->base))
        return n;
    if (void_pointer(a->ety) && b->ety->base->kind != TY_FUNC) {
        n->b = new_conv(s, b, vtype(s, a), CV_POINTER);
        return n;
    }
    if (void_pointer(b->ety) && a->ety->base->kind != TY_FUNC) {
        n->a = new_conv(s, a, vtype(s, b), CV_POINTER);
        return n;
    }
    return NULL;
}

static struct node *binary(struct sema *s, struct node *n)
{
    struct node *a, *b;
    struct type *ta, *tb;
    int op = n->op;

    if (op == P_ANDAND || op == P_OROR) {
        n->a = scalar_cond(s, n->a, op == P_ANDAND ? "the operand of '&&'" : "the operand of '||'");
        n->b = scalar_cond(s, n->b, op == P_ANDAND ? "the operand of '&&'" : "the operand of '||'");
        if (is_error(n->a->ety) || is_error(n->b->ety))
            return fail(s, n);
        n->ety = basic_type(s, TY_INT);
        fold_binary(s, n);
        return n;
    }
    a = n->a = rexpr(s, n->a);
    b = n->b = rexpr(s, n->b);
    ta = a->ety;
    tb = b->ety;
    if (is_error(ta) || is_error(tb))
        return fail(s, n);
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
        if (equality_pointers(s, n) != NULL)
            return n;
        return bad_operands(s, n, a, b);
    default:
        return bad_operands(s, n, a, b);
    }
    fold_binary(s, n);
    return n;
}

static struct node *conditional(struct sema *s, struct node *n)
{
    struct node *t, *f;
    struct type *tt, *tf;

    n->a = scalar_cond(s, n->a, "the condition of '?:'");
    t = n->b = rexpr(s, n->b);
    f = n->c = rexpr(s, n->c);
    tt = t->ety;
    tf = f->ety;
    if (is_error(n->a->ety) || is_error(tt) || is_error(tf))
        return fail(s, n);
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
        unsigned q = tt->base->quals | tf->base->quals;

        n->ety = pointer_to(s, with_quals(s, basic_type(s, TY_VOID), q));
        n->b = convert(s, t, n->ety, CV_POINTER);
        n->c = convert(s, f, n->ety, CV_POINTER);
    } else {
        serr(s, n, "type mismatch in conditional expression ('%s' and '%s', C17 6.5.15p3)",
             type_str(s, tt), type_str(s, tf));
        return fail(s, n);
    }
    fold_cond(s, n);
    return n;
}

static struct node *assignment(struct sema *s, struct node *n)
{
    struct node *a = n->a = expr(s, n->a), *b;
    struct type *ta = a->ety, *tb;
    int op = n->op;

    if (is_error(ta)) {
        n->b = expr(s, n->b);
        return fail(s, n);
    }
    if (!a->lv) {
        n->b = expr(s, n->b);
        serr(s, n, "lvalue required as the left operand of assignment (C17 6.5.16p2)");
        return fail(s, n);
    }
    if (!is_modifiable(ta)) {
        n->b = expr(s, n->b);
        serr(s, n, "the left operand of assignment is not modifiable: %s (C17 6.5.16p2)",
             ta->kind == TY_ARRAY ? "it has array type" : (ta->quals & Q_CONST)
             ? "it is const-qualified" : !is_complete(ta) ? "it has incomplete type"
             : "it has a const-qualified member");
        return fail(s, n);
    }
    n->ety = vtype(s, a);
    if (op == P_ASSIGN) {
        n->b = assign_conv(s, expr(s, n->b), ta, "assigning to", n);
        if (is_error(n->b->ety))
            return fail(s, n);
        return n;
    }
    b = n->b = rexpr(s, n->b);
    tb = b->ety;
    if (is_error(tb))
        return fail(s, n);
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
        return fail(s, n);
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
        return binary(s, n);
    case N_COND:
        return conditional(s, n);
    case N_ASSIGN:
        return assignment(s, n);
    case N_COMMA:
        n->a = expr(s, n->a);
        n->b = rexpr(s, n->b);
        if (is_error(n->a->ety) || is_error(n->b->ety))
            return fail(s, n);
        n->ety = vtype(s, n->b);
        /* with constant operands the value is known, but a comma may only be in a
         * part of a constant expression that is not evaluated (6.6p3): CE_COMMA */
        if (n->a->cst != CK_NONE && n->b->cst == CK_INT && is_integer(n->ety)) {
            n->cst = CK_INT;
            n->cerr = CE_COMMA;
            set_value(n, node_value(n->b));
        }
        return n;
    case N_BUILTIN:
        return builtin_call(s, n);
    case N_INIT_LIST:
        serr(s, n, "braced initializer list used as an expression");
        return fail(s, n);
    default:
        return fail(s, n);
    }
}
