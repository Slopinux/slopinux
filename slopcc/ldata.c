/*
 * Objects with static or thread storage duration (ir.h): their contents from the analysed
 * initializer (decl->elems, sinit.c), string literals, and the sections they go to.
 *
 * The elements are pieces of the object (bytes of an integer, the units of a string,
 * the bits of a bit-field, an address constant: symbol + addend). Later elements
 * override earlier ones for the same subobject (C17 6.7.9p19), everything not named is
 * zero. The pieces are sorted by offset (stably) and grouped into runs of overlapping
 * pieces; each run is built as bytes by applying its pieces in source order, the gaps
 * between runs are zero fill. So memory and time follow the number and size of the
 * elements, not the object's size (`static char big[1 << 30] = { [1 << 29] = 1 };`
 * is two small zero fills and one byte). An address constant that a later element
 * overwrites only in part cannot be represented in ELF and is refused.
 *
 * Sections: an object whose type is const-qualified (and not volatile) goes to
 * .rodata, every other initialized one to .data, one without nonzero contents to .bss
 * (.rodata when const). String literals go to .rodata, one object per literal.
 * A thread-local object (D-200) goes to .tdata, the image every thread's copy starts
 * from, or without nonzero contents to .tbss, const or not.
 * Alignment: cg_object_align() (the type's, or the requested one, and at least 16 for
 * an array of 16 bytes or more).
 */

#include <string.h>

#include "ir.h"

struct piece {
    uint64_t off, size;      /* bytes the piece touches */
    unsigned order;          /* source order */
    unsigned char kind;      /* PK_* */
    unsigned bit, width;     /* PK_BITS */
    uint64_t value;          /* PK_INT (the low 8 bytes), PK_BITS */
    uint64_t value_hi;       /* PK_INT of more than 8 bytes (long double, __int128): the rest */
    const struct strlit *str;/* PK_STRING */
    unsigned unit;
    struct ir_sym *sym;      /* PK_ADDR */
    int64_t addend;
};

enum { PK_INT, PK_BITS, PK_STRING, PK_ADDR };

int string_unit_size(const struct strlit *str)
{
    switch (str->prefix) {
    case SP_L: case SP_U32: return 4;
    case SP_U16: return 2;
    default: return 1;
    }
}

/* ------------------------------------------------------------ addresses */

static int addr_const(struct cg *g, struct node *e, struct ir_sym **sym, int64_t *addend);

static int add_offset(struct cg *g, const struct node *at, int64_t *addend, uint64_t mul,
                      int64_t k)
{
    /* wrapping arithmetic: an address constant's offset is computed modulo 2^64 like
     * the address itself */
    *addend = (int64_t)((uint64_t)*addend + (uint64_t)k * mul);
    (void)g;
    (void)at;
    return 0;
}

/* The address of lvalue e in an address constant (C17 6.6p9). */
static int addr_lvalue(struct cg *g, struct node *e, struct ir_sym **sym, int64_t *addend)
{
    struct decl *d;

    switch (e->kind) {
    case N_IDENT:
        d = e->decl;
        /* the address of a thread-local object is no address constant (6.6p9; the
         * analysis refuses it) */
        if (d == NULL || d->duration == SD_THREAD ||
            !(d->kind == D_FUNC || d->linkage != L_NONE || d->duration == SD_STATIC))
            break;
        *sym = cg_decl_sym(g, d);
        return *sym != NULL ? 0 : -1;
    case N_STRING:
        *sym = data_string(g, e, cg_size(e->ety));
        return *sym != NULL ? 0 : -1;
    case N_COMPOUND:
        if (e->decl == NULL || e->decl->duration != SD_STATIC)
            break;
        *sym = cg_compound_sym(g, e->decl);
        return *sym != NULL ? 0 : -1;
    case N_GENERIC:
        return addr_lvalue(g, e->c, sym, addend);
    case N_MEMBER:
        if ((e->op == P_ARROW ? addr_const(g, e->a, sym, addend)
                              : addr_lvalue(g, e->a, sym, addend)) < 0)
            return -1;
        return add_offset(g, e, addend, 1, (int64_t)e->off);
    case N_INDEX: {
        struct node *p = is_pointer(e->a->ety) ? e->a : e->b;
        struct node *i = p == e->a ? e->b : e->a;
        int64_t k;

        if (!is_folded(i) || addr_const(g, p, sym, addend) < 0)
            break;
        k = const_i64(i);
        if (!is_signed_kind(int_kind(i->ety)) && cg_size(i->ety) < 8)
            k = (int64_t)(uint64_t)(uint32_t)k;
        return add_offset(g, e, addend, cg_size(e->ety), k);
    }
    case N_UNARY:
        if (e->op == P_STAR)
            return addr_const(g, e->a, sym, addend);
        break;
    default:
        break;
    }
    cg_error(g, e->file, e->line, "internal error: not an address constant");
    return -1;
}

/* An address constant or a pointer-typed integer constant: *sym (NULL for none) plus
 * *addend. */
static int addr_const(struct cg *g, struct node *e, struct ir_sym **sym, int64_t *addend)
{
    if (is_folded(e)) {
        int64_t v = const_i64(e);

        if (!is_signed_kind(int_kind(e->ety)) && cg_size(e->ety) < 8)
            v = (int64_t)(uint64_t)(uint32_t)v;
        else if (cg_size(e->ety) < 8)
            v = (int64_t)(int32_t)(uint32_t)v;
        *addend = (int64_t)((uint64_t)*addend + (uint64_t)v);
        return 0;
    }
    switch (e->kind) {
    case N_CONV:
        if (e->op == CV_DECAY || e->op == CV_FUNC)
            return addr_lvalue(g, e->a, sym, addend);
        return addr_const(g, e->a, sym, addend);
    case N_CAST:
        return addr_const(g, e->a, sym, addend);
    case N_GENERIC:
        return addr_const(g, e->c, sym, addend);
    case N_UNARY:
        if (e->op == P_AMP)
            return addr_lvalue(g, e->a, sym, addend);
        break;
    case N_BINARY:
        if ((e->op == P_PLUS || e->op == P_MINUS) && is_pointer(e->ety)) {
            struct node *p = is_pointer(e->a->ety) ? e->a : e->b;
            struct node *i = p == e->a ? e->b : e->a;
            int64_t k;

            if (!is_folded(i) || addr_const(g, p, sym, addend) < 0)
                break;
            k = const_i64(i);
            if (!is_signed_kind(int_kind(i->ety)) && cg_size(i->ety) < 8)
                k = (int64_t)(uint64_t)(uint32_t)k;
            if (e->op == P_MINUS)
                k = (int64_t)(0 - (uint64_t)k);
            return add_offset(g, e, addend, cg_size(p->ety->base), k);
        }
        break;
    case N_COMMA: case N_COND:
    default:
        break;
    }
    cg_error(g, e->file, e->line, "internal error: initializer is not a constant the code "
             "generator knows");
    return -1;
}

/* ---------------------------------------------------------------- pieces */

/* The piece of element e of an object (0, or -1 after an error). */
static int make_piece(struct cg *g, struct init_elem *e, struct piece *p)
{
    struct node *x = e->expr;
    const struct type *t = e->type;

    memset(p, 0, sizeof *p);
    p->off = e->offset;
    if (t->kind == TY_BOOL && !is_folded(x)) {
        /* C17 6.3.1.2: an object or function address is non-null; a numeric
         * address is null only at zero. Convert before packing any bit-field. */
        struct ir_sym *sym = NULL;
        int64_t addend = 0;

        if (addr_const(g, x, &sym, &addend) < 0)
            return -1;
        p->value = sym != NULL || addend != 0;
        if (e->width == 0) {
            p->kind = PK_INT;
            p->size = cg_size(t);
            return 0;
        }
    }
    if (e->width != 0) {
        if (is_folded(x))
            p->value = (uint64_t)const_i64(x);
        else if (t->kind != TY_BOOL) {
            cg_error(g, x->file, x->line, "internal error: bit-field initializer");
            return -1;
        }
        p->kind = PK_BITS;
        p->bit = e->bit;
        p->width = e->width;
        p->size = (e->bit + e->width + 7) / 8;
        return 0;
    }
    if (t->kind == TY_ARRAY && x->kind == N_STRING) {
        p->kind = PK_STRING;
        p->str = x->str;
        p->unit = (unsigned)string_unit_size(x->str);
        p->size = cg_size(t);
        if (p->size > (x->str->count + 1) * p->unit)
            p->size = (x->str->count + 1) * p->unit;
        return 0;
    }
    if (!is_scalar(t)) {
        cg_error(g, x->file, x->line, "internal error: aggregate static initializer");
        return -1;
    }
    p->size = cg_size(t);
    if (is_folded(x)) {
        /* an integer, or a floating value's bits in its format (sfval.c; a long double
         * is 10 bytes of value and 6 of padding, written as zeros like GCC does) */
        p->kind = PK_INT;
        p->value = (uint64_t)const_i64(x);
        /* a floating value's high bits, or an __int128's high 64 bits (14f) */
        p->value_hi = is_floating(t) || p->size == 16 ? x->ihi : 0;
        return 0;
    }
    if (is_floating(t)) {
        cg_error(g, x->file, x->line, "internal error: floating initializer without a "
                 "value");
        return -1;
    }
    if (addr_const(g, x, &p->sym, &p->addend) < 0)
        return -1;
    if (p->sym == NULL) {
        p->kind = PK_INT;
        p->value = (uint64_t)p->addend;
        return 0;
    }
    if (p->size != 8) {
        cg_error(g, x->file, x->line, "internal error: address constant of size %lu",
                 (unsigned long)p->size);
        return -1;
    }
    p->kind = PK_ADDR;
    return 0;
}

static void sort_pieces(struct piece **a, struct piece **tmp, size_t n)
{
    size_t width, i;

    for (width = 1; width < n; width *= 2) {
        for (i = 0; i < n; i += 2 * width) {
            size_t lo = i, mid = i + width < n ? i + width : n;
            size_t hi = i + 2 * width < n ? i + 2 * width : n, l = lo, r = mid, k = lo;

            while (l < mid && r < hi)
                tmp[k++] = a[r]->off < a[l]->off ? a[r++] : a[l++];
            while (l < mid)
                tmp[k++] = a[l++];
            while (r < hi)
                tmp[k++] = a[r++];
        }
        memcpy(a, tmp, n * sizeof *a);
    }
}

static void put_le(unsigned char *b, uint64_t v, uint64_t n)
{
    uint64_t i;

    for (i = 0; i < n; i++)
        b[i] = (unsigned char)(v >> (8 * i));
}

static struct ir_item *new_item(struct cg *g, struct ir_item ***tail, int kind)
{
    struct ir_item *it = ir_alloc(g, sizeof *it);

    if (it == NULL)
        return NULL;
    it->kind = (unsigned char)kind;
    **tail = it;
    *tail = &it->next;
    return it;
}

/* One run of overlapping pieces [start, end): bytes and address items. */
static int build_run(struct cg *g, struct piece **run, size_t n, uint64_t start, uint64_t end,
                     struct ir_item ***tail, const char *file, unsigned line)
{
    uint64_t len = end - start, j;
    unsigned char *bytes;
    unsigned *owner;
    size_t k, m;
    struct piece **byorder = run;

    if (len > (uint64_t)1 << 31) {
        cg_error(g, file, line, "initializer too large: %lu bytes in one piece",
                 (unsigned long)len);
        return -1;
    }
    bytes = ir_alloc(g, (size_t)len);
    owner = ir_alloc(g, (size_t)len * sizeof *owner);
    if (bytes == NULL || owner == NULL)
        return -1;
    /* the pieces of the run in source order (insertion sort: runs are short unless
     * one subobject is initialized many times) */
    for (k = 1; k < n; k++) {
        struct piece *p = byorder[k];

        for (m = k; m > 0 && byorder[m - 1]->order > p->order; m--)
            byorder[m] = byorder[m - 1];
        byorder[m] = p;
    }
    for (k = 0; k < n; k++) {
        struct piece *p = byorder[k];
        unsigned char *b = bytes + (p->off - start);
        unsigned *o = owner + (p->off - start);

        switch (p->kind) {
        case PK_INT:
            put_le(b, p->value, p->size < 8 ? p->size : 8);
            if (p->size > 8)
                put_le(b + 8, p->value_hi, p->size - 8);
            break;
        case PK_BITS: {
            uint64_t x = 0, mask = (((uint64_t)1 << p->width) - 1) << p->bit;

            for (j = 0; j < p->size; j++)
                x |= (uint64_t)b[j] << (8 * j);
            x = (x & ~mask) | ((p->value << p->bit) & mask);
            put_le(b, x, p->size);
            break;
        }
        case PK_STRING: {
            uint64_t i;

            memset(b, 0, (size_t)p->size);
            for (i = 0; i * p->unit < p->size && i < p->str->count; i++)
                put_le(b + i * p->unit, p->str->units[i], p->unit);
            break;
        }
        default: /* PK_ADDR */
            memset(b, 0, 8);
            for (j = 0; j < 8; j++)
                o[j] = (unsigned)k + 1;
            continue;
        }
        for (j = 0; j < p->size; j++)
            o[j] = 0;
    }
    j = 0;
    while (j < len) {
        struct ir_item *it;
        uint64_t s = j;

        if (owner[j] != 0) {
            struct piece *p = byorder[owner[j] - 1];

            if (j + 8 > len || p->off - start != j) {
                cg_unsupported(g, file, line, "an initializer that overwrites part of an "
                               "address constant");
                return -1;
            }
            for (m = 0; m < 8; m++) {
                if (owner[j + m] != owner[j]) {
                    cg_unsupported(g, file, line, "an initializer that overwrites part of "
                                   "an address constant");
                    return -1;
                }
            }
            it = new_item(g, tail, DI_ADDR);
            if (it == NULL)
                return -1;
            it->size = 8;
            it->sym = p->sym;
            it->addend = p->addend;
            j += 8;
            continue;
        }
        while (j < len && owner[j] == 0)
            j++;
        it = new_item(g, tail, DI_BYTES);
        if (it == NULL)
            return -1;
        it->size = j - s;
        it->bytes = bytes + s;
    }
    return 0;
}

static uint64_t data_align(const struct decl *d, const struct type *t, uint64_t min_align)
{
    uint64_t a = cg_object_align(d, t);

    if (a < min_align)
        a = min_align;
    return a;
}

/* The data object of d (type t, the entity's type), named sym. */
struct ir_data *data_object(struct cg *g, struct decl *d, struct ir_sym *sym,
                            const struct type *t, int global, uint64_t min_align)
{
    struct ir_data *data = ir_alloc(g, sizeof *data);
    struct init_elem *e;
    struct piece *pieces, **order, **tmp;
    size_t n = 0, k;
    struct ir_item **tail;
    uint64_t at = 0;
    int nonzero = 0, is_const;

    if (data == NULL)
        return NULL;
    data->sym = sym;
    data->global = (unsigned char)global;
    data->size = cg_size(t);
    data->align = data_align(d, t, min_align);
    is_const = (object_quals(t) & Q_CONST) != 0 && (object_quals(t) & Q_VOLATILE) == 0;
    tail = &data->items;
    for (e = d->elems; e != NULL; e = e->next)
        n++;
    if (n != 0) {
        pieces = ir_alloc(g, n * sizeof *pieces);
        order = ir_alloc(g, n * sizeof *order);
        tmp = ir_alloc(g, n * sizeof *tmp);
        if (pieces == NULL || order == NULL || tmp == NULL)
            return NULL;
        for (e = d->elems, k = 0; e != NULL; e = e->next, k++) {
            if (e->expr == NULL) {
                /* a zero-fill element occurs only in automatic objects (README §7) */
                cg_error(g, d->file, d->line, "internal error: zero-fill element in a "
                         "static object");
                return NULL;
            }
            if (make_piece(g, e, &pieces[k]) < 0)
                return NULL;
            pieces[k].order = (unsigned)k;
            order[k] = &pieces[k];
        }
        sort_pieces(order, tmp, n);
        k = 0;
        while (k < n) {
            uint64_t start = order[k]->off, end = start + order[k]->size;
            size_t first = k;

            for (k++; k < n && order[k]->off < end; k++) {
                if (order[k]->off + order[k]->size > end)
                    end = order[k]->off + order[k]->size;
            }
            if (start > at) {
                struct ir_item *z = new_item(g, &tail, DI_ZERO);

                if (z == NULL)
                    return NULL;
                z->size = start - at;
            }
            if (build_run(g, order + first, k - first, start, end, &tail, d->file,
                          d->line) < 0)
                return NULL;
            at = end;
        }
    }
    if (data->size > at) {
        struct ir_item *z = new_item(g, &tail, DI_ZERO);

        if (z == NULL)
            return NULL;
        z->size = data->size - at;
    }
    {
        const struct ir_item *it;

        for (it = data->items; it != NULL && !nonzero; it = it->next) {
            if (it->kind == DI_ADDR)
                nonzero = 1;
            else if (it->kind == DI_BYTES) {
                uint64_t j;

                for (j = 0; j < it->size; j++) {
                    if (it->bytes[j] != 0) {
                        nonzero = 1;
                        break;
                    }
                }
            }
        }
    }
    if (sym->is_tls)
        data->section = nonzero ? SEC_TDATA : SEC_TBSS;
    else
        data->section = is_const ? SEC_RODATA : nonzero ? SEC_DATA : SEC_BSS;
    if (data->section == SEC_BSS || data->section == SEC_TBSS)
        data->items = NULL;
    return data;
}

/* A string literal's object of `size` bytes (its units, then zeros, cut at size), in
 * .rodata; written after the current function or object. */
struct ir_sym *data_string(struct cg *g, const struct node *str, uint64_t size)
{
    struct ir_sym *sym = ir_gen_sym(g, "str", 0);
    struct ir_data *data;
    struct ir_item *it;
    unsigned char *bytes;
    unsigned unit;
    uint64_t i, n;

    if (sym == NULL || str->str == NULL)
        return NULL;
    data = ir_alloc(g, sizeof *data);
    it = ir_alloc(g, sizeof *it);
    if (data == NULL || it == NULL)
        return NULL;
    unit = (unsigned)string_unit_size(str->str);
    if (size == 0)
        size = unit;
    if (size > (uint64_t)1 << 31) {
        cg_error(g, str->file, str->line, "string literal too large");
        return NULL;
    }
    bytes = ir_alloc(g, (size_t)size);
    if (bytes == NULL)
        return NULL;
    n = str->str->count;
    for (i = 0; i < n && (i + 1) * unit <= size; i++)
        put_le(bytes + i * unit, str->str->units[i], unit);
    data->sym = sym;
    data->section = SEC_RODATA;
    data->size = size;
    data->align = unit;
    data->items = it;
    it->kind = DI_BYTES;
    it->size = size;
    it->bytes = bytes;
    cg_pending(g, data);
    return sym;
}
