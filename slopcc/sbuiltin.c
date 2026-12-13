/*
 * Semantics of the __builtin_* calls (builtin.c has the table; docs/slopcc/README.md §5 lists
 * every use in the sources). The result types follow GCC's documentation of each
 * builtin; where GCC accepts an argument that makes the builtin's behaviour undefined
 * or meaningless (va_arg of a type changed by the default argument promotions, a
 * va_start whose second argument is not the last parameter), slopcc reports an error
 * (owner decision of 2026-12-06: strict where the sources do not need otherwise).
 *
 * Constant classes: __builtin_offsetof is an integer constant expression when its
 * array designators are; __builtin_huge_val*, __builtin_inf* and __builtin_nan* with a
 * string literal are arithmetic constant expressions (C17 7.12p4-5 require INFINITY
 * and NAN to be constant expressions); every other builtin is a call. GCC folds
 * __builtin_clz* and __builtin_ctz* of a constant into an integer constant expression;
 * C17 does not require that and no source needs it, so slopcc does not (owner decision
 * of 2026-12-06, docs/slopcc/README.md §1 item 14).
 */

#include "sema.h"

static struct node *bad(struct sema *s, struct node *n)
{
    n->ety = s->err;
    n->cst = CK_NONE;
    return n;
}

static struct node *va_list_arg(struct sema *s, struct node *e, struct node *n, unsigned i)
{
    e = rexpr(s, e);
    if (!is_error(e->ety) && !is_va_list_type(s, e->ety)) {
        serr(s, e, "argument %u of '%s' is not a va_list (has '%s')", i, n->name->name,
             type_str(s, e->ety));
        e->ety = s->err;
    }
    return e;
}

static struct node *real_floating_arg(struct sema *s, struct node *e, struct node *n)
{
    e = rexpr(s, e);
    if (!is_error(e->ety) && !is_floating(e->ety)) {
        serr(s, e, "non-floating-point argument of type '%s' in a call to '%s'",
             type_str(s, e->ety), n->name->name);
        e->ety = s->err;
    }
    return e;
}

static struct node *integer_arg(struct sema *s, struct node *e, struct node *n, unsigned i)
{
    e = rexpr(s, e);
    if (!is_error(e->ety) && !is_integer(e->ety)) {
        serr(s, e, "argument %u of '%s' does not have an integer type (has '%s')", i,
             n->name->name, type_str(s, e->ety));
        e->ety = s->err;
    }
    return e;
}

/* A type that the default argument promotions change (C17 7.16.1.1p2). */
static int promotable(const struct type *t)
{
    if (t->kind == TY_FLOAT)
        return 1;
    if (!is_integer(t))
        return 0;
    switch (int_kind(t)) {
    case TY_BOOL: case TY_CHAR: case TY_SCHAR: case TY_UCHAR: case TY_SHORT: case TY_USHORT:
        return 1;
    default:
        return 0;
    }
}

static struct node *va_start_call(struct sema *s, struct node *n)
{
    struct node *ap = n->a, *last = ap != NULL ? ap->next : NULL;
    const struct decl *p, *lastp = NULL;

    n->a = va_list_arg(s, ap, n, 1);
    n->a->next = last;
    if (last != NULL)
        n->a->next = expr(s, last);
    n->ety = basic_type(s, TY_VOID);
    /* the parameters the body sees (deftype), not the composite type's copies */
    if (s->func == NULL || s->func->deftype == NULL || !s->func->deftype->variadic) {
        serr(s, n, "'va_start' used in a function with fixed arguments (C17 7.16.1.4p1)");
        return bad(s, n);
    }
    for (p = s->func->deftype->params; p != NULL; p = p->next)
        lastp = p;
    last = n->a->next;
    if (last == NULL || last->kind != N_IDENT || last->decl == NULL || last->decl != lastp) {
        serr(s, n, "the second argument of 'va_start' is not the last named parameter "
             "(C17 7.16.1.4p4)");
        return bad(s, n);
    }
    if (lastp->storage == SC_REGISTER || promotable(lastp->type)) {
        serr(s, n, "the last named parameter before '...' is declared 'register' or has a "
             "type changed by the default argument promotions (C17 7.16.1.4p4)");
        return bad(s, n);
    }
    return n;
}

static struct node *offsetof_call(struct sema *s, struct node *n)
{
    struct type *t = n->type;
    struct node *d;
    uint64_t off = 0;
    int constant = 1;

    n->ety = s->size_t_type;
    if (check_type(s, t, n->file, n->line) < 0)
        return bad(s, n);
    if (!is_struct_union(t) || !t->tag->complete) {
        serr(s, n, "the first argument of 'offsetof' has type '%s', not a complete struct "
             "or union (C17 7.19p3)", type_str(s, t));
        return bad(s, n);
    }
    for (d = n->b; d != NULL; d = d->next) {
        if (d->name != NULL) {
            const struct member_ref *m;

            if (!is_struct_union(t) || !t->tag->complete) {
                serr(s, d, "'%s' in 'offsetof' is not a member of a complete struct or "
                     "union", d->name->name);
                return bad(s, n);
            }
            m = find_member(t->tag, d->name);
            if (m == NULL) {
                serr(s, d, "'%s' has no member named '%s'", type_str(s, t), d->name->name);
                return bad(s, n);
            }
            if (m->member->bitfield) {
                serr(s, d, "'offsetof' of bit-field '%s' (C17 7.19p3)", d->name->name);
                return bad(s, n);
            }
            if (m->offset > SEMA_MAX_OBJECT - off)
                constant = 0;
            off += m->offset;
            t = m->member->type;
        } else {
            struct node *i = rexpr(s, d->a);
            struct cint v;
            uint64_t esize;

            d->a = i;
            if (is_error(i->ety))
                return bad(s, n);
            if (t->kind != TY_ARRAY || !is_integer(i->ety)) {
                serr(s, d, "array designator in 'offsetof' applied to '%s', not an array, or "
                     "with a non-integer index", type_str(s, t));
                return bad(s, n);
            }
            if (type_size(t->base, &esize) < 0)
                return bad(s, n);
            if (i->cst != CK_INT) {
                serr(s, i, "array index in 'offsetof' is not an integer constant expression");
                return bad(s, n);
            }
            if (const_int(s, i, "array index in 'offsetof'", &v) < 0)
                return bad(s, n);
            if ((is_signed_kind(int_kind(i->ety)) && ci_neg_p(v)) || v.hi != 0 ||
                (esize != 0 && v.lo > (SEMA_MAX_OBJECT - off) / esize)) {
                serr(s, i, "array index in 'offsetof' is negative or too large");
                return bad(s, n);
            }
            off += v.lo * esize;
            t = t->base;
        }
    }
    if (!constant) {
        serr(s, n, "'offsetof' result is too large");
        return bad(s, n);
    }
    n->cst = CK_INT;
    set_value(n, ci_u64(off));
    return n;
}

static int result_kind(unsigned id)
{
    switch (id) {
    case B_HUGE_VAL: case B_INF: case B_NAN: return TY_DOUBLE;
    case B_HUGE_VALF: case B_INFF: case B_NANF: return TY_FLOAT;
    case B_HUGE_VALL: case B_INFL: case B_NANL: return TY_LDOUBLE;
    case B_CLZ: case B_CLZL: case B_CLZLL: case B_CTZ: case B_CTZL: case B_CTZLL:
    case B_ISNAN: case B_ISINF: case B_ISFINITE:
    case B_ISNORMAL: case B_SIGNBIT: case B_FPCLASSIFY:
        return TY_INT;
    case B_BSWAP16: return TY_USHORT;
    case B_BSWAP32: return TY_UINT;
    case B_BSWAP64: return TY_ULONG;
    case B_ADD_OVERFLOW: case B_SUB_OVERFLOW: case B_MUL_OVERFLOW: return TY_BOOL;
    default: return TY_VOID;
    }
}

static int param_kind(unsigned id)
{
    switch (id) {
    case B_CLZ: case B_CTZ: case B_BSWAP32: return TY_UINT;
    case B_CLZL: case B_CTZL: case B_BSWAP64: return TY_ULONG;
    case B_CLZLL: case B_CTZLL: return TY_ULLONG;
    case B_BSWAP16: return TY_USHORT;
    default: return TY_VOID;
    }
}

struct node *builtin_call(struct sema *s, struct node *n)
{
    struct node *a = n->a, **link;
    unsigned id = n->builtin, i;

    n->ety = basic_type(s, result_kind(id));
    switch (id) {
    case B_VA_START:
        return va_start_call(s, n);
    case B_VA_ARG:
        n->a = va_list_arg(s, a, n, 1);
        if (check_type(s, n->type, n->file, n->line) < 0)
            return bad(s, n);
        if (!is_complete(n->type) || n->type->kind == TY_ARRAY) {
            serr(s, n, "'va_arg' of type '%s', not a complete non-array object type",
                 type_str(s, n->type));
            return bad(s, n);
        }
        if (promotable(n->type)) {
            serr(s, n, "'va_arg' of type '%s', which the default argument promotions change "
                 "(C17 7.16.1.1p2)", type_str(s, n->type));
            return bad(s, n);
        }
        n->ety = unqual(s, n->type);
        return is_error(n->a->ety) ? bad(s, n) : n;
    case B_VA_END:
        n->a = va_list_arg(s, a, n, 1);
        return is_error(n->a->ety) ? bad(s, n) : n;
    case B_VA_COPY: {
        struct node *src = a->next;

        n->a = va_list_arg(s, a, n, 1);
        n->a->next = va_list_arg(s, src, n, 2);
        return is_error(n->a->ety) || is_error(n->a->next->ety) ? bad(s, n) : n;
    }
    case B_OFFSETOF:
        return offsetof_call(s, n);
    case B_HUGE_VAL: case B_HUGE_VALF: case B_HUGE_VALL: case B_INF: case B_INFF:
    case B_INFL:
        n->cst = CK_ARITH;
        fold_float_builtin(s, n, 0);
        return n;
    case B_NAN: case B_NANF: case B_NANL:
        if (a->kind == N_STRING && a->str->prefix == SP_NONE) {
            n->a = expr(s, a);
            n->cst = CK_ARITH;
            if (a->str->count == 0)
                fold_float_builtin(s, n, 1);
            else
                sunsupported(s, n->file, n->line, "a NaN with a payload (__builtin_nan with "
                             "a nonempty string; no Slopinux source uses one)");
            return n;
        }
        n->a = assign_conv(s, expr(s, a),
                           pointer_to(s, with_quals(s, basic_type(s, TY_CHAR), Q_CONST)),
                           "passing argument 1 of", a);
        return is_error(n->a->ety) ? bad(s, n) : n;
    case B_ISNAN: case B_ISINF: case B_ISFINITE: case B_ISNORMAL: case B_SIGNBIT:
        n->a = real_floating_arg(s, a, n);
        return is_error(n->a->ety) ? bad(s, n) : n;
    case B_FPCLASSIFY:
        for (link = &n->a, i = 1; *link != NULL; link = &(*link)->next, i++) {
            if (i < 6) {
                struct node *e = integer_arg(s, *link, n, i);

                *link = is_error(e->ety) ? e : convert(s, e, basic_type(s, TY_INT), CV_ASSIGN);
            } else {
                *link = real_floating_arg(s, *link, n);
            }
            if (is_error((*link)->ety))
                return bad(s, n);
        }
        return n;
    case B_CLZ: case B_CLZL: case B_CLZLL: case B_CTZ: case B_CTZL: case B_CTZLL:
    case B_BSWAP16: case B_BSWAP32: case B_BSWAP64:
        n->a = integer_arg(s, a, n, 1);
        if (is_error(n->a->ety))
            return bad(s, n);
        n->a = convert(s, n->a, basic_type(s, param_kind(id)), CV_ASSIGN);
        return n;
    case B_ADD_OVERFLOW: case B_SUB_OVERFLOW: case B_MUL_OVERFLOW: {
        struct node *x = a, *y = a->next, *r = y->next;

        n->a = integer_arg(s, x, n, 1);
        n->a->next = integer_arg(s, y, n, 2);
        n->a->next->next = rexpr(s, r);
        r = n->a->next->next;
        if (is_error(n->a->ety) || is_error(n->a->next->ety) || is_error(r->ety))
            return bad(s, n);
        if (!is_pointer(r->ety) || !is_integer(r->ety->base) ||
            r->ety->base->kind == TY_BOOL || r->ety->base->kind == TY_ENUM ||
            (r->ety->base->quals & Q_CONST)) {
            serr(s, r, "argument 3 of '%s' is not a pointer to a non-const integer type other "
                 "than _Bool and enum (has '%s')", n->name->name, type_str(s, r->ety));
            return bad(s, n);
        }
        return n;
    }
    case B_MEMCPY: {
        /* void *__builtin_memcpy(void *, const void *, size_t), as memcpy (C17 7.24.2.1) */
        struct type *params[3];

        params[0] = pointer_to(s, basic_type(s, TY_VOID));
        params[1] = pointer_to(s, with_quals(s, basic_type(s, TY_VOID), Q_CONST));
        params[2] = s->size_t_type;
        n->ety = params[0];
        for (link = &n->a, i = 0; i < 3 && *link != NULL; link = &(*link)->next, i++) {
            char what[32];

            (void)snprintf(what, sizeof what, "passing argument %u of", i + 1);
            *link = assign_conv(s, expr(s, *link), params[i], what, *link);
            if (is_error((*link)->ety))
                return bad(s, n);
        }
        return n;
    }
    case B_UNREACHABLE:
        return n;
    default:
        serr(s, n, "internal error: no semantics for '%s'", n->name->name);
        return bad(s, n);
    }
}
