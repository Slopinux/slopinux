/*
 * Types in semantic analysis (C17 6.2.5, 6.2.7, 6.3.1, 6.7.6; x86-64 System V ABI
 * 3.1.2): predicates, sizes and alignments, integer promotions and the usual
 * arithmetic conversions, compatible and composite types, and check_type(), which
 * validates a declared type and completes it (array lengths, adjusted parameters).
 *
 * Types are values (cc.h): a typedef name or a qualifier makes a copy, so these
 * functions look at kinds and tags, never at type pointers. Sizes are checked
 * against SEMA_MAX_OBJECT when a type is checked, so the multiplications here
 * cannot overflow afterwards (type_size() checks anyway).
 */

#include <string.h>

#include "sema.h"

/* ------------------------------------------------------------- predicates */

int is_integer(const struct type *t)
{
    return t != NULL && ((t->kind >= TY_BOOL && t->kind <= TY_UINT128) || t->kind == TY_ENUM);
}

int is_floating(const struct type *t)
{
    return t != NULL && t->kind >= TY_FLOAT && t->kind <= TY_LDOUBLE;
}

int is_arith(const struct type *t)
{
    return is_integer(t) || is_floating(t);
}

int is_pointer(const struct type *t)
{
    return t != NULL && t->kind == TY_POINTER;
}

int is_scalar(const struct type *t)
{
    return is_arith(t) || is_pointer(t);
}

int is_struct_union(const struct type *t)
{
    return t != NULL && (t->kind == TY_STRUCT || t->kind == TY_UNION);
}

int is_void(const struct type *t)
{
    return t != NULL && t->kind == TY_VOID;
}

int is_error(const struct type *t)
{
    return t == NULL || t->kind == TY_ERROR;
}

int is_object_type(const struct type *t)
{
    return t != NULL && t->kind != TY_FUNC;
}

/* Complete object type (C17 6.2.5p1); the error type counts as complete. */
int is_complete(const struct type *t)
{
    if (t == NULL)
        return 0;
    switch (t->kind) {
    case TY_VOID: case TY_FUNC:
        return 0;
    case TY_ARRAY:
        return t->alen_known && is_complete(t->base);
    case TY_STRUCT: case TY_UNION:
        return t->tag->complete;
    case TY_ENUM:
        return t->tag->complete;
    default:
        return 1;
    }
}

int is_char_kind(int kind)
{
    return kind == TY_CHAR || kind == TY_SCHAR || kind == TY_UCHAR;
}

/* The integer kind an integer type behaves as: an enum's compatible type. */
int int_kind(const struct type *t)
{
    if (t->kind == TY_ENUM)
        return t->tag->under != 0 ? t->tag->under : TY_INT;
    return t->kind;
}

int is_signed_kind(int kind)
{
    switch (kind) {
    case TY_CHAR: case TY_SCHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG:
    case TY_INT128:
        return 1;
    default:
        return 0;
    }
}

/* Width in bits of an integer kind (_Bool counts as 8: its value bits are 1). */
unsigned kind_width(int kind)
{
    switch (kind) {
    case TY_BOOL: case TY_CHAR: case TY_SCHAR: case TY_UCHAR: return 8;
    case TY_SHORT: case TY_USHORT: return 16;
    case TY_INT: case TY_UINT: return 32;
    case TY_INT128: case TY_UINT128: return 128;
    default: return 64;
    }
}

int is_unsigned_type(const struct type *t)
{
    return is_integer(t) && !is_signed_kind(int_kind(t));
}

static int rank(int kind)
{
    switch (kind) {
    case TY_BOOL: return 1;
    case TY_CHAR: case TY_SCHAR: case TY_UCHAR: return 2;
    case TY_SHORT: case TY_USHORT: return 3;
    case TY_INT: case TY_UINT: return 4;
    case TY_LONG: case TY_ULONG: return 5;
    case TY_LLONG: case TY_ULLONG: return 6;
    default: return 7;
    }
}

static int unsigned_of(int kind)
{
    switch (kind) {
    case TY_INT: return TY_UINT;
    case TY_LONG: return TY_ULONG;
    case TY_LLONG: return TY_ULLONG;
    case TY_INT128: return TY_UINT128;
    default: return kind;
    }
}

/* ----------------------------------------------------- type construction */

struct type *basic_type(struct sema *s, int kind)
{
    return s->basic[kind];
}

static struct type *copy_type(struct sema *s, const struct type *t)
{
    struct type *c = salloc(s, sizeof *c);

    if (c == NULL)
        return s->err;
    *c = *t;
    return c;
}

/*
 * t with exactly the qualifiers `quals`. Qualifiers of an array type are its element
 * type's (C17 6.7.3p10): they are added to the element type, and the array keeps them
 * only when it is shown as a typedef name (`const A`, as written; see compatible()).
 */
struct type *with_quals(struct sema *s, struct type *t, unsigned quals)
{
    struct type *c;

    if (is_error(t) || t->quals == quals)
        return t;
    c = copy_type(s, t);
    if (is_error(c))
        return c;
    c->quals = (unsigned char)quals;
    if (c->tdef != NULL && (c->tdef->type->quals & ~quals) != 0)
        c->tdef = NULL; /* no longer the typedef's type */
    if (c->kind == TY_ARRAY) {
        if ((c->base->quals | quals) != c->base->quals)
            c->base = with_quals(s, c->base, c->base->quals | quals);
        if (c->tdef == NULL)
            c->quals = 0; /* shown on the element type */
    }
    return c;
}

struct type *unqual(struct sema *s, struct type *t)
{
    return with_quals(s, t, 0);
}

struct type *pointer_to(struct sema *s, struct type *t)
{
    struct type *p = salloc(s, sizeof *p);

    if (p == NULL)
        return s->err;
    p->kind = TY_POINTER;
    p->base = t;
    p->depth = (unsigned short)(t->depth < CC_MAX_TREE_DEPTH ? t->depth + 1u : t->depth);
    p->checked = 1;
    return p;
}

struct type *array_of(struct sema *s, struct type *elem, uint64_t len)
{
    struct type *a = salloc(s, sizeof *a);

    if (a == NULL)
        return s->err;
    a->kind = TY_ARRAY;
    a->base = elem;
    a->depth = (unsigned short)(elem->depth < CC_MAX_TREE_DEPTH ? elem->depth + 1u
                                                                  : elem->depth);
    a->alen = len;
    a->alen_known = 1;
    a->checked = 1;
    return a;
}

/* ------------------------------------------------------ promotions (6.3.1) */

/* Integer promotion of a type (bit-fields are handled by the caller). */
struct type *promoted(struct sema *s, struct type *t)
{
    if (is_error(t))
        return t;
    if (is_integer(t)) {
        int k = int_kind(t);

        if (rank(k) < rank(TY_INT))
            return basic_type(s, TY_INT);
        if (t->kind == TY_ENUM)
            return basic_type(s, k);
    }
    return unqual(s, t);
}

/* The common real type of the usual arithmetic conversions (6.3.1.8). */
struct type *arith_result(struct sema *s, struct type *a, struct type *b)
{
    int ka, kb;

    if (is_error(a) || is_error(b))
        return s->err;
    if (a->kind == TY_LDOUBLE || b->kind == TY_LDOUBLE)
        return basic_type(s, TY_LDOUBLE);
    if (a->kind == TY_DOUBLE || b->kind == TY_DOUBLE)
        return basic_type(s, TY_DOUBLE);
    if (a->kind == TY_FLOAT || b->kind == TY_FLOAT)
        return basic_type(s, TY_FLOAT);
    ka = int_kind(promoted(s, a));
    kb = int_kind(promoted(s, b));
    if (ka == kb)
        return basic_type(s, ka);
    if (is_signed_kind(ka) == is_signed_kind(kb))
        return basic_type(s, rank(ka) > rank(kb) ? ka : kb);
    {
        int u = is_signed_kind(ka) ? kb : ka, sg = is_signed_kind(ka) ? ka : kb;

        if (rank(u) >= rank(sg))
            return basic_type(s, u);
        if (kind_width(sg) > kind_width(u))
            return basic_type(s, sg);
        return basic_type(s, unsigned_of(sg));
    }
}

/* ------------------------------------------------------ compatibility */

int compatible(const struct type *a, const struct type *b)
{
    if (is_error(a) || is_error(b))
        return 1;
    if (a->kind == TY_ARRAY && b->kind == TY_ARRAY)
        return compatible_unqual(a, b); /* qualifiers are the elements' (6.7.3p10) */
    return a->quals == b->quals && compatible_unqual(a, b);
}

/* The qualifiers of an object of type t: an array's are its element type's (6.7.3p10). */
unsigned object_quals(const struct type *t)
{
    unsigned q = 0;

    while (t->kind == TY_ARRAY) {
        q |= t->quals;
        t = t->base;
    }
    return q | t->quals;
}

/*
 * Whether p is compatible with the type that results from the default argument
 * promotions of o (6.5.2.2p6): the integer promotions and float to double.
 */
static int compatible_promoted(const struct type *p, const struct type *o)
{
    int k = -1;

    if (is_error(p) || is_error(o))
        return 1;
    if (o->kind == TY_FLOAT)
        k = TY_DOUBLE;
    else if (o->kind == TY_ENUM && o->tag->under != 0)
        k = o->tag->under; /* int or unsigned int: rank of int (6.3.1.1p2) */
    else if (is_integer(o) && rank(int_kind(o)) < rank(TY_INT))
        k = TY_INT;
    if (k < 0)
        return compatible_unqual(p, o);
    return p->kind == k || (p->kind == TY_ENUM && p->tag->under == k);
}

/*
 * 6.7.6.3p15 for a prototype p and the type of a definition without one (an
 * identifier list, or `()` in a definition: no parameters): the return types are
 * compatible, there are as many parameters (a `...` is no parameter, and the rule does
 * not mention it, so `int f(int, ...)` fits `int f(a) int a; {...}`), each compatible
 * with the promoted type of the definition's.
 */
int proto_fits_definition(const struct type *p, const struct type *def)
{
    const struct decl *pa, *pd;

    if (p->nparams != def->nparams || !compatible(p->base, def->base))
        return 0;
    for (pa = p->params, pd = def->params; pa != NULL && pd != NULL;
         pa = pa->next, pd = pd->next) {
        if (!compatible_promoted(pa->type, pd->type))
            return 0;
    }
    return 1;
}

/*
 * Compatibility ignoring the top-level qualifiers (C17 6.2.7, 6.7.6), but not _Atomic:
 * an atomic type is no qualified version of the other type (6.2.5p27).
 */
int compatible_unqual(const struct type *a, const struct type *b)
{
    const struct decl *pa, *pb;

    if (is_error(a) || is_error(b))
        return 1;
    if ((a->quals ^ b->quals) & Q_ATOMIC)
        return 0;
    if (a->kind == TY_ENUM && b->kind != TY_ENUM)
        return a->tag->under != 0 && a->tag->under == b->kind;
    if (b->kind == TY_ENUM && a->kind != TY_ENUM)
        return b->tag->under != 0 && b->tag->under == a->kind;
    if (a->kind != b->kind)
        return 0;
    switch (a->kind) {
    case TY_STRUCT: case TY_UNION: case TY_ENUM:
        return a->tag == b->tag;
    case TY_POINTER:
        return compatible(a->base, b->base);
    case TY_ARRAY:
        if (!compatible(a->base, b->base))
            return 0;
        return !(a->alen_known && b->alen_known) || a->alen == b->alen;
    case TY_FUNC:
        if (!compatible(a->base, b->base))
            return 0;
        if (a->proto != FN_PROTOTYPE || b->proto != FN_PROTOTYPE) {
            /* 6.7.6.3p15 as the text reads (owner, 2026-12-07): against the type of a
             * definition with a (possibly empty) identifier list, a prototype needs as
             * many parameters, each compatible with the promoted type of the
             * definition's (proto_fits_definition; `...` is no parameter); against a
             * `()` declarator that is not part of a definition, no `...` and parameter
             * types unchanged by the default argument promotions; two types without a
             * prototype only need compatible return types */
            const struct type *p = a->proto == FN_PROTOTYPE ? a : b;
            const struct type *o = p == a ? b : a;

            if (p->proto != FN_PROTOTYPE)
                return 1;
            if (o->proto == FN_OLDSTYLE || o->fndef)
                return proto_fits_definition(p, o);
            if (p->variadic)
                return 0;
            for (pa = p->params; pa != NULL; pa = pa->next) {
                if (!compatible_promoted(pa->type, pa->type))
                    return 0;
            }
            return 1;
        }
        if (a->nparams != b->nparams || a->variadic != b->variadic)
            return 0;
        for (pa = a->params, pb = b->params; pa != NULL && pb != NULL;
             pa = pa->next, pb = pb->next) {
            if (!compatible_unqual(pa->type, pb->type))
                return 0;
        }
        return 1;
    default:
        return 1;
    }
}

/*
 * Whether a and b are the same type (a typedef redefinition, 6.7p3), not only
 * compatible: an enum is not its underlying type, `int ()` is not `int (int)`, an array
 * of unknown size is not one of known size. Qualifiers of a parameter are not part of
 * the function type (6.7.6.3p15). Iterative along derivations; parameter lists recurse,
 * bounded by the type depth (CC_MAX_TREE_DEPTH).
 */
static int same_type_q(const struct type *a, const struct type *b, int quals)
{
    const struct decl *pa, *pb;

    for (;;) {
        if (is_error(a) || is_error(b))
            return 1;
        if (a->kind != b->kind)
            return 0;
        if (quals && a->kind != TY_ARRAY && a->quals != b->quals)
            return 0; /* an array's qualifiers are its elements' (6.7.3p10) */
        quals = 1;
        switch (a->kind) {
        case TY_STRUCT: case TY_UNION: case TY_ENUM:
            return a->tag == b->tag;
        case TY_POINTER:
            break;
        case TY_ARRAY:
            if (a->alen_known != b->alen_known || (a->alen_known && a->alen != b->alen))
                return 0;
            break;
        case TY_FUNC:
            if (a->proto != b->proto || a->variadic != b->variadic ||
                a->nparams != b->nparams)
                return 0;
            for (pa = a->params, pb = b->params; pa != NULL && pb != NULL;
                 pa = pa->next, pb = pb->next) {
                if (!same_type_q(pa->type, pb->type, 0))
                    return 0;
            }
            break;
        default:
            return 1;
        }
        a = a->base;
        b = b->base;
    }
}

int same_type(const struct type *a, const struct type *b)
{
    return same_type_q(a, b, 1);
}

/* The composite type of two compatible types (6.2.7p3), with a's qualifiers. */
struct type *composite(struct sema *s, struct type *a, struct type *b)
{
    struct type *c;

    if (is_error(a))
        return b;
    if (is_error(b) || a->kind != b->kind)
        return a;
    switch (a->kind) {
    case TY_ARRAY:
        if (a->alen_known && compatible(a->base, b->base) &&
            composite(s, a->base, b->base) == a->base)
            return a;
        c = copy_type(s, a);
        if (is_error(c))
            return c;
        c->tdef = NULL;
        c->base = composite(s, a->base, b->base);
        if (!a->alen_known && b->alen_known) {
            c->alen = b->alen;
            c->alen_known = 1;
            c->size = b->size;
        }
        return c;
    case TY_POINTER: {
        struct type *base = composite(s, a->base, b->base);

        if (base == a->base)
            return a;
        c = copy_type(s, a);
        if (!is_error(c)) {
            c->tdef = NULL;
            c->base = base;
        }
        return c;
    }
    case TY_FUNC: {
        struct decl head, *tail = &head, *pa, *pb;
        int changed = 0;

        if (a->proto != FN_PROTOTYPE || b->proto != FN_PROTOTYPE) {
            /* 6.2.7p3: with one prototype, the composite type is that prototype (with
             * the composite return type); without one, the type of a definition if one
             * is (its parameters still count, 6.7.6.3p15), else a */
            struct type *p = b->proto == FN_PROTOTYPE && a->proto != FN_PROTOTYPE ? b
                             : a->proto != FN_PROTOTYPE && b->proto != FN_PROTOTYPE &&
                               b->fndef && !a->fndef ? b : a;
            struct type *base = composite(s, a->base, b->base);

            if (p == a && base == a->base)
                return a;
            c = copy_type(s, p);
            if (!is_error(c)) {
                c->tdef = NULL;
                c->base = base;
                c->quals = a->quals;
            }
            return c;
        }
        /* a parameter changes only if the composite of the unqualified types differs
         * from a's (the qualifiers of a parameter are not part of the function type,
         * 6.7.6.3p15); copies are made only then */
        for (pa = a->params, pb = b->params; pa != NULL && pb != NULL && !changed;
             pa = pa->next, pb = pb->next) {
            struct type *ua = unqual(s, pa->type);

            changed = composite(s, ua, unqual(s, pb->type)) != ua;
        }
        if (!changed && composite(s, a->base, b->base) == a->base)
            return a;
        memset(&head, 0, sizeof head);
        for (pa = a->params, pb = b->params; pa != NULL && pb != NULL;
             pa = pa->next, pb = pb->next) {
            struct decl *d = salloc(s, sizeof *d);
            struct type *ua = unqual(s, pa->type), *ct;

            if (d == NULL)
                return a;
            *d = *pa;
            d->next = NULL;
            ct = composite(s, ua, unqual(s, pb->type));
            d->type = ct == ua ? pa->type : ct;
            tail->next = d;
            tail = d;
        }
        c = copy_type(s, a);
        if (!is_error(c)) {
            c->tdef = NULL;
            c->base = composite(s, a->base, b->base);
            c->params = head.next;
        }
        return c;
    }
    default:
        return a;
    }
}

/* ------------------------------------------------- size and alignment */

/* Size in bytes: 0, or -1 if t has no size (incomplete, function, void). */
int type_size(const struct type *t, uint64_t *size)
{
    uint64_t elem;

    switch (t->kind) {
    case TY_BOOL: case TY_CHAR: case TY_SCHAR: case TY_UCHAR: *size = 1; return 0;
    case TY_SHORT: case TY_USHORT: *size = 2; return 0;
    case TY_INT: case TY_UINT: case TY_FLOAT: case TY_ENUM: *size = 4; return 0;
    case TY_LONG: case TY_ULONG: case TY_LLONG: case TY_ULLONG: case TY_DOUBLE:
    case TY_POINTER:
        *size = 8;
        return 0;
    case TY_INT128: case TY_UINT128: case TY_LDOUBLE: *size = 16; return 0;
    case TY_STRUCT: case TY_UNION:
        if (!t->tag->complete)
            return -1;
        *size = t->tag->size;
        return 0;
    case TY_ARRAY:
        if (!t->alen_known || type_size(t->base, &elem) < 0)
            return -1;
        if (elem != 0 && t->alen > SEMA_MAX_OBJECT / elem)
            return -1;
        *size = elem * t->alen;
        return 0;
    case TY_ERROR:
        *size = 1;
        return 0;
    default:
        return -1;
    }
}

uint64_t type_align(const struct type *t)
{
    uint64_t size;

    while (t->kind == TY_ARRAY)
        t = t->base;
    switch (t->kind) {
    case TY_STRUCT: case TY_UNION:
        return t->tag->complete ? t->tag->align : 1;
    case TY_VOID: case TY_FUNC: case TY_ERROR:
        return 1;
    default:
        return type_size(t, &size) == 0 ? size : 1;
    }
}

/* Aggregate nesting depth: array levels plus the struct or union nesting. */
unsigned agg_depth(const struct type *t)
{
    unsigned n = 0;

    while (t != NULL && t->kind == TY_ARRAY) {
        n++;
        t = t->base;
    }
    if (is_struct_union(t))
        n += t->tag->nest;
    return n;
}

/* Whether an lvalue of type t is modifiable (C17 6.3.2.1p1). */
int is_modifiable(const struct type *t)
{
    if (is_error(t))
        return 1;
    if (t->kind == TY_ARRAY || t->kind == TY_FUNC || !is_complete(t) || (t->quals & Q_CONST))
        return 0;
    if (is_struct_union(t) && t->tag->has_const)
        return 0;
    return 1;
}

/* Whether t is va_list after decay: pointer to struct __va_list_tag. */
int is_va_list_type(struct sema *s, const struct type *t)
{
    return is_pointer(t) && t->base->kind == TY_STRUCT && t->base->tag == s->p->va_list_tag;
}

/* --------------------------------------------------------- check_type */

/* The adjusted type of a parameter (C17 6.7.6.3p7-8). */
struct type *param_adjust(struct sema *s, struct type *t)
{
    if (t->kind == TY_ARRAY) {
        struct type *p = pointer_to(s, t->base);

        if (!is_error(p))
            p->quals = t->array_quals;
        return p;
    }
    if (t->kind == TY_FUNC)
        return pointer_to(s, t);
    return t;
}

static int check_params(struct sema *s, struct type *t, const char *file, unsigned line)
{
    struct decl *d;
    int ok = 0;

    for (d = t->params; d != NULL; d = d->next) {
        if (d->adjusted)
            continue;
        d->adjusted = 1;
        if (check_type(s, d->type, d->file, d->line) < 0) {
            d->type = s->err;
            ok = -1;
            continue;
        }
        if (d->storage != SC_NONE && d->storage != SC_REGISTER) {
            serr_decl(s, d, "storage class other than 'register' in a parameter "
                      "declaration (C17 6.7.6.3p2)");
            ok = -1;
        }
        if (is_void(d->type)) {
            serr_decl(s, d, "'void' must be the only parameter and unnamed (C17 6.7.6.3p10)");
            d->type = s->err;
            ok = -1;
            continue;
        }
        if (d->type->quals & Q_ATOMIC) {
            sunsupported(s, d->file, d->line, "an _Atomic parameter");
            d->type = s->err;
            ok = -1;
            continue;
        }
        d->type = param_adjust(s, d->type);
        d->duration = SD_AUTO;
        if (d->align != NULL) {
            serr_decl(s, d, "_Alignas in a parameter declaration (C17 6.7.5p2)");
            ok = -1;
        }
        if (check_attrs(s, d, AT_PARAM) < 0)
            ok = -1;
    }
    (void)file;
    (void)line;
    return ok;
}

static int array_length(struct sema *s, struct type *t, const char *file, unsigned line)
{
    struct node *n = t->size;
    struct cint v;
    uint64_t elem;

    if (n == NULL)
        return 0;
    if (!n->analysed)
        n = rexpr(s, n);
    if (is_error(n->ety))
        return -1;
    if (!is_integer(n->ety)) {
        serr(s, n, "size of array has non-integer type '%s'", type_str(s, n->ety));
        return -1;
    }
    if (n->cst != CK_INT) {
        serr(s, n, "array size is not an integer constant expression (variable length "
             "arrays are not supported)");
        return -1;
    }
    if (const_int(s, n, "array size", &v) < 0)
        return -1;
    if (is_signed_kind(int_kind(n->ety)) ? (ci_neg_p(v) || ci_zero_p(v)) : ci_zero_p(v)) {
        serr(s, n, "array size must be greater than zero (C17 6.7.6.2p1)");
        return -1;
    }
    if (type_size(t->base, &elem) < 0)
        return -1;
    if (v.hi != 0 || v.lo > SEMA_MAX_OBJECT || (elem != 0 && v.lo > SEMA_MAX_OBJECT / elem)) {
        serr_at(s, file, line, "array is too large (more than %llu bytes)",
                (unsigned long long)SEMA_MAX_OBJECT);
        return -1;
    }
    t->alen = v.lo;
    t->alen_known = 1;
    return 0;
}

/*
 * Where _Atomic may qualify t: no array or function type (C17 6.7.3p3), and only the
 * integer types that one x86-64 load or store handles atomically (D-200: what the
 * sources use). 0, or -1 after an error.
 */
static int check_atomic(struct sema *s, const struct type *t, const char *file,
                        unsigned line)
{
    uint64_t size;
    char what[300];

    if (t->kind == TY_ARRAY || t->kind == TY_FUNC) {
        serr_at(s, file, line, "_Atomic applied to %s type (C17 6.7.3p3)",
                t->kind == TY_ARRAY ? "an array" : "a function");
        return -1;
    }
    if (is_integer(t) && type_size(t, &size) == 0 && size <= 8)
        return 0;
    (void)snprintf(what, sizeof what, "the type '%s' (only integers of at most 8 bytes may "
                   "be _Atomic)", type_str(s, t));
    sunsupported(s, file, line, what);
    return -1;
}

/*
 * Checks a declared type and completes it: array element types, array sizes
 * (integer constant expressions greater than zero, the size within
 * SEMA_MAX_OBJECT), function return types (not array or function; unqualified,
 * C17 6.7.6.3p5), parameter adjustment, restrict. Returns 0 or -1 after an error.
 */
int check_type(struct sema *s, struct type *t, const char *file, unsigned line)
{
    if (is_error(t))
        return t == NULL ? -1 : 0;
    if (t->checked)
        return 0;
    if ((t->quals & Q_ATOMIC) && check_atomic(s, t, file, line) < 0)
        return -1;
    switch (t->kind) {
    case TY_POINTER:
        if (check_type(s, t->base, file, line) < 0)
            return -1;
        break;
    case TY_ARRAY:
        /* `const A` for an array typedef A: the elements are const (6.7.3p10) */
        if ((t->base->quals | t->quals) != t->base->quals)
            t->base = with_quals(s, t->base, t->base->quals | t->quals);
        if (check_type(s, t->base, file, line) < 0)
            return -1;
        if (t->base->kind == TY_FUNC) {
            serr_at(s, file, line, "declaration of an array of functions (C17 6.7.6.2p1)");
            return -1;
        }
        if (!is_complete(t->base)) {
            serr_at(s, file, line, "array type has incomplete element type '%s' (C17 6.7.6.2p1)",
                    type_str(s, t->base));
            return -1;
        }
        if (is_struct_union(t->base) && t->base->tag->has_flex) {
            serr_at(s, file, line, "array of '%s', which has a flexible array member "
                    "(C17 6.7.2.1p3)", type_str(s, t->base));
            return -1;
        }
        if (!t->alen_known && array_length(s, t, file, line) < 0)
            return -1;
        break;
    case TY_FUNC:
        if (check_type(s, t->base, file, line) < 0)
            return -1;
        if (t->base->kind == TY_ARRAY || t->base->kind == TY_FUNC) {
            serr_at(s, file, line, "function returning %s (C17 6.7.6.3p1)",
                    t->base->kind == TY_ARRAY ? "an array" : "a function");
            return -1;
        }
        if (t->base->quals & Q_ATOMIC) {
            sunsupported(s, file, line, "a function returning an _Atomic type");
            return -1;
        }
        if (t->base->quals != 0)
            t->base = unqual(s, t->base);
        if (check_params(s, t, file, line) < 0)
            return -1;
        break;
    case TY_ENUM:
        /* the parser refuses `enum E` before its definition; inside its own list the
         * type is still incomplete (6.7.2.2p4), and `enum E` may not appear (6.7.2.3p3) */
        if (!t->tag->complete) {
            serr_at(s, file, line, "'enum %s' used inside its own enumerator list, before "
                    "the type is complete (C17 6.7.2.3p3)",
                    t->tag->name != NULL ? t->tag->name->name : "(anonymous)");
            return -1;
        }
        break;
    default:
        break;
    }
    if ((t->quals & Q_RESTRICT) && t->kind != TY_ARRAY &&
        !(t->kind == TY_POINTER && t->base->kind != TY_FUNC)) {
        serr_at(s, file, line, "restrict requires a pointer to an object type (C17 6.7.3p2)");
        return -1;
    }
    t->checked = 1;
    return 0;
}
