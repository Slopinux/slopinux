/*
 * Conversions (C17 6.3) and the assignment rules (6.5.16.1) of the expression analysis
 * (sexpr.c): the error expression, implicit conversion nodes (N_CONV above the
 * converted operand, which keeps its own type), lvalue and decay rules, integer
 * promotions, conversion as if by assignment and scalar conditions.
 */

#include <string.h>

#include "sema.h"

struct node *efail(struct sema *s, struct node *n)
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

static const struct node *selected_expr(const struct node *e)
{
    while (e->kind == N_GENERIC && e->c != NULL)
        e = e->c;
    return e;
}

const struct decl *selected_bitfield(const struct node *e)
{
    e = selected_expr(e);
    return e->kind == N_MEMBER && e->decl != NULL && e->decl->bitfield ? e->decl : NULL;
}

/* The declaration an lvalue's storage comes from through '.' and '[]' of an array. */
static const struct decl *base_object(const struct node *e)
{
    for (;;) {
        e = selected_expr(e);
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

int is_register(const struct node *e)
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
            return efail(s, e);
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
struct type *vtype(struct sema *s, const struct node *e)
{
    return unqual(s, e->ety);
}

/* Converts e (an rvalue) to `to` unless the types are already compatible. The value of
 * an atomic lvalue has the non-atomic type (6.3.2.1p2). */
struct node *convert(struct sema *s, struct node *e, struct type *to, int reason)
{
    struct type *from;

    if (is_error(e->ety) || is_error(to))
        return e;
    from = vtype(s, e);
    if (compatible_unqual(from, to) && from->kind == to->kind &&
        (from->kind != TY_POINTER || compatible(from->base, to->base)))
        return e;
    return new_conv(s, e, unqual(s, to), reason);
}

/* The integer-promoted type of e, a bit-field's width considered (6.3.1.1p2). */
struct type *ptype(struct sema *s, const struct node *e)
{
    const struct decl *field = selected_bitfield(e);

    if (field != NULL && is_integer(e->ety)) {
        unsigned w = field->bwidth;

        if (w < 32 || int_kind(e->ety) == TY_INT || int_kind(e->ety) == TY_BOOL)
            return basic_type(s, TY_INT);
        return basic_type(s, TY_UINT);
    }
    return promoted(s, e->ety);
}

struct node *promote(struct sema *s, struct node *e)
{
    return convert(s, e, ptype(s, e), CV_PROMOTE);
}

/* -------------------------------------------------------- assignment rules */

/* _Atomic is none of the qualifiers to keep: an atomic type is no qualified version of
 * another (6.2.5p27), so `void *p = &atomic;` discards nothing. */
static int quals_kept(const struct type *to, const struct type *from)
{
    return (object_quals(from) & ~object_quals(to) & ~Q_ATOMIC) == 0;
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
            return efail(s, e);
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
                    return efail(s, e);
                }
                return convert(s, e, to, CV_ASSIGN);
            }
            serr(s, at, "incompatible pointer types %s '%s' from '%s' (C17 6.5.16.1p1)",
                 what, type_str(s, to), type_str(s, from));
            return efail(s, e);
        }
    }
    if (to->kind == TY_BOOL && is_pointer(from))
        return convert(s, e, to, CV_ASSIGN);
    serr(s, at, "incompatible types %s '%s' from '%s' (C17 6.5.16.1p1)", what,
         type_str(s, to), type_str(s, from));
    return efail(s, e);
}

/* A controlling expression or && || ! operand: scalar (6.8.4.1p1, 6.8.5p2, 6.5.13). */
struct node *scalar_cond(struct sema *s, struct node *e, const char *what)
{
    e = rexpr(s, e);
    if (!is_error(e->ety) && !is_scalar(e->ety)) {
        serr(s, e, "%s has type '%s', which is not a scalar type", what, type_str(s, e->ety));
        return efail(s, e);
    }
    return e;
}
