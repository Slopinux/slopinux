/*
 * The System V classification of structures and unions passed and returned by value
 * (x86-64 System V ABI 3.2.3 "Parameter Passing"; 14f, docs/slopcc/README.md §14).
 *
 * An aggregate larger than 16 bytes, or with a scalar member that is not at an offset in
 * the whole aggregate that is a multiple of its type's alignment (a `packed` structure, or
 * one nested at any depth), has class MEMORY. Arrays and bit-fields are treated as GCC
 * treats them where that differs from the ABI's text (array() and bit_field() below,
 * D-144 choice 12).
 * Otherwise each of its one or two eightbytes starts with class NO_CLASS and every
 * scalar member (members of nested structures and unions and the first element of an
 * array at their own offsets) merges its class into the eightbytes it occupies:
 *
 *   integers, pointers, _Bool, enums and bit-fields  INTEGER
 *   float, double                                    SSE
 *   long double                                      X87 (bytes 0-7), X87UP (8-15)
 *   __int128                                         INTEGER, INTEGER
 *
 * Merging (ABI 3.2.3 step 4): equal classes stay; NO_CLASS gives the other; MEMORY
 * wins; then INTEGER; X87, X87UP with anything else is MEMORY; else SSE. Then (step 5)
 * a MEMORY eightbyte makes the whole aggregate MEMORY, and so does an X87UP not
 * preceded by X87; nested structures and unions go through step 5 too. Flexible array
 * members and the zero-width bit-fields of a structure occupy nothing.
 *
 * The result (struct ir_agg, ir.h): MEMORY is passed in memory and returned through
 * the hidden pointer; X87+X87UP (a long double alone, possibly in nested aggregates) is
 * passed in memory and returned in %st0; anything else is one or two eightbytes of
 * INTEGER, SSE or NONE, passed in the next registers of their kind and returned in
 * %rax/%rdx and %xmm0/%xmm1.
 */

#include "ir.h"

enum { K_NO, K_INT, K_SSE, K_X87, K_X87UP, K_MEM };

static int merge(int a, int b)
{
    if (a == b)
        return a;
    if (a == K_NO)
        return b;
    if (b == K_NO)
        return a;
    if (a == K_MEM || b == K_MEM)
        return K_MEM;
    if (a == K_INT || b == K_INT)
        return K_INT;
    if (a == K_X87 || a == K_X87UP || b == K_X87 || b == K_X87UP)
        return K_MEM;
    return K_SSE;
}

/* Merges class k into every eightbyte that bytes [off, off + size) touch. */
static void put(int *cls, uint64_t off, uint64_t size, int k)
{
    uint64_t e;

    if (size == 0)
        return;
    for (e = off / 8; e <= (off + size - 1) / 8 && e < 2; e++)
        cls[e] = merge(cls[e], k);
}

static void classify(const struct type *t, uint64_t off, int *cls);

/* The bit-field m of a structure, or of a union (in_union), at byte offset off and bit
 * m->bit of the aggregate. Class INTEGER at any offset, with GCC's two exceptions, which
 * the ABI does not describe (D-144 choice 12): in a union it counts as an integer of the
 * smallest size (1, 2 or 4 bytes) that holds its width, a zero width as one byte; in a
 * structure one of exactly 16 or 32 bits that is not packed and lies where an integer of
 * that size could lie counts as that integer. */
static void bit_field(const struct decl *m, uint64_t off, int in_union, int *cls)
{
    uint64_t first = off + m->bit / 8, size = 1;

    if (m->bwidth == 0 && !in_union)
        return;
    if (in_union)
        size = m->bwidth <= 8 ? 1 : m->bwidth <= 16 ? 2 : 4;
    else if (!m->bpacked && (m->bwidth == 16 || m->bwidth == 32) &&
             (m->offset * 8 + m->bit) % m->bwidth == 0)
        size = m->bwidth / 8;
    if (first % size != 0)
        cls[0] = cls[1] = K_MEM; /* an unaligned integer */
    else
        put(cls, first, m->bwidth == 0 ? 1 : (m->bit % 8 + m->bwidth + 7) / 8, K_INT);
}

/* The members of the structure or union of type t at offset off. */
static void members(const struct type *t, uint64_t off, int *cls)
{
    const struct decl *m;

    for (m = t->tag->members; m != NULL; m = m->next) {
        if (m->kind != D_MEMBER)
            continue;
        if (m->bitfield)
            bit_field(m, off + m->offset, t->kind == TY_UNION, cls);
        else if (m->type->kind != TY_ARRAY || m->type->alen_known) /* not a flexible array */
            classify(m->type, off + m->offset, cls);
    }
}

/* An array at offset off. As in GCC (D-144 choice 12), only the first element is
 * classified, and the array's other eightbytes repeat the classes of the element's. */
static void array(const struct type *t, uint64_t off, int *cls)
{
    uint64_t esize = cg_size(t->base), n = t->alen_known ? t->alen : 0, first = off / 8, e, k;
    int el[2] = { K_NO, K_NO };

    if (n == 0 || esize == 0)
        return;
    classify(t->base, off, el);
    k = (off + esize - 1) / 8 - first + 1; /* the eightbytes of the first element */
    for (e = first; e < 2 && e <= (off + n * esize - 1) / 8; e++)
        cls[e] = merge(cls[e], el[first + (e - first) % k]);
}

/* Merges the classes of the scalars of an object of type t at offset off of the aggregate;
 * a scalar that is misaligned there makes the aggregate MEMORY. */
static void classify(const struct type *t, uint64_t off, int *cls)
{
    int in[2] = { K_NO, K_NO };

    if (t->kind != TY_ARRAY && t->kind != TY_STRUCT && t->kind != TY_UNION &&
        off % type_align(t) != 0) {
        cls[0] = cls[1] = K_MEM;
        return;
    }
    switch (t->kind) {
    case TY_ARRAY:
        array(t, off, cls);
        return;
    case TY_STRUCT: case TY_UNION:
        members(t, off, in);
        if (in[1] == K_X87UP && in[0] != K_X87)
            in[0] = K_MEM; /* the post-merger cleanup, for nested ones too as in GCC */
        cls[0] = merge(cls[0], in[0]);
        cls[1] = merge(cls[1], in[1]);
        return;
    case TY_FLOAT: case TY_DOUBLE:
        put(cls, off, cg_size(t), K_SSE);
        return;
    case TY_LDOUBLE:
        put(cls, off, 8, K_X87);
        put(cls, off + 8, 8, K_X87UP);
        return;
    default: /* every integer type, enums, pointers, __int128 */
        put(cls, off, cg_size(t), K_INT);
        return;
    }
}

/* The bytes an aggregate of class a takes in a frame slot that registers are stored
 * to and loaded from: its size rounded up to whole eightbytes. */
uint64_t abi_padded(const struct ir_agg *a)
{
    return (a->size + 7) & ~(uint64_t)7;
}

/* Classifies the structure or union type t into *out; 0, or -1 after a refusal. */
int abi_classify(struct cg *g, const struct type *t, struct ir_agg *out, const char *file,
                 unsigned line)
{
    int cls[2] = { K_NO, K_NO };
    unsigned k;

    out->size = cg_size(t);
    out->align = type_align(t);
    out->memory = out->ret_memory = out->ret_x87 = 0;
    out->n = 0;
    out->cls[0] = out->cls[1] = AC_NONE;
    if (out->align > 16) {
        cg_unsupported(g, file, line, "structures or unions aligned to more than 16 bytes "
                       "passed or returned by value (no Slopinux source uses them)");
        return -1;
    }
    if (out->size > 16) {
        out->memory = out->ret_memory = 1;
        return 0;
    }
    classify(t, 0, cls);
    if (cls[0] == K_MEM || cls[1] == K_MEM) {
        out->memory = out->ret_memory = 1;
        return 0;
    }
    if (cls[0] == K_X87) {
        /* X87 without X87UP cannot happen (a long double takes 16 bytes) */
        out->memory = 1;
        out->ret_x87 = 1;
        return 0;
    }
    out->n = out->size > 8 ? 2 : 1;
    for (k = 0; k < out->n; k++)
        out->cls[k] = (unsigned char)(cls[k] == K_INT ? AC_INT : cls[k] == K_SSE ? AC_SSE
                                                                                 : AC_NONE);
    return 0;
}
