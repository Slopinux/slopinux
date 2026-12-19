/*
 * Types (C17 6.2.5, 6.7.2): construction and the type that a list of declaration
 * specifiers denotes. Only the valid multisets of C17 6.7.2p2 are accepted, plus
 * GCC's `__int128`, `signed __int128` and `unsigned __int128` (owner decision of
 * 2026-12-06, docs/slopcc/README.md). _Complex and _Imaginary (optional in C17) are refused.
 */

#include "cc.h"

struct type *new_type(struct parser *p, int kind, const struct tok *at)
{
    struct type *t = cc_alloc(p, sizeof *t);

    (void)at;
    if (t == NULL)
        return NULL;
    t->kind = (unsigned char)kind;
    t->depth = 1;
    return t;
}

/* A pointer, array or function type over `base`, counting the tree depth. */
struct type *derive(struct parser *p, int kind, struct type *base, const struct tok *at)
{
    struct type *t;

    if (base == NULL)
        return NULL;
    if (base->depth >= CC_MAX_TREE_DEPTH) {
        syntax(p, at, "type too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
        return NULL;
    }
    t = new_type(p, kind, at);
    if (t == NULL)
        return NULL;
    t->base = base;
    t->depth = (unsigned short)(base->depth + 1u);
    return t;
}

/* `t` with `quals` added (a copy; the original is unchanged). */
struct type *qualify(struct parser *p, struct type *t, unsigned quals)
{
    struct type *q;

    if (t == NULL || (t->quals | quals) == t->quals)
        return t;
    q = cc_alloc(p, sizeof *q);
    if (q == NULL)
        return NULL;
    *q = *t;
    q->quals = (unsigned char)(t->quals | quals);
    return q;
}

int is_function_type(const struct type *t)
{
    return t != NULL && t->kind == TY_FUNC;
}

/* Builds s->type from the counted type specifiers and qualifiers. */
void specs_type(struct parser *p, struct specs *s)
{
    unsigned bases = s->n_void + s->n_char + s->n_int + s->n_float + s->n_double +
                     s->n_bool + s->n_int128 + s->n_other;
    int kind = TY_ERROR, use_other = 0;
    const struct tok *at = s->at;
    struct type *t;

    if (bases > 1 || s->n_void > 1 || s->n_char > 1 || s->n_int > 1 || s->n_float > 1 ||
        s->n_double > 1 || s->n_bool > 1 || s->n_int128 > 1 || s->n_other > 1) {
        error_at(p, at, "two or more data types in declaration specifiers");
    } else if (s->n_signed + s->n_unsigned > 1) {
        error_at(p, at, s->n_signed != 0 && s->n_unsigned != 0
                 ? "both 'signed' and 'unsigned' in declaration specifiers"
                 : "duplicate 'signed' or 'unsigned'");
    } else if (s->n_short > 1 || (s->n_short != 0 && s->n_long != 0)) {
        error_at(p, at, "invalid combination of 'short' and 'long'");
    } else if (s->n_long > 2) {
        error_at(p, at, "'long long long' is too long");
    } else if (!s->seen_type) {
        error_at(p, at, "type specifier missing (C17 has no implicit int)");
    } else {
        int sign = s->n_signed + s->n_unsigned != 0;
        int size = s->n_short + s->n_long != 0;

        if (s->n_other) {
            use_other = !sign && !size;
            kind = use_other ? TY_INT : TY_ERROR; /* the kind is s->other's */
        } else if (s->n_void || s->n_bool || s->n_float) {
            if (!sign && !size)
                kind = s->n_void ? TY_VOID : s->n_bool ? TY_BOOL : TY_FLOAT;
        } else if (s->n_double) {
            if (!sign && s->n_short == 0 && s->n_long <= 1)
                kind = s->n_long ? TY_LDOUBLE : TY_DOUBLE;
        } else if (s->n_char) {
            if (!size)
                kind = s->n_unsigned ? TY_UCHAR : s->n_signed ? TY_SCHAR : TY_CHAR;
        } else if (s->n_int128) {
            if (!size)
                kind = s->n_unsigned ? TY_UINT128 : TY_INT128;
        } else if (s->n_short) {
            kind = s->n_unsigned ? TY_USHORT : TY_SHORT;
        } else if (s->n_long == 2) {
            kind = s->n_unsigned ? TY_ULLONG : TY_LLONG;
        } else if (s->n_long == 1) {
            kind = s->n_unsigned ? TY_ULONG : TY_LONG;
        } else {
            kind = s->n_unsigned ? TY_UINT : TY_INT;
        }
        if (kind == TY_ERROR)
            error_at(p, at, "invalid combination of type specifiers");
    }
    if (use_other)
        t = s->other; /* struct, union, enum or typedef name: already its own copy */
    else
        t = new_type(p, kind, at);
    s->type = qualify(p, t, s->quals);
}
