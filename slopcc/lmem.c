/*
 * Lowering lvalues (ir.h): where an object is (a frame slot, a symbol, an address in a
 * vreg, plus an offset), loads and stores of scalars and bit-fields, block copies and
 * zeroing, and the address of a structure or union value that is not an lvalue (the
 * result of `?:`, `,` or `=` of structure type).
 *
 * A bit-field is accessed through the bytes that hold it, from the byte at the
 * member's offset (decl->bit is the first bit in that byte; README §9 "Layout") to the
 * byte of its last bit: 1 to 5 bytes, since a bit-field is at most 32 bits wide (only
 * _Bool, int and unsigned int bit-fields exist, C17 6.7.2.1p5). The bytes are read as
 * one 64-bit value, the field is shifted out with sign or zero extension; a store
 * reads the bytes, replaces the field's bits and writes the same bytes back. No byte
 * outside the bit-field's own bytes is read or written, so a bit-field at the end of a
 * packed object or next to another thread's member is safe.
 */

#include "ir.h"

void mem_of_vreg(struct ir_mem *m, unsigned v)
{
    m->base = MB_REG;
    m->v = v;
    m->sym = NULL;
    m->off = 0;
}

/* Adds off to m's offset; when the result is outside what an instruction can encode
 * (README §10, ir.h), the address is computed into a vreg first. */
void lower_mem_offset(struct cg *g, struct ir_mem *m, int64_t off)
{
    int64_t limit = m->base == MB_SYMBOL ? ((int64_t)1 << 24) : ((int64_t)1 << 31) - 1;
    int64_t sum;

    if (off == 0)
        return;
    if ((off > 0 && m->off <= INT64_MAX - off) || (off < 0 && m->off >= INT64_MIN - off)) {
        sum = m->off + off;
        if (sum < limit && sum > -limit) {
            m->off = sum;
            return;
        }
    }
    {
        unsigned a = ir_addr(g, m);
        unsigned d = ir_binop(g, IR_ADD, IT_I64, a, ir_const(g, IT_I64, off));

        mem_of_vreg(m, d);
    }
}

static int is_volatile_type(const struct type *t)
{
    return t != NULL && (t->quals & Q_VOLATILE) != 0;
}

/* An _Atomic object (D-200): its qualifier is on the lvalue's type, also when the object
 * is read, because the value's type does not have it (C17 6.3.2.1p2). */
static int is_atomic_type(const struct type *t)
{
    return t != NULL && (t->quals & Q_ATOMIC) != 0;
}

/* --------------------------------------------------------------- bit-fields */

/* The 1 to 5 bytes holding bits [bit, bit + width) at m, as an I64 value. */
static unsigned unit_load(struct cg *g, const struct ir_mem *m, unsigned nbytes, int vol)
{
    unsigned lo, hi;
    struct ir_mem m2 = *m;

    switch (nbytes) {
    case 1: case 2: case 4:
        lo = ir_load(g, IT_I32, m, (int)nbytes, 0, vol);
        return ir_ext(g, IT_I64, lo, 4, 0);
    default: /* 3 or 5: a 2- or 4-byte part, then the last byte */
        lo = ir_ext(g, IT_I64, ir_load(g, IT_I32, m, (int)nbytes - 1, 0, vol), 4, 0);
        lower_mem_offset(g, &m2, (int64_t)nbytes - 1);
        hi = ir_ext(g, IT_I64, ir_load(g, IT_I32, &m2, 1, 0, vol), 4, 0);
        hi = ir_binop(g, IR_SHL, IT_I64, hi, ir_const(g, IT_I64, 8 * ((int64_t)nbytes - 1)));
        return ir_binop(g, IR_OR, IT_I64, lo, hi);
    }
}

static void unit_store(struct cg *g, const struct ir_mem *m, unsigned nbytes, unsigned x,
                       int vol)
{
    struct ir_mem m2 = *m;
    unsigned lo = ir_trunc(g, x);

    switch (nbytes) {
    case 1: case 2: case 4:
        ir_store(g, m, lo, (int)nbytes, vol);
        return;
    default:
        ir_store(g, m, lo, (int)nbytes - 1, vol);
        lower_mem_offset(g, &m2, (int64_t)nbytes - 1);
        x = ir_binop(g, IR_SHR, IT_I64, x, ir_const(g, IT_I64, 8 * ((int64_t)nbytes - 1)));
        ir_store(g, &m2, ir_trunc(g, x), 1, vol);
        return;
    }
}

/* The field's value from x (its bits at [bit, bit + width)) as a canonical I32. */
static unsigned field_value(struct cg *g, unsigned x, unsigned bit, unsigned width, int sign)
{
    x = ir_binop(g, IR_SHL, IT_I64, x, ir_const(g, IT_I64, 64 - (int64_t)bit - width));
    x = ir_binop(g, sign ? IR_SAR : IR_SHR, IT_I64, x, ir_const(g, IT_I64, 64 - (int64_t)width));
    return ir_trunc(g, x);
}

static int field_signed(const struct decl *f)
{
    return f->type->kind != TY_BOOL && is_signed_kind(int_kind(f->type));
}

unsigned bitfield_load(struct cg *g, const struct ir_mem *m, unsigned bit, unsigned width,
                       int sign, int vol)
{
    unsigned nbytes = (bit + width + 7) / 8;

    if (width == 0 || nbytes > 5) {
        cg_error(g, g->lfile, g->lline, "internal error: bit-field layout");
        return 0;
    }
    return field_value(g, unit_load(g, m, nbytes, vol), bit, width, sign);
}

/* Stores v (canonical I32 of the field's type) into the field; returns the field's new
 * value (v truncated to the width, C17 6.5.16p3). */
unsigned bitfield_store(struct cg *g, const struct ir_mem *m, unsigned bit, unsigned width,
                        int sign, unsigned v, int vol)
{
    unsigned nbytes = (bit + width + 7) / 8;
    uint64_t mask;
    unsigned x, nv;

    if (v == 0)
        return 0;
    if (width == 0 || nbytes > 5) {
        cg_error(g, g->lfile, g->lline, "internal error: bit-field layout");
        return 0;
    }
    mask = (width >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << width) - 1)) << bit;
    x = unit_load(g, m, nbytes, vol);
    x = ir_binop(g, IR_AND, IT_I64, x, ir_const(g, IT_I64, (int64_t)~mask));
    nv = ir_ext(g, IT_I64, v, 4, 0);
    nv = ir_binop(g, IR_SHL, IT_I64, nv, ir_const(g, IT_I64, bit));
    nv = ir_binop(g, IR_AND, IT_I64, nv, ir_const(g, IT_I64, (int64_t)mask));
    x = ir_binop(g, IR_OR, IT_I64, x, nv);
    unit_store(g, m, nbytes, x, vol);
    return field_value(g, nv, bit, width, sign);
}

/* --------------------------------------------------------------- lvalues */

static int ident_lvalue(struct cg *g, struct node *e, struct lval *lv)
{
    struct decl *d = e->decl;

    if (d == NULL) {
        cg_error(g, e->file, e->line, "internal error: unbound identifier");
        return -1;
    }
    if (d->kind == D_FUNC || d->linkage != L_NONE || d->duration == SD_STATIC ||
        d->duration == SD_THREAD) {
        lv->mem.base = MB_SYMBOL;
        lv->mem.sym = cg_decl_sym(g, d);
        if (lv->mem.sym == NULL) {
            if (!g->failed)
                cg_error(g, e->file, e->line, "internal error: object '%s' has no symbol",
                         d->name != NULL ? d->name->name : "?");
            return -1;
        }
        return 0;
    }
    if ((d->kind == D_VAR || d->kind == D_PARAM) && d->cg_gen == g->gen && d->cg_slot != 0) {
        lv->mem.base = MB_FRAME;
        lv->mem.v = d->cg_slot;
        return 0;
    }
    cg_error(g, e->file, e->line, "internal error: object '%s' has no storage",
             d->name != NULL ? d->name->name : "?");
    return -1;
}

/* An automatic compound literal: a new object initialized where it is evaluated. */
static int compound_lvalue(struct cg *g, struct node *e, struct lval *lv)
{
    struct decl *d = e->decl;
    unsigned slot;

    if (d == NULL) {
        cg_error(g, e->file, e->line, "internal error: compound literal without object");
        return -1;
    }
    if (d->duration == SD_STATIC) {
        lv->mem.base = MB_SYMBOL;
        lv->mem.sym = cg_compound_sym(g, d);
        return lv->mem.sym != NULL ? 0 : -1;
    }
    if (cg_auto_object(g, d, d->type, e->file, e->line) < 0)
        return -1;
    slot = ir_slot(g, cg_size(d->type), cg_object_align(d, d->type), "(compound literal)");
    if (slot == 0)
        return -1;
    lv->mem.base = MB_FRAME;
    lv->mem.v = slot;
    lower_auto_init(g, &lv->mem, d, d->type);
    return g->failed ? -1 : 0;
}

/*
 * An index into an array or through a pointer with the checks (14k, README §16): the
 * index of an array of known size must be in bounds (one past the end too when only
 * the address is taken: addr_only), unless the array is treated as a flexible array
 * member (chk_flexible); an address computed from a pointer must not wrap around; and
 * an element accessed through a pointer (`p[i]`, not `&p[i]`) must be at a non-null,
 * aligned address. The array operand of `a[i]` is located as a component (strictly
 * checked, with no access check skipped): `m[i][j]` checks i against m's bound.
 */
static int index_checked(struct cg *g, struct node *e, struct lval *lv, int addr_only)
{
    struct node *ptr = is_pointer(e->a->ety) ? e->a : e->b;
    struct node *idx = ptr == e->a ? e->b : e->a;
    uint64_t size = cg_size(e->ety);
    const struct type *at = NULL;
    int from_ptr = 1, folded = is_folded(idx);
    int64_t k = 0;
    unsigned p = 0, i = 0, off;
    struct lval alv;

    if (ptr->kind == N_CONV && ptr->op == CV_DECAY) {
        if (lower_lvalue(g, ptr->a, &alv) < 0)
            return -1;
        at = ptr->a->ety;
        from_ptr = alv.mem.base == MB_REG && !alv.in_object;
    } else {
        p = lower_rvalue(g, ptr);
        if (p == 0)
            return -1;
    }
    if (folded) {
        k = const_i64(idx);
        if (!is_signed_kind(int_kind(idx->ety)) && cg_size(idx->ety) < 8)
            k = (int64_t)(uint64_t)(uint32_t)k;
    } else {
        i = lower_rvalue(g, idx);
        if (i == 0)
            return -1;
    }
    if (at != NULL && at->kind == TY_ARRAY && at->alen_known && !chk_flexible(ptr->a)) {
        uint64_t n = at->alen;
        struct cint v = node_value(idx);

        /* a constant index in bounds needs no test */
        if (!folded || v.hi != 0 || v.lo > n || (v.lo == n && !addr_only))
            chk_index(g, folded ? lower_rvalue(g, idx) : i, idx->ety, n, addr_only);
    }
    if (folded && !from_ptr && size <= ((uint64_t)1 << 31) && k > -((int64_t)1 << 31) &&
        k < ((int64_t)1 << 31)) {
        /* a declared object plus a constant: no address arithmetic to check, and the
         * object's own addressing (a symbol or a frame slot) is kept */
        lv->mem = alv.mem;
        lv->in_object = alv.in_object;
        lower_mem_offset(g, &lv->mem, k * (int64_t)size);
        return g->failed ? -1 : 0;
    }
    if (at != NULL && (p = ir_addr(g, &alv.mem)) == 0)
        return -1;
    if (folded) {
        off = (uint64_t)k * size == 0 ? 0 : ir_const(g, IT_I64, (int64_t)((uint64_t)k * size));
    } else {
        if (ir_type_of(g, i) == IT_I128)
            i = l128_lo(g, i);
        else if (ir_type_of(g, i) != IT_I64)
            i = ir_ext(g, IT_I64, i, 4, is_signed_kind(int_kind(idx->ety)));
        off = size == 1 ? i : ir_binop(g, IR_MUL, IT_I64, i, ir_const(g, IT_I64, (int64_t)size));
    }
    if (off != 0)
        p = from_ptr ? chk_ptr_add(g, p, off, folded ? ((int64_t)((uint64_t)k * size) < 0 ? -1
                                                                                         : 1) : 0)
                     : ir_binop(g, IR_ADD, IT_I64, p, off);
    if (at == NULL && !addr_only)
        chk_deref(g, p, e->ety);
    mem_of_vreg(&lv->mem, p);
    lv->in_object = !from_ptr;
    return g->failed ? -1 : 0;
}

/* Whether e is an integer constant converted to a pointer type: (T *)0, (T *)(void *)8. */
static int const_pointer(const struct node *e)
{
    while (e->kind == N_GENERIC) /* the selected expression */
        e = e->c;
    if (e->ety == NULL || !is_pointer(e->ety) ||
        (e->kind != N_CAST && (e->kind != N_CONV || e->op == CV_DECAY || e->op == CV_FUNC)))
        return 0;
    return is_folded(e->a) || const_pointer(e->a);
}

/*
 * Whether lvalue e designates an object at an address constant (C17 6.6p9) computed from
 * a constant pointer with members and constant indexes only: ((T *)0)->m,
 * (*(T *)0).a[2].b, the offsetof idiom. GCC folds such an address and checks none of
 * its parts; where only its address is taken, slopcc does not either (14k). _Generic
 * stands for the expression it selects (#398).
 */
static int address_constant(const struct node *e)
{
    for (;;) {
        const struct node *ptr, *idx;

        switch (e->kind) {
        case N_GENERIC:
            e = e->c;
            break;
        case N_MEMBER:
            if (e->op == P_ARROW)
                return const_pointer(e->a);
            e = e->a;
            break;
        case N_UNARY:
            return e->op == P_STAR && const_pointer(e->a);
        case N_INDEX:
            ptr = is_pointer(e->a->ety) ? e->a : e->b;
            idx = ptr == e->a ? e->b : e->a;
            if (!is_folded(idx))
                return 0;
            if (const_pointer(ptr))
                return 1;
            if (ptr->kind != N_CONV || ptr->op != CV_DECAY)
                return 0;
            e = ptr->a;
            break;
        default:
            return 0;
        }
    }
}

static int lvalue(struct cg *g, struct node *e, struct lval *lv);

/* The location of lvalue e (or of a structure value, lower_struct_value). 0, or -1
 * after an error. With the checks (14k), an object reached through a pointer is
 * checked where it is accessed or a member of it is designated, not where only its
 * address is taken (g->addr_node, set by unary & and array decay), and nothing is
 * checked in an address constant whose address only is taken (address_constant). */
int lower_lvalue(struct cg *g, struct node *e, struct lval *lv)
{
    int r;

    if (e != g->addr_node || g->unchecked || !chk_on(g, SAN_UNDEFINED) ||
        !address_constant(e))
        return lvalue(g, e, lv);
    g->unchecked = 1;
    r = lvalue(g, e, lv);
    g->unchecked = 0;
    return r;
}

/* Keep an aggregate value across another evaluation that may overwrite it. */
unsigned lower_snapshot(struct cg *g, unsigned src, const struct type *t)
{
    uint64_t size = cg_size(t);
    struct ir_mem tmp = { .base = MB_FRAME };

    if (src == 0 || size == 0)
        return src;
    tmp.v = ir_slot(g, size, type_align(t), NULL);
    if (tmp.v == 0)
        return 0;
    lower_copy_vol(g, &tmp, src, size, lower_is_volatile(t));
    return ir_addr(g, &tmp);
}

static int lvalue(struct cg *g, struct node *e, struct lval *lv)
{
    unsigned p, i;
    int addr_only = e == g->addr_node, san = chk_on(g, SAN_UNDEFINED);

    g->addr_node = NULL;
    lv->mem.base = MB_NOBASE;
    lv->mem.v = 0;
    lv->mem.sym = NULL;
    lv->mem.off = 0;
    lv->type = e->ety;
    lv->field = NULL;
    lv->in_object = 0;
    if (g->failed)
        return -1;
    ir_located(g, e->file, e->line);
    switch (e->kind) {
    case N_IDENT:
        return ident_lvalue(g, e, lv);
    case N_STRING:
        lv->mem.base = MB_SYMBOL;
        lv->mem.sym = data_string(g, e, cg_size(e->ety));
        return lv->mem.sym != NULL ? 0 : -1;
    case N_COMPOUND:
        return compound_lvalue(g, e, lv);
    case N_GENERIC:
        /* Only the selected expression inherits & or array decay. */
        if (addr_only)
            g->addr_node = e->c;
        return lower_lvalue(g, e->c, lv);
    case N_UNARY:
        if (e->op != P_STAR)
            break;
        p = lower_rvalue(g, e->a);
        if (p == 0)
            return -1;
        if (san && !addr_only)
            chk_deref(g, p, e->ety);
        mem_of_vreg(&lv->mem, p);
        return 0;
    case N_INDEX: {
        struct node *ptr = is_pointer(e->a->ety) ? e->a : e->b;
        struct node *idx = ptr == e->a ? e->b : e->a;
        uint64_t size = cg_size(e->ety);

        if (san)
            return index_checked(g, e, lv, addr_only);
        p = lower_rvalue(g, ptr);
        if (p == 0)
            return -1;
        mem_of_vreg(&lv->mem, p);
        if (is_folded(idx)) {
            int64_t k = const_i64(idx);

            /* the index's value in 64 bits (unsigned types are zero-extended) */
            if (!is_signed_kind(int_kind(idx->ety)) && cg_size(idx->ety) < 8)
                k = (int64_t)(uint64_t)(uint32_t)k;
            if (size <= ((uint64_t)1 << 31) && k > -((int64_t)1 << 31) &&
                k < ((int64_t)1 << 31)) {
                lower_mem_offset(g, &lv->mem, k * (int64_t)size);
                return g->failed ? -1 : 0;
            }
        }
        i = lower_rvalue(g, idx);
        if (i == 0)
            return -1;
        if (ir_type_of(g, i) == IT_I128)
            i = l128_lo(g, i);
        else if (ir_type_of(g, i) != IT_I64)
            i = ir_ext(g, IT_I64, i, 4, is_signed_kind(int_kind(idx->ety)));
        if (size != 1)
            i = ir_binop(g, IR_MUL, IT_I64, i, ir_const(g, IT_I64, (int64_t)size));
        mem_of_vreg(&lv->mem, ir_binop(g, IR_ADD, IT_I64, p, i));
        return g->failed ? -1 : 0;
    }
    case N_MEMBER:
        if (e->op == P_ARROW) {
            p = lower_rvalue(g, e->a);
            if (p == 0)
                return -1;
            if (san) /* designating a member is using the object (also under &) */
                chk_deref(g, p, e->a->ety->base);
            mem_of_vreg(&lv->mem, p);
        } else if (e->a->lv) {
            if (lower_lvalue(g, e->a, lv) < 0)
                return -1;
            lv->type = e->ety;
        } else {
            p = lower_struct_value(g, e->a);
            /* An array member of a non-lvalue aggregate can decay to a
             * pointer used after the index expression (C17 6.2.4p8). */
            if (e->ety->kind == TY_ARRAY)
                p = lower_snapshot(g, p, e->a->ety);
            if (p == 0)
                return -1;
            mem_of_vreg(&lv->mem, p);
        }
        if (e->off > (uint64_t)INT64_MAX) {
            cg_error(g, e->file, e->line, "internal error: member offset");
            return -1;
        }
        if (san && lv->mem.base == MB_REG && !lv->in_object && e->off != 0 &&
            e->off < ((uint64_t)1 << 31)) {
            /* a member of an object behind a pointer: the address must not wrap */
            unsigned offset = ir_const(g, IT_I64, (int64_t)e->off);

            p = chk_ptr_add(g, ir_addr(g, &lv->mem), offset, 1);
            mem_of_vreg(&lv->mem, p);
        } else {
            lower_mem_offset(g, &lv->mem, (int64_t)e->off);
        }
        if (e->decl != NULL && e->decl->bitfield)
            lv->field = e->decl;
        return g->failed ? -1 : 0;
    default:
        break;
    }
    if (is_struct_union(e->ety)) {
        p = lower_struct_value(g, e);
        if (p == 0)
            return -1;
        mem_of_vreg(&lv->mem, p);
        return 0;
    }
    cg_error(g, e->file, e->line, "internal error: not an lvalue");
    return -1;
}

/* The address of lvalue (or function designator, or structure value) e, an I64. */
unsigned lower_address(struct cg *g, struct node *e)
{
    struct lval lv;

    if (lower_lvalue(g, e, &lv) < 0)
        return 0;
    if (lv.field != NULL) {
        cg_error(g, e->file, e->line, "internal error: address of a bit-field");
        return 0;
    }
    return ir_addr(g, &lv.mem);
}

/* The value of the scalar object at lv, canonical for its type. Reading an atomic object
 * is a sequentially consistent load (C17 6.2.6.1p9). */
unsigned lower_load(struct cg *g, const struct lval *lv)
{
    const struct type *t = lv->type;
    int vol = is_volatile_type(t);
    uint64_t size;
    unsigned v;
    int it;

    if (g->failed)
        return 0;
    if (lv->field != NULL)
        return bitfield_load(g, &lv->mem, lv->field->bit, lv->field->bwidth,
                             field_signed(lv->field), vol);
    it = cg_ir_type(g, t, g->lfile, g->lline);
    if (it == IT_NONE)
        return 0;
    size = (uint64_t)cg_value_size(t);
    v = ir_atomic_load(g, it, &lv->mem, (int)size, t->kind != TY_BOOL && is_integer(t) &&
                       is_signed_kind(int_kind(t)), vol,
                       is_atomic_type(t) ? MO_SEQ_CST : MO_NONE);
    if (t->kind == TY_BOOL && chk_on(g, SAN_UNDEFINED))
        chk_bool(g, v); /* 14k: a _Bool byte other than 0 and 1 */
    return v;
}

/* Stores v (canonical for lv's type) at lv; returns the value the object now holds. A
 * store to an atomic object is sequentially consistent (6.2.6.1p9); the value of the
 * assignment is v, not what another thread may have stored since (6.5.16p3). */
unsigned lower_store(struct cg *g, const struct lval *lv, unsigned v)
{
    int vol = is_volatile_type(lv->type);

    if (v == 0 || g->failed)
        return 0;
    if (lv->field != NULL)
        return bitfield_store(g, &lv->mem, lv->field->bit, lv->field->bwidth,
                              field_signed(lv->field), v, vol);
    ir_atomic_store(g, &lv->mem, v, cg_value_size(lv->type), vol,
                    is_atomic_type(lv->type) ? MO_SEQ_CST : MO_NONE);
    return v;
}

/* size bytes from the address src_addr to dst (the objects do not overlap partially:
 * C17 6.5.16.1p3). */
void lower_copy(struct cg *g, const struct ir_mem *dst, unsigned src_addr, uint64_t size)
{
    lower_copy_vol(g, dst, src_addr, size, 0);
}

/* The same, marked volatile when vol (a copy from or to a volatile structure, which
 * stays byte accesses with rep movsb whatever its size: D-140 choice 17). */
void lower_copy_vol(struct cg *g, const struct ir_mem *dst, unsigned src_addr, uint64_t size,
                    int vol)
{
    struct ir_ins *i;

    if (size == 0 || src_addr == 0)
        return;
    i = ir_ins(g, IR_COPYMEM, IT_NONE);
    if (i == NULL)
        return;
    i->mem = *dst;
    i->b = src_addr;
    i->imm = (int64_t)size;
    i->is_volatile = (unsigned char)(vol != 0);
}

/* Whether type t is volatile-qualified. */
int lower_is_volatile(const struct type *t)
{
    return is_volatile_type(t);
}

void lower_zero(struct cg *g, const struct ir_mem *dst, uint64_t size)
{
    struct ir_ins *i;

    if (size == 0)
        return;
    i = ir_ins(g, IR_ZERO, IT_NONE);
    if (i == NULL)
        return;
    i->mem = *dst;
    i->imm = (int64_t)size;
}

/*
 * The address of the structure or union value e: an lvalue's own storage, or for the
 * values that are not lvalues the storage they were computed from: the left operand
 * of `=` (after the copy), the operand `?:` selected, the right operand of `,`, the
 * frame slot a call returned it in, or va_arg's copy (14f).
 */
unsigned lower_struct_value(struct cg *g, struct node *e)
{
    unsigned v;

    if (g->failed || e == NULL)
        return 0;
    ir_located(g, e->file, e->line);
    switch (e->kind) {
    case N_ASSIGN:
        return lower_assign(g, e);
    case N_COND:
        return lower_conditional(g, e);
    case N_COMMA:
        lower_effect(g, e->a);
        return lower_struct_value(g, e->b);
    case N_GENERIC:
        return lower_struct_value(g, e->c);
    case N_CONV: case N_CAST:
        return lower_struct_value(g, e->a);
    case N_CALL:
        return lower_struct_call(g, e);
    case N_BUILTIN: /* va_arg of a structure or union type */
        return lower_va_arg(g, e);
    case N_IDENT: case N_MEMBER: case N_INDEX: case N_COMPOUND: case N_UNARY:
    case N_STRING: {
        struct lval lv;

        if (lower_lvalue(g, e, &lv) < 0)
            return 0;
        v = ir_addr(g, &lv.mem);
        return v;
    }
    default:
        cg_error(g, e->file, e->line, "internal error: structure value");
        return 0;
    }
}
