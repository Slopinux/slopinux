/*
 * The __builtin_* calls other than the floating ones (14f, docs/slopcc/README.md §14):
 *
 *   __builtin_va_start, va_arg, va_copy, va_end   the System V va_list (ABI 3.5.7): a
 *       struct of gp_offset (0), fp_offset (4), overflow_arg_area (8) and
 *       reg_save_area (16); va_start is IR_VASTART (the back end knows how many
 *       registers the named parameters took), va_arg reads the register save area or
 *       the overflow area as the type's class says, va_copy copies the 24 bytes,
 *       va_end does nothing;
 *   __builtin_clz, clzl, clzll, ctz, ctzl, ctzll   IR_CLZ, IR_CTZ (`bsr`, `bsf`); the
 *       result for 0 is undefined (GCC's documentation), as the instructions leave it;
 *   __builtin_bswap16, 32, 64                       IR_BSWAP (`bswap`; 16 bits: the
 *       32-bit swap shifted right by 16);
 *   __builtin_add_overflow, sub, mul                the exact result in 128 bits, its
 *       range checked against the type the third argument points to, its value modulo
 *       2^N stored there (GCC's documentation);
 *   __builtin_memcpy                                IR_COPYN (`rep movsb`), no call;
 *   __builtin_unreachable                           nothing (reaching it is undefined;
 *       14k is to trap there).
 */

#include <stdio.h>

#include "ir.h"

static int signed_type(const struct type *t)
{
    return is_integer(t) && t->kind != TY_BOOL && is_signed_kind(int_kind(t));
}

static unsigned k64(struct cg *g, int64_t v)
{
    return ir_const(g, IT_I64, v);
}

static void at(struct ir_mem *m, unsigned addr, int64_t off)
{
    mem_of_vreg(m, addr);
    m->off = off;
}

/* --------------------------------------------------------------- va_arg */

/*
 * The overflow area's next argument of `size` bytes aligned to `align` (8 or 16): its
 * address; overflow_arg_area moves past it, rounded up to eightbytes.
 */
static unsigned va_overflow(struct cg *g, unsigned ap, uint64_t size, uint64_t align)
{
    struct ir_mem m;
    unsigned ov;

    at(&m, ap, 8);
    ov = ir_load(g, IT_I64, &m, 8, 0, 0);
    if (align > 8)
        ov = ir_binop(g, IR_AND, IT_I64, ir_binop(g, IR_ADD, IT_I64, ov, k64(g, 15)),
                      k64(g, -16));
    ir_store(g, &m, ir_binop(g, IR_ADD, IT_I64, ov, k64(g, (int64_t)((size + 7) & ~7u))), 8,
             0);
    return ov;
}

/*
 * The address of the next variable argument of type t (C17 7.16.1.1) from the va_list
 * at the address ap (System V ABI 3.5.7 "va_arg"): in the register save area when the
 * registers its class needs are left (the integer ones up to gp_offset 48, the vector
 * ones up to fp_offset 176), else in the overflow area. An aggregate in registers is
 * copied eightbyte by eightbyte from where each register was saved into a frame slot.
 */
static unsigned va_arg_addr(struct cg *g, unsigned ap, const struct type *t,
                            const char *file, unsigned line)
{
    struct ir_agg a;
    unsigned ni = 0, ns = 0, k, r = ir_vreg(g, IT_I64), gp = 0, fp = 0, rsa;
    struct ir_block *regs = ir_block(g), *mem = ir_block(g), *end = ir_block(g);
    struct ir_mem m;
    uint64_t size = cg_size(t), align = type_align(t);

    if (is_struct_union(t)) {
        if (abi_classify(g, t, &a, file, line) < 0)
            return 0;
        if (!a.memory) {
            for (k = 0; k < a.n; k++) {
                ni += a.cls[k] == AC_INT;
                ns += a.cls[k] == AC_SSE;
            }
        }
    } else if (t->kind == TY_FLOAT || t->kind == TY_DOUBLE) {
        ns = 1;
    } else if (t->kind == TY_INT128 || t->kind == TY_UINT128) {
        ni = 2;
    } else if (t->kind != TY_LDOUBLE) {
        ni = 1;
    }
    if (ni + ns == 0) {
        /* in memory: long double, a MEMORY or X87 aggregate (or one of only padding) */
        ir_copy_to(g, r, va_overflow(g, ap, size, align));
        return r;
    }
    if (ni != 0) {
        at(&m, ap, 0);
        gp = ir_load(g, IT_I32, &m, 4, 0, 0);
        {
            struct ir_block *next = ns != 0 ? ir_block(g) : regs;

            ir_brcmp(g, CC_UGT, gp, ir_const(g, IT_I32, 48 - 8 * (int)ni), mem, next);
            if (ns != 0)
                ir_place(g, next);
        }
    }
    if (ns != 0) {
        at(&m, ap, 4);
        fp = ir_load(g, IT_I32, &m, 4, 0, 0);
        ir_brcmp(g, CC_UGT, fp, ir_const(g, IT_I32, 176 - 16 * (int)ns), mem, regs);
    }
    ir_place(g, regs);
    at(&m, ap, 16);
    rsa = ir_load(g, IT_I64, &m, 8, 0, 0);
    if (!is_struct_union(t)) {
        unsigned off = ni != 0 ? gp : fp;

        ir_copy_to(g, r, ir_binop(g, IR_ADD, IT_I64, rsa, ir_ext(g, IT_I64, off, 4, 0)));
        at(&m, ap, ni != 0 ? 0 : 4);
        ir_store(g, &m, ir_binop(g, IR_ADD, IT_I32, off, ir_const(g, IT_I32, ni != 0 ? 8 * (int)ni
                                                                                  : 16)), 4, 0);
    } else {
        struct ir_mem tmp;
        unsigned slot = ir_slot(g, abi_padded(&a), 16, NULL);

        if (slot == 0)
            return 0;
        tmp.base = MB_FRAME;
        tmp.v = slot;
        tmp.sym = NULL;
        tmp.off = 0;
        for (k = 0; k < a.n; k++) {
            unsigned *off = a.cls[k] == AC_INT ? &gp : &fp, x;
            struct ir_mem src;

            if (a.cls[k] == AC_NONE)
                continue;
            at(&src, ir_binop(g, IR_ADD, IT_I64, rsa, ir_ext(g, IT_I64, *off, 4, 0)), 0);
            x = ir_load(g, IT_I64, &src, 8, 0, 0);
            tmp.off = 8 * (int64_t)k;
            ir_store(g, &tmp, x, 8, 0);
            *off = ir_binop(g, IR_ADD, IT_I32, *off, ir_const(g, IT_I32,
                                                               a.cls[k] == AC_INT ? 8 : 16));
        }
        tmp.off = 0;
        if (ni != 0) {
            at(&m, ap, 0);
            ir_store(g, &m, gp, 4, 0);
        }
        if (ns != 0) {
            at(&m, ap, 4);
            ir_store(g, &m, fp, 4, 0);
        }
        ir_copy_to(g, r, ir_addr(g, &tmp));
    }
    ir_jmp(g, end);
    ir_place(g, mem);
    ir_copy_to(g, r, va_overflow(g, ap, size, align > 8 ? 16 : 8));
    ir_place(g, end);
    return r;
}

/* va_arg of a structure or union: the address of its copy (lower_struct_value). */
unsigned lower_va_arg(struct cg *g, struct node *e)
{
    unsigned ap;

    if (e->builtin != B_VA_ARG) {
        cg_error(g, e->file, e->line, "internal error: structure value of a builtin");
        return 0;
    }
    ap = lower_rvalue(g, e->a);
    if (ap == 0 || g->failed)
        return 0;
    return va_arg_addr(g, ap, e->ety, e->file, e->line);
}

static unsigned va_arg_value(struct cg *g, struct node *e)
{
    unsigned ap = lower_rvalue(g, e->a), addr;
    struct lval lv;

    if (ap == 0 || g->failed)
        return 0;
    addr = va_arg_addr(g, ap, e->ety, e->file, e->line);
    if (addr == 0)
        return 0;
    mem_of_vreg(&lv.mem, addr);
    lv.type = e->ety;
    lv.field = NULL;
    return lower_load(g, &lv);
}

/* ------------------------------------------------------------- overflow */

/*
 * __builtin_{add,sub,mul}_overflow(x, y, r): the mathematically exact x OP y, stored
 * modulo 2^N into *r (N the width of r's type), and 1 if it does not fit that type.
 * The exact value is formed as a sign and a magnitude below 2^128: for + and - the
 * 128-bit sum of the 64-bit operands (exact), for * the full product of the operands'
 * magnitudes (IR_UMULW). Operands and results of 128 bits are refused (no Slopinux
 * source uses them; D-144).
 */
static unsigned overflow_builtin(struct cg *g, struct node *e)
{
    struct node *x = e->a, *y = x->next, *rp = y->next;
    const struct type *tx = x->ety, *ty = y->ety, *tr = rp->ety->base;
    unsigned vx, vy, vp, neg, mag, lim_pos, lim_neg, fits, val;
    uint64_t w = cg_size(tr) * 8;
    int sr = signed_type(tr);
    struct lval lv;

    if (cg_size(tx) > 8 || cg_size(ty) > 8 || w > 64) {
        cg_unsupported(g, e->file, e->line, "__builtin_add_overflow, sub and mul with "
                       "__int128 operands or results (no Slopinux source uses them)");
        return 0;
    }
    vx = lower_rvalue(g, x);
    vy = lower_rvalue(g, y);
    vp = lower_rvalue(g, rp);
    if (vx == 0 || vy == 0 || vp == 0 || g->failed)
        return 0;
    if (e->builtin == B_MUL_OVERFLOW) {
        unsigned X = l128_from(g, vx, signed_type(tx)), Y = l128_from(g, vy, signed_type(ty));
        unsigned zero = l128_const(g, 0, 0);
        unsigned nx = ir_setcc(g, CC_LT, X, zero), ny = ir_setcc(g, CC_LT, Y, zero);
        struct ir_block *b1 = ir_block(g), *b2 = ir_block(g), *e1 = ir_block(g);
        struct ir_block *e2 = ir_block(g);
        unsigned mx = ir_vreg(g, IT_I128), my = ir_vreg(g, IT_I128);

        ir_copy_to(g, mx, X);
        ir_br(g, nx, b1, e1);
        ir_place(g, b1);
        ir_copy_to(g, mx, ir_unop(g, IR_NEG, IT_I128, X));
        ir_place(g, e1);
        ir_copy_to(g, my, Y);
        ir_br(g, ny, b2, e2);
        ir_place(g, b2);
        ir_copy_to(g, my, ir_unop(g, IR_NEG, IT_I128, Y));
        ir_place(g, e2);
        mag = ir_binop(g, IR_UMULW, IT_I128, l128_lo(g, mx), l128_lo(g, my));
        neg = ir_binop(g, IR_AND, IT_I32, ir_binop(g, IR_XOR, IT_I32, nx, ny),
                       ir_setcc(g, CC_NE, mag, zero));
    } else {
        unsigned X = l128_from(g, vx, signed_type(tx)), Y = l128_from(g, vy, signed_type(ty));
        unsigned v = ir_binop(g, e->builtin == B_ADD_OVERFLOW ? IR_ADD : IR_SUB, IT_I128, X, Y);
        struct ir_block *b = ir_block(g), *end = ir_block(g);

        neg = ir_setcc(g, CC_LT, v, l128_const(g, 0, 0));
        mag = ir_vreg(g, IT_I128);
        ir_copy_to(g, mag, v);
        ir_br(g, neg, b, end);
        ir_place(g, b);
        ir_copy_to(g, mag, ir_unop(g, IR_NEG, IT_I128, v));
        ir_place(g, end);
    }
    /* the largest magnitude that fits, for a positive and for a negative result */
    if (sr) {
        lim_pos = l128_const(g, ((uint64_t)1 << (w - 1)) - 1, 0);
        lim_neg = l128_const(g, (uint64_t)1 << (w - 1), 0);
    } else {
        lim_pos = l128_const(g, w == 64 ? ~(uint64_t)0 : ((uint64_t)1 << w) - 1, 0);
        lim_neg = l128_const(g, 0, 0);
    }
    fits = ir_binop(g, IR_OR, IT_I32,
                    ir_binop(g, IR_AND, IT_I32, neg, ir_setcc(g, CC_ULE, mag, lim_neg)),
                    ir_binop(g, IR_AND, IT_I32, ir_binop(g, IR_XOR, IT_I32, neg,
                                                         ir_const(g, IT_I32, 1)),
                             ir_setcc(g, CC_ULE, mag, lim_pos)));
    /* the value modulo 2^64, then converted (modulo 2^N) to r's type */
    {
        struct ir_block *b = ir_block(g), *end = ir_block(g);
        unsigned m = ir_vreg(g, IT_I64);

        ir_copy_to(g, m, l128_lo(g, mag));
        ir_br(g, neg, b, end);
        ir_place(g, b);
        ir_copy_to(g, m, ir_unop(g, IR_NEG, IT_I64, l128_lo(g, mag)));
        ir_place(g, end);
        val = lower_convert(g, m, g->s->basic[TY_ULONG], tr);
    }
    mem_of_vreg(&lv.mem, vp);
    lv.type = rp->ety->base;
    lv.field = NULL;
    (void)lower_store(g, &lv, val);
    return ir_binop(g, IR_XOR, IT_I32, fits, ir_const(g, IT_I32, 1));
}

/* ------------------------------------------------------------- the rest */

unsigned lower_builtin(struct cg *g, struct node *e)
{
    unsigned v, w;
    struct ir_ins *i;
    struct ir_mem m;

    switch (e->builtin) {
    case B_VA_START:
        v = lower_rvalue(g, e->a);
        if (v == 0 || g->failed)
            return 0;
        i = ir_ins(g, IR_VASTART, IT_NONE);
        if (i != NULL)
            i->a = v;
        return 0;
    case B_VA_END:
        lower_effect(g, e->a);
        return 0;
    case B_VA_COPY:
        v = lower_rvalue(g, e->a);
        w = lower_rvalue(g, e->a->next);
        if (v == 0 || w == 0 || g->failed)
            return 0;
        mem_of_vreg(&m, v);
        lower_copy(g, &m, w, 24);
        return 0;
    case B_VA_ARG:
        return va_arg_value(g, e);
    case B_CLZ: case B_CLZL: case B_CLZLL: case B_CTZ: case B_CTZL: case B_CTZLL:
        v = lower_rvalue(g, e->a);
        if (v == 0 || g->failed)
            return 0;
        return ir_unop(g, e->builtin <= B_CLZLL ? IR_CLZ : IR_CTZ, IT_I32, v);
    case B_BSWAP16:
        v = lower_rvalue(g, e->a);
        if (v == 0 || g->failed)
            return 0;
        v = ir_unop(g, IR_BSWAP, IT_I32, v);
        return ir_binop(g, IR_SHR, IT_I32, v, ir_const(g, IT_I32, 16));
    case B_BSWAP32: case B_BSWAP64:
        v = lower_rvalue(g, e->a);
        if (v == 0 || g->failed)
            return 0;
        return ir_unop(g, IR_BSWAP, ir_type_of(g, v), v);
    case B_ADD_OVERFLOW: case B_SUB_OVERFLOW: case B_MUL_OVERFLOW:
        return overflow_builtin(g, e);
    case B_MEMCPY: {
        unsigned d = lower_rvalue(g, e->a), s = lower_rvalue(g, e->a->next);
        unsigned n = lower_rvalue(g, e->a->next->next);

        if (d == 0 || s == 0 || n == 0 || g->failed)
            return 0;
        if (is_folded(e->a->next->next) && node_value(e->a->next->next).hi == 0 &&
            node_value(e->a->next->next).lo <= IR_SMALL_COPY) {
            /* a small constant size: loads and stores (D-144 choice 15) */
            struct ir_mem m;

            mem_of_vreg(&m, d);
            lower_copy(g, &m, s, node_value(e->a->next->next).lo);
            return d;
        }
        i = ir_ins(g, IR_COPYN, IT_NONE);
        if (i == NULL)
            return 0;
        mem_of_vreg(&i->mem, d);
        i->b = s;
        i->c = n;
        return d;
    }
    case B_UNREACHABLE:
        return 0;
    case B_TRAP: case B_THREAD_POINTER: case B_ATOMIC_LOAD_N: case B_ATOMIC_STORE_N:
    case B_ATOMIC_EXCHANGE_N: case B_ATOMIC_COMPARE_EXCHANGE_N: case B_ATOMIC_ADD_FETCH:
    case B_ATOMIC_SUB_FETCH: {
        char what[80];

        (void)snprintf(what, sizeof what, "%s (sub-item 14f)", builtin_info(e->builtin)->name);
        cg_unsupported(g, e->file, e->line, what);
        return 0;
    }
    default:
        cg_error(g, e->file, e->line, "internal error: builtin %s",
                 builtin_info(e->builtin) != NULL ? builtin_info(e->builtin)->name : "?");
        return 0;
    }
}
