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
 *
 * The __atomic_* builtins take what the sources give them (D-200): an object of an
 * integer type of 1, 2, 4 or 8 bytes or, except for add and sub, of pointer type, which
 * may be volatile and, for a load, const, and constant memory orders. Values have its
 * unqualified type. GCC accepts more and only warns about an order that is not valid for
 * the operation.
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

/* ------------------------------------------------------------ __atomic_* */

/* The values of GCC's __ATOMIC_* macros (directive.c). */
enum { MO_RELAXED, MO_CONSUME, MO_ACQUIRE, MO_RELEASE, MO_ACQ_REL, MO_SEQ_CST };

static const char *order_name(int order)
{
    static const char *const names[] = {
        "__ATOMIC_RELAXED", "__ATOMIC_CONSUME", "__ATOMIC_ACQUIRE", "__ATOMIC_RELEASE",
        "__ATOMIC_ACQ_REL", "__ATOMIC_SEQ_CST"
    };

    return names[order];
}

/* Analyses *link, argument i of n, as an integer constant expression: 0 and its value,
 * or -1 after an error. */
static int constant_arg(struct sema *s, struct node *n, struct node **link, unsigned i,
                        struct cint *v)
{
    char what[64];

    (void)snprintf(what, sizeof what, "argument %u of '%s'", i, n->name->name);
    *link = rexpr(s, *link);
    return const_int(s, *link, what, v);
}

#define ORDER(o) (1u << (o))
#define ANY_ORDER ((1u << (MO_SEQ_CST + 1)) - 1)

/*
 * The memory order *link, argument i of n: a constant, and one of the orders in the
 * bit set `valid` (GCC's documentation of each builtin). The order, or -1.
 */
static int valid_order(struct sema *s, struct node *n, struct node **link, unsigned i,
                       unsigned valid)
{
    struct cint v;
    int order;

    if (constant_arg(s, n, link, i, &v) < 0)
        return -1;
    if (v.hi != 0 || v.lo > MO_SEQ_CST) {
        serr(s, *link, "argument %u of '%s' is not a memory order (__ATOMIC_RELAXED to "
             "__ATOMIC_SEQ_CST)", i, n->name->name);
        return -1;
    }
    order = (int)v.lo;
    if (!(valid >> order & 1)) {
        serr(s, *link, "memory order %s is not valid for argument %u of '%s'",
             order_name(order), i, n->name->name);
        return -1;
    }
    return order;
}

/* The order of argument a of n if slopcc supports it, or -1 after an error. */
static int supported_order(struct sema *s, const struct node *n, const struct node *a,
                           int order)
{
    char what[96];

    if (order != MO_CONSUME && order != MO_SEQ_CST)
        return order;
    (void)snprintf(what, sizeof what, "%s in a call to '%s'", order_name(order), n->name->name);
    sunsupported(s, a->file, a->line, what);
    return -1;
}

static int order_arg(struct sema *s, struct node *n, struct node **link, unsigned i,
                     unsigned valid)
{
    int order = valid_order(s, n, link, i, valid);

    return order < 0 ? -1 : supported_order(s, n, *link, order);
}

/*
 * The unqualified type of the object the first argument of n points to, or NULL after an
 * error. GCC takes a volatile object everywhere and a const one for a load; it refuses a
 * const one where the builtin writes, and a restrict one.
 */
static struct type *atomic_object(struct sema *s, struct node *n, int pointers)
{
    const int load = n->builtin == B_ATOMIC_LOAD_N;
    const unsigned allowed = load ? Q_CONST | Q_VOLATILE : Q_VOLATILE;
    const struct type *p;
    uint64_t size;

    n->a = rexpr(s, n->a);
    p = n->a->ety;
    if (is_error(p))
        return NULL;
    if (is_pointer(p) && (p->base->quals & ~allowed) == 0 &&
        ((is_integer(p->base) && p->base->kind != TY_BOOL && p->base->kind != TY_ENUM &&
          type_size(p->base, &size) == 0 && size <= 8) ||
         (pointers && is_pointer(p->base))))
        return unqual(s, p->base);
    serr(s, n->a, "argument 1 of '%s' is not a pointer to a (possibly %svolatile) object of "
         "%san integer type of at most 8 bytes other than _Bool and enum (has '%s')",
         n->name->name, load ? "const or " : "", pointers ? "pointer type or of " : "",
         type_str(s, p));
    return NULL;
}

/* *link, argument i of n, converted to `to` as if by assignment: 0 or -1. */
static int value_arg(struct sema *s, struct node *n, struct node **link, unsigned i,
                     struct type *to)
{
    char what[80];

    (void)snprintf(what, sizeof what, "converting argument %u of '%s' to", i, n->name->name);
    *link = assign_conv(s, expr(s, *link), to, what, *link);
    return is_error((*link)->ety) ? -1 : 0;
}

static struct node *atomic_call(struct sema *s, struct node *n)
{
    const unsigned load = ORDER(MO_RELAXED) | ORDER(MO_CONSUME) | ORDER(MO_ACQUIRE) |
                          ORDER(MO_SEQ_CST);
    const unsigned store = ORDER(MO_RELAXED) | ORDER(MO_RELEASE) | ORDER(MO_SEQ_CST);
    unsigned id = n->builtin;
    struct type *t = atomic_object(s, n, id != B_ATOMIC_ADD_FETCH && id != B_ATOMIC_SUB_FETCH);
    struct node **link = &n->a->next;
    struct cint weak;
    int success, failure;

    if (t == NULL)
        return bad(s, n);
    if (id == B_ATOMIC_LOAD_N) {
        if (order_arg(s, n, link, 2, load) < 0)
            return bad(s, n);
        n->ety = t;
        return n;
    }
    if (id != B_ATOMIC_COMPARE_EXCHANGE_N) {
        if (value_arg(s, n, link, 2, t) < 0 ||
            order_arg(s, n, &(*link)->next, 3,
                      id == B_ATOMIC_STORE_N ? store : ANY_ORDER) < 0)
            return bad(s, n);
        n->ety = id == B_ATOMIC_STORE_N ? basic_type(s, TY_VOID) : t;
        return n;
    }
    /* (object, expected, desired, weak, success order, failure order) */
    if (value_arg(s, n, link, 2, pointer_to(s, t)) < 0)
        return bad(s, n);
    link = &(*link)->next;
    if (value_arg(s, n, link, 3, t) < 0)
        return bad(s, n);
    link = &(*link)->next;
    if (constant_arg(s, n, link, 4, &weak) < 0)
        return bad(s, n);
    if (!ci_zero_p(weak)) {
        sunsupported(s, (*link)->file, (*link)->line, "a weak '__atomic_compare_exchange_n'");
        return bad(s, n);
    }
    link = &(*link)->next;
    success = order_arg(s, n, link, 5, ANY_ORDER);
    if (success < 0)
        return bad(s, n);
    link = &(*link)->next;
    failure = valid_order(s, n, link, 6, load);
    if (failure < 0)
        return bad(s, n);
    if (failure == MO_SEQ_CST || /* success is not: it is not supported */
        (failure != MO_RELAXED && success != MO_ACQUIRE && success != MO_ACQ_REL)) {
        serr(s, *link, "the failure memory order of '%s' is stronger than the success order",
             n->name->name);
        return bad(s, n);
    }
    if (supported_order(s, n, *link, failure) < 0)
        return bad(s, n);
    n->ety = basic_type(s, TY_BOOL);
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
        if (n->type->quals & Q_ATOMIC) {
            sunsupported(s, n->file, n->line, "'va_arg' of an _Atomic type");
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
    case B_NAN: case B_NANF: case B_NANL: {
        char what[96];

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
        if (is_error(n->a->ety))
            return bad(s, n);
        (void)snprintf(what, sizeof what,
                       "a non-string-literal argument to '%s' (no Slopinux source uses one)",
                       n->name->name);
        sunsupported(s, n->file, n->line, what);
        return bad(s, n);
    }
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
            (r->ety->base->quals & (Q_CONST | Q_ATOMIC))) {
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
    case B_UNREACHABLE: case B_TRAP:
        return n;
    case B_THREAD_POINTER:
        n->ety = s->void_ptr;
        return n;
    case B_ATOMIC_LOAD_N: case B_ATOMIC_STORE_N: case B_ATOMIC_EXCHANGE_N:
    case B_ATOMIC_COMPARE_EXCHANGE_N: case B_ATOMIC_ADD_FETCH: case B_ATOMIC_SUB_FETCH:
        return atomic_call(s, n);
    default:
        serr(s, n, "internal error: no semantics for '%s'", n->name->name);
        return bad(s, n);
    }
}
