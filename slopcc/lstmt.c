/*
 * Lowering statements (ir.h): blocks, selection and iteration statements, jumps,
 * labels, `switch` dispatch, and block-scope declarations with their initializers.
 *
 * `switch` lowers its body first, collecting the case labels, then its dispatch: the
 * case values sorted, then a binary search of `brcmp` instructions (a run of at most
 * four values compared one by one), so a switch of n cases costs O(log n) comparisons
 * and its lowering O(n log n), however sparse the values. Named labels are found
 * through their identifiers: lower_function() points `ident->label` at the function's
 * own N_LABEL nodes again first (the analysis left the last function's there).
 *
 * Recursion follows the statement nesting, which the parser bounds (CC_MAX_NEST).
 */

#include <string.h>

#include "ir.h"

struct sw_case_ir {
    uint64_t value;          /* in the promoted type (zero- or sign-extended to 64 bits) */
    uint64_t hi;             /* the high 64 bits of an __int128 value (0 otherwise) */
    struct ir_block *block;
};

struct sw_lower {
    struct sw_lower *outer;
    unsigned v;              /* the controlling value */
    int type;                /* its IR type */
    int is_signed;
    struct sw_case_ir *cases;
    size_t n, cap;
    struct ir_block *dflt;
};

/* a < b in the controlling type: on all 128 bits for __int128 (the high halves compared
 * signed or not, then the low halves unsigned) */
static int case_less(const struct sw_lower *sw, const struct sw_case_ir *a,
                     const struct sw_case_ir *b)
{
    if (sw->type == IT_I128 && a->hi != b->hi)
        return sw->is_signed ? (int64_t)a->hi < (int64_t)b->hi : a->hi < b->hi;
    if (sw->type == IT_I128)
        return a->value < b->value;
    return sw->is_signed ? (int64_t)a->value < (int64_t)b->value : a->value < b->value;
}

static void sort_cases(struct cg *g, struct sw_lower *sw)
{
    size_t n = sw->n, width, i;
    struct sw_case_ir *a = sw->cases, *tmp;

    if (n < 2)
        return;
    tmp = ir_alloc(g, n * sizeof *tmp);
    if (tmp == NULL)
        return;
    for (width = 1; width < n; width *= 2) {
        for (i = 0; i < n; i += 2 * width) {
            size_t lo = i, mid = i + width < n ? i + width : n;
            size_t hi = i + 2 * width < n ? i + 2 * width : n, l = lo, r = mid, k = lo;

            while (l < mid && r < hi)
                tmp[k++] = case_less(sw, &a[r], &a[l]) ? a[r++] : a[l++];
            while (l < mid)
                tmp[k++] = a[l++];
            while (r < hi)
                tmp[k++] = a[r++];
        }
        memcpy(a, tmp, n * sizeof *a);
    }
}

static void add_case(struct cg *g, struct sw_lower *sw, uint64_t value, uint64_t hi,
                     struct ir_block *b)
{
    if (sw->n == sw->cap) {
        size_t cap = sw->cap == 0 ? 16 : sw->cap * 2;
        struct sw_case_ir *n = ir_alloc(g, cap * sizeof *n);

        if (n == NULL)
            return;
        if (sw->n != 0)
            memcpy(n, sw->cases, sw->n * sizeof *n);
        sw->cases = n;
        sw->cap = cap;
    }
    sw->cases[sw->n].value = value;
    sw->cases[sw->n].hi = hi;
    sw->cases[sw->n].block = b;
    sw->n++;
}

static unsigned case_const(struct cg *g, const struct sw_lower *sw,
                           const struct sw_case_ir *c)
{
    if (sw->type == IT_I128)
        return l128_const(g, c->value, c->hi);
    return ir_const(g, sw->type, (int64_t)c->value);
}

/* Dispatch for the sorted cases [lo, hi), the rest going to `other`. The depth of the
 * recursion is log2 of the number of cases. */
static void dispatch(struct cg *g, struct sw_lower *sw, size_t lo, size_t hi,
                     struct ir_block *other)
{
    if (g->failed)
        return;
    if (hi - lo <= 4) {
        size_t k;

        for (k = lo; k < hi; k++) {
            struct ir_block *next = k + 1 < hi ? ir_block(g) : other;

            ir_brcmp(g, CC_EQ, sw->v, case_const(g, sw, &sw->cases[k]),
                     sw->cases[k].block, next);
            if (k + 1 < hi)
                ir_place(g, next);
        }
        if (lo == hi)
            ir_jmp(g, other);
        return;
    }
    {
        size_t mid = lo + (hi - lo) / 2;
        struct ir_block *left = ir_block(g), *right = ir_block(g);

        ir_brcmp(g, sw->is_signed ? CC_LT : CC_ULT, sw->v,
                 case_const(g, sw, &sw->cases[mid]), left, right);
        ir_place(g, left);
        dispatch(g, sw, lo, mid, other);
        ir_place(g, right);
        dispatch(g, sw, mid, hi, other);
    }
}

static void switch_stmt(struct cg *g, struct node *n)
{
    struct sw_lower sw;
    struct ir_block *disp = ir_block(g), *end = ir_block(g), *brk = g->brk;
    struct type *t = n->a->ety;

    memset(&sw, 0, sizeof sw);
    sw.v = lower_rvalue(g, n->a);
    if (sw.v == 0)
        return;
    sw.type = ir_type_of(g, sw.v);
    sw.is_signed = is_signed_kind(int_kind(t));
    sw.outer = g->sw;
    ir_jmp(g, disp);
    g->sw = &sw;
    g->brk = end;
    lower_stmt(g, n->b);
    g->sw = sw.outer;
    g->brk = brk;
    ir_jmp(g, end);
    ir_place(g, disp);
    sort_cases(g, &sw);
    dispatch(g, &sw, 0, sw.n, sw.dflt != NULL ? sw.dflt : end);
    ir_place(g, end);
}

/* The block of named label n (an N_LABEL) in the function being lowered. */
static struct ir_block *label_block(struct cg *g, struct node *n)
{
    if (n == NULL) {
        cg_error(g, g->lfile, g->lline, "internal error: undefined label");
        return NULL;
    }
    if (n->cg_gen != g->gen || n->cg == NULL) {
        n->cg = ir_block(g);
        n->cg_gen = g->gen;
    }
    return n->cg;
}

/* A run of labels (the first holds the statement, the others follow in its d chain). */
static void labels(struct cg *g, struct node *n)
{
    struct node *l;

    for (l = n; l != NULL && !g->failed; l = l->d) {
        struct ir_block *b;

        if (l->kind == N_LABEL) {
            b = label_block(g, l);
        } else {
            b = ir_block(g);
            if (g->sw == NULL) {
                cg_error(g, l->file, l->line, "internal error: case outside switch");
                return;
            }
            if (l->kind == N_CASE) {
                /* the label's value, already converted to the promoted controlling
                 * type by the analysis (sstmt.c), on all 128 bits for __int128 */
                uint64_t v = node_value(l->a).lo, hi = node_value(l->a).hi;

                if (g->sw->type == IT_I32)
                    v = g->sw->is_signed ? (uint64_t)(int64_t)(int32_t)(uint32_t)v
                                         : (uint64_t)(uint32_t)v;
                if (g->sw->type != IT_I128)
                    hi = 0;
                add_case(g, g->sw, v, hi, b);
            } else {
                g->sw->dflt = b;
            }
        }
        ir_place(g, b);
    }
    lower_stmt(g, n->b);
}

static void if_stmt(struct cg *g, struct node *n)
{
    struct ir_block *end = ir_block(g);
    struct node *arm;

    for (arm = n; arm != NULL && !g->failed; arm = arm == n ? n->d : arm->next) {
        struct ir_block *t = ir_block(g), *f = ir_block(g);

        lower_cond(g, arm->a, t, f);
        ir_place(g, t);
        lower_stmt(g, arm->b);
        ir_jmp(g, end);
        ir_place(g, f);
    }
    lower_stmt(g, n->c);
    ir_place(g, end);
}

static void loop(struct cg *g, struct node *body, struct ir_block *brk, struct ir_block *cont)
{
    struct ir_block *ob = g->brk, *oc = g->cont;

    g->brk = brk;
    g->cont = cont;
    lower_stmt(g, body);
    g->brk = ob;
    g->cont = oc;
}

static void for_stmt(struct cg *g, struct node *n)
{
    struct ir_block *cond = ir_block(g), *body = ir_block(g), *step = ir_block(g);
    struct ir_block *end = ir_block(g);

    if (n->a != NULL) {
        if (n->a->kind == N_EXPR)
            lower_effect(g, n->a->a);
        else
            lower_stmt(g, n->a); /* N_DECL, or N_STATIC_ASSERT (no code) */
    }
    ir_place(g, cond);
    if (n->b != NULL)
        lower_cond(g, n->b, body, end);
    ir_place(g, body);
    loop(g, n->d, end, step);
    ir_place(g, step);
    if (n->c != NULL)
        lower_effect(g, n->c);
    ir_jmp(g, cond);
    ir_place(g, end);
}

/*
 * `return` of a structure or union (System V ABI 3.2.3): in memory, it is copied to the
 * address the caller passed (kept in g->sret_slot), which is returned in %rax; in
 * registers or %st0, it is copied to a frame slot padded to whole eightbytes, from
 * which the back end loads the registers.
 */
static void ret_aggregate(struct cg *g, struct node *e)
{
    const struct ir_agg *a = &g->ret_agg;
    unsigned src = lower_struct_value(g, e);
    struct ir_mem m;
    struct ir_ins *i;

    if (src == 0 || g->failed)
        return;
    m.sym = NULL;
    m.off = 0;
    if (a->ret_memory) {
        unsigned dst;

        m.base = MB_FRAME;
        m.v = g->sret_slot;
        dst = ir_load(g, IT_I64, &m, 8, 0, 0);
        mem_of_vreg(&m, dst);
        lower_copy_vol(g, &m, src, a->size, lower_is_volatile(e->ety));
        ir_located(g, e->file, e->line);
        i = ir_ins(g, IR_RET, IT_I64);
        if (i != NULL)
            i->a = dst;
        return;
    }
    m.base = MB_FRAME;
    m.v = ir_slot(g, abi_padded(a), 16, NULL);
    if (m.v == 0)
        return;
    lower_copy_vol(g, &m, src, a->size, lower_is_volatile(e->ety));
    i = ir_ins(g, IR_RET, IT_NONE);
    if (i != NULL) {
        i->agg = a;
        i->mem = m;
    }
}

static void ret_stmt(struct cg *g, struct node *n)
{
    unsigned v = 0;
    struct ir_ins *i;

    if (n->a != NULL && is_struct_union(g->ret)) {
        ret_aggregate(g, n->a);
        return;
    }
    if (n->a != NULL) {
        if (is_void(g->ret)) {
            lower_effect(g, n->a);
        } else {
            v = lower_rvalue(g, n->a);
            if (v == 0)
                return;
        }
    }
    ir_located(g, n->file, n->line);
    i = ir_ins(g, IR_RET, v != 0 ? ir_type_of(g, v) : IT_NONE);
    if (i != NULL)
        i->a = v;
}

void lower_stmt(struct cg *g, struct node *n)
{
    struct node *i;
    struct decl *d;

    if (n == NULL || g->failed)
        return;
    ir_located(g, n->file, n->line);
    switch (n->kind) {
    case N_BLOCK:
        if (n->decl != NULL)
            lower_local_decl(g, n->decl); /* __func__ */
        for (i = n->a; i != NULL && !g->failed; i = i->next)
            lower_stmt(g, i);
        return;
    case N_DECL:
        for (d = n->decl; d != NULL && !g->failed; d = d->next)
            lower_local_decl(g, d);
        return;
    case N_TAGDEF: case N_STATIC_ASSERT: case N_NULL:
        return;
    case N_EXPR:
        lower_effect(g, n->a);
        return;
    case N_IF:
        if_stmt(g, n);
        return;
    case N_SWITCH:
        switch_stmt(g, n);
        return;
    case N_WHILE: {
        struct ir_block *cond = ir_block(g), *body = ir_block(g), *end = ir_block(g);

        ir_place(g, cond);
        lower_cond(g, n->a, body, end);
        ir_place(g, body);
        loop(g, n->b, end, cond);
        ir_jmp(g, cond);
        ir_place(g, end);
        return;
    }
    case N_DO: {
        struct ir_block *body = ir_block(g), *cond = ir_block(g), *end = ir_block(g);

        ir_place(g, body);
        loop(g, n->b, end, cond);
        ir_place(g, cond);
        lower_cond(g, n->a, body, end);
        ir_place(g, end);
        return;
    }
    case N_FOR:
        for_stmt(g, n);
        return;
    case N_CASE: case N_DEFAULT: case N_LABEL:
        labels(g, n);
        return;
    case N_GOTO:
        ir_jmp(g, label_block(g, n->name->label_fn == g->fdecl ? n->name->label : NULL));
        return;
    case N_BREAK: case N_CONTINUE: {
        struct ir_block *to = n->kind == N_BREAK ? g->brk : g->cont;

        if (to == NULL) {
            cg_error(g, n->file, n->line, "internal error: break or continue outside "
                     "its statement");
            return;
        }
        ir_jmp(g, to);
        return;
    }
    case N_RETURN:
        ret_stmt(g, n);
        return;
    case N_ASM:
        lower_asm(g, n);
        return;
    default:
        cg_error(g, n->file, n->line, "internal error: unknown statement");
        return;
    }
}

/* ------------------------------------------------------------ declarations */

/* The elements of an automatic object's analysed initializer, stored into the object
 * at obj (zeroed first unless it is a scalar: C17 6.7.9p21 zeroes what the list does
 * not name; the analysis leaves no overridden element, 6.7.9p19, and a later element
 * may only overwrite part of an earlier struct or union value or zero-fill element, so
 * applying them in order gives the object). */
void lower_auto_init(struct cg *g, const struct ir_mem *obj, struct decl *d,
                     const struct type *t)
{
    struct init_elem *e = d->elems;

    if (e == NULL && d->init == NULL)
        return;
    if (!(is_scalar(t) && e != NULL && e->next == NULL && e->offset == 0 && e->width == 0))
        lower_zero(g, obj, cg_size(t));
    for (; e != NULL && !g->failed; e = e->next) {
        struct ir_mem m = *obj;
        struct node *x = e->expr;

        if (e->offset > (uint64_t)INT64_MAX) {
            cg_error(g, d->file, d->line, "internal error: initializer offset");
            return;
        }
        lower_mem_offset(g, &m, (int64_t)e->offset);
        if (x == NULL) {
            /* a zero-fill element: its subobject, part of an earlier struct or union
             * value, is zeroed before the elements inside it (README §7, D-113) */
            if (e->width != 0) {
                cg_error(g, d->file, d->line, "internal error: zero-fill bit-field");
                return;
            }
            lower_zero(g, &m, cg_size(e->type));
            continue;
        }
        ir_located(g, x->file, x->line);
        if (e->width != 0) {
            int sign = e->type->kind != TY_BOOL && is_signed_kind(int_kind(e->type));
            unsigned v = chk_field_value(g, x, e->type, e->width); /* 14k: the width test */

            (void)bitfield_store(g, &m, e->bit, e->width, sign, v,
                                 (e->type->quals & Q_VOLATILE) != 0);
        } else if (e->type->kind == TY_ARRAY && x->kind == N_STRING) {
            uint64_t size = cg_size(e->type), unit = (uint64_t)string_unit_size(x->str);
            uint64_t len = (x->str->count + 1) * unit;
            struct ir_sym *s;

            if (len > size)
                len = size;
            if (len != 0 && (s = data_string(g, x, len)) != NULL) {
                struct ir_mem sm;

                sm.base = MB_SYMBOL;
                sm.sym = s;
                sm.v = 0;
                sm.off = 0;
                lower_copy_vol(g, &m, ir_addr(g, &sm), len, lower_is_volatile(e->type));
            }
        } else if (is_struct_union(e->type)) {
            unsigned src = lower_struct_value(g, x);

            lower_copy_vol(g, &m, src, cg_size(e->type),
                           lower_is_volatile(e->type) || lower_is_volatile(x->ety));
        } else {
            unsigned v = lower_rvalue(g, x);
            struct type plain = *e->type;
            struct lval lv;

            /* initializing an atomic object is no atomic store: no other thread can
             * know the new object yet (C17 5.1.2.4, 7.17.2.1p2) */
            plain.quals &= ~Q_ATOMIC;
            lv.mem = m;
            lv.type = &plain;
            lv.field = NULL;
            (void)lower_store(g, &lv, v);
        }
    }
}

/* A block-scope declaration: an automatic object gets a frame slot (and is initialized
 * here, each time execution reaches it), a static one its data, written after the
 * function; `extern` declarations, functions and typedefs need nothing. */
void lower_local_decl(struct cg *g, struct decl *d)
{
    struct type *t;
    uint64_t align;

    if (d->kind != D_VAR || d->storage == SC_EXTERN || d->linkage != L_NONE)
        return;
    t = d->type;
    if (d->duration == SD_STATIC || d->duration == SD_THREAD) {
        /* __func__ (C17 6.4.2.2) is written only if it is used (cg_decl_sym) */
        if (!d->implicit)
            (void)cg_block_static(g, d);
        return;
    }
    if (cg_auto_object(g, d, t, d->file, d->line) < 0)
        return;
    align = cg_object_align(d, t);
    d->cg_slot = ir_slot(g, cg_size(t), align, d->name != NULL ? d->name->name : NULL);
    d->cg_gen = g->gen;
    if (d->cg_slot == 0)
        return;
    if (d->init != NULL) {
        struct ir_mem m;

        m.base = MB_FRAME;
        m.v = d->cg_slot;
        m.sym = NULL;
        m.off = 0;
        ir_located(g, d->file, d->line);
        lower_auto_init(g, &m, d, t);
    }
}
