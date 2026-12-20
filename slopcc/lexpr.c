/*
 * Lowering expressions to IR (ir.h): values, conversions, operators, conditions and
 * calls.
 *
 * lower_rvalue() gives the value of a scalar expression in a vreg, canonical for its
 * type (ir.h); lower_effect() evaluates an expression whose value is not used;
 * lower_cond() branches on a scalar condition without materialising it (`&&`, `||`,
 * `!` and comparisons become branches). An integer constant expression whose value
 * the analysis computed without error is a constant (`cst == CK_INT`, `cerr ==
 * CE_NONE`); one with a recorded error (a comma operator, an undefined evaluation) is
 * evaluated as ordinary code, as C17 asks where no constant is required (README §9).
 *
 * Conversions follow the N_CONV nodes and casts the analysis inserted; the operands of
 * a binary operator already have the common type. Recursion follows the tree, whose
 * depth the parser bounds (CC_MAX_TREE_DEPTH plus the inserted conversions).
 *
 * Floating values (14e, README §13): the IR converts only between a signed 64-bit
 * integer and a floating type (itof, ftoi); the other integer types go through ext and
 * trunc, unsigned 64-bit ones through a branch on the top bit. Comparisons use the
 * ordered conditions (a NaN makes them false, != true); the floating builtins
 * sloplibc's <math.h> uses are comparisons with constants.
 */

#include "ir.h"

/* Whether e is a constant whose value the analysis computed without error: an integer
 * constant expression, or an arithmetic constant expression with its value (an integer
 * or a floating value's bits, sconst.c). Such an expression is emitted as its value. */
int is_folded(const struct node *e)
{
    if (e->cerr != CE_NONE || e->ety == NULL)
        return 0;
    if (e->cst == CK_INT)
        return is_integer(e->ety);
    return e->cst == CK_ARITH && e->known && is_arith(e->ety);
}

int64_t const_i64(const struct node *e)
{
    return (int64_t)node_value(e).lo;
}

/* Whether the folded constant e (is_folded) is not zero; a NaN is not zero. */
static int folded_true(const struct node *e)
{
    if (is_floating(e->ety))
        return !fv_is_zero(fv_decode(e->ety->kind, e->ival, e->ihi));
    return node_value(e).lo != 0 || node_value(e).hi != 0;
}

static int signed_type(const struct type *t)
{
    return is_integer(t) && is_signed_kind(int_kind(t));
}

/* Floating constants the lowering needs, by their bits in each format (IEEE binary32,
 * binary64, x87 80-bit: significand with its explicit integer bit, then sign and
 * exponent). */
enum { FK_ONE, FK_2P63, FK_2P64, FK_INF, FK_MAX, FK_MIN };

static unsigned float_k(struct cg *g, int it, int which, int neg)
{
    static const uint32_t f32[] = { 0x3f800000, 0x5f000000, 0x5f800000, 0x7f800000,
                                    0x7f7fffff, 0x00800000 };
    static const uint64_t f64[] = { 0x3ff0000000000000, 0x43e0000000000000,
                                    0x43f0000000000000, 0x7ff0000000000000,
                                    0x7fefffffffffffff, 0x0010000000000000 };
    static const uint16_t f80[] = { 0x3fff, 0x403e, 0x403f, 0x7fff, 0x7ffe, 0x0001 };

    if (it == IT_F32)
        return ir_fconst(g, it, f32[which] | (neg ? 0x80000000u : 0), 0);
    if (it == IT_F64)
        return ir_fconst(g, it, f64[which] | (neg ? (uint64_t)1 << 63 : 0), 0);
    return ir_fconst(g, it, which == FK_MAX ? ~(uint64_t)0 : (uint64_t)1 << 63,
                     f80[which] | (neg ? 0x8000u : 0));
}

/* An integer value v of type `from` converted to floating IR type tt (6.3.1.4p2: the
 * conversion rounds as the current mode says, to nearest). */
static unsigned int_to_float(struct cg *g, unsigned v, const struct type *from, int tt)
{
    struct ir_block *big, *end;
    unsigned r, x;

    if (ir_type_of(g, v) == IT_I32)
        return ir_unop(g, IR_ITOF, tt, ir_ext(g, IT_I64, v, 4, signed_type(from)));
    if (signed_type(from))
        return ir_unop(g, IR_ITOF, tt, v);
    /* an unsigned 64-bit value: one with the top bit set is converted as a negative
     * one, and 2^64 added (exact in the 64-bit significand of a long double); for float
     * and double, its half with the lowest bit kept (so that rounding the half rounds
     * the value correctly) is converted and doubled */
    r = ir_vreg(g, tt);
    big = ir_block(g);
    end = ir_block(g);
    if (tt == IT_F80) {
        x = ir_unop(g, IR_ITOF, tt, v);
        ir_copy_to(g, r, x);
        ir_brcmp(g, CC_LT, v, ir_const(g, IT_I64, 0), big, end);
        ir_place(g, big);
        ir_copy_to(g, r, ir_binop(g, IR_ADD, tt, x, float_k(g, tt, FK_2P64, 0)));
    } else {
        struct ir_block *small = ir_block(g);
        unsigned one, half;

        ir_brcmp(g, CC_LT, v, ir_const(g, IT_I64, 0), big, small);
        ir_place(g, small);
        ir_copy_to(g, r, ir_unop(g, IR_ITOF, tt, v));
        ir_jmp(g, end);
        ir_place(g, big);
        one = ir_const(g, IT_I64, 1);
        half = ir_binop(g, IR_SHR, IT_I64, v, one);
        x = ir_binop(g, IR_OR, IT_I64, half, ir_binop(g, IR_AND, IT_I64, v, one));
        x = ir_unop(g, IR_ITOF, tt, x);
        ir_copy_to(g, r, ir_binop(g, IR_ADD, tt, x, x));
    }
    ir_place(g, end);
    return r;
}

/* A floating value v converted to integer type `to` (not _Bool) of IR type tt: its
 * integral part (6.3.1.4p1; a value out of the type's range is undefined, 14k). */
static unsigned float_to_int(struct cg *g, unsigned v, const struct type *to, int tt)
{
    unsigned x;
    uint64_t size = cg_size(to);

    if (tt == IT_I64 && !signed_type(to)) {
        /* unsigned 64-bit: a value from 2^63 on is converted less 2^63, the top bit
         * set again */
        int ft = ir_type_of(g, v);
        struct ir_block *small = ir_block(g), *big = ir_block(g), *end = ir_block(g);
        unsigned r = ir_vreg(g, IT_I64), lim = float_k(g, ft, FK_2P63, 0);

        ir_brcmp(g, CC_LT, v, lim, small, big);
        ir_place(g, small);
        ir_copy_to(g, r, ir_unop(g, IR_FTOI, IT_I64, v));
        ir_jmp(g, end);
        ir_place(g, big);
        x = ir_unop(g, IR_FTOI, IT_I64, ir_binop(g, IR_SUB, ft, v, lim));
        ir_copy_to(g, r, ir_binop(g, IR_XOR, IT_I64, x, ir_const(g, IT_I64, INT64_MIN)));
        ir_place(g, end);
        return r;
    }
    x = ir_unop(g, IR_FTOI, IT_I64, v);
    if (tt == IT_I64)
        return x;
    x = ir_trunc(g, x);
    if (size < 4)
        x = ir_ext(g, IT_I32, x, (int)size, signed_type(to));
    return x;
}

/* Makes a value received from outside (a parameter, a call's result: the ABI leaves
 * the bits above a narrow value unspecified) canonical for t. */
unsigned lower_canonical(struct cg *g, unsigned v, const struct type *t)
{
    uint64_t size = cg_size(t);

    if (v == 0 || !is_integer(t) || size >= 4)
        return v;
    return ir_ext(g, IT_I32, v, (int)size, t->kind != TY_BOOL && signed_type(t));
}

/* The value v of type `from` converted to type `to` (C17 6.3.1.2-6.3.1.5, 6.3.2.3);
 * check: with the checks, a floating value converted to an integer type is tested
 * against that type's range (0 where the caller tested a narrower range already). */
static unsigned convert_value(struct cg *g, unsigned v, const struct type *from,
                              const struct type *to, int check)
{
    uint64_t fw, tw;
    int fs, ts, ft, tt;

    if (v == 0 || g->failed)
        return 0;
    if (to->kind == TY_VOID)
        return 0;
    ft = ir_type_of(g, v);
    if (to->kind == TY_BOOL) {
        if (from->kind == TY_BOOL)
            return v;
        return ir_setcc(g, CC_NE, v, ir_const(g, ft, 0)); /* bits 0: +0.0 */
    }
    tt = cg_ir_type(g, to, g->lfile, g->lline);
    if (tt == IT_NONE)
        return 0;
    if (check && IT_FLOATING(ft) && !IT_FLOATING(tt) && chk_on(g, SAN_FLOAT_CAST))
        chk_float_to_int(g, v, to); /* 14k: the integral part must fit (6.3.1.4p1) */
    if (tt == IT_I128) {
        /* __int128 (14f, l128.c): the same bits for either signedness */
        if (IT_FLOATING(ft))
            return l128_from_float(g, v, signed_type(to));
        return ft == IT_I128 ? v : l128_from(g, v, signed_type(from));
    }
    if (ft == IT_I128) {
        if (IT_FLOATING(tt))
            return l128_to_float(g, v, signed_type(from), tt);
        /* the low 64 bits, then narrowed like a 64-bit value */
        v = l128_lo(g, v);
        ft = IT_I64;
        from = g->s->basic[signed_type(from) ? TY_LONG : TY_ULONG];
    }
    if (IT_FLOATING(tt)) {
        if (IT_FLOATING(ft))
            return ft == tt ? v : ir_unop(g, IR_FCONV, tt, v);
        return int_to_float(g, v, from, tt);
    }
    if (IT_FLOATING(ft))
        return float_to_int(g, v, to, tt);
    fw = cg_size(from);
    tw = cg_size(to);
    fs = signed_type(from);
    ts = signed_type(to);
    if (tw < 4) {
        /* the canonical value of `from` is already canonical for `to` when every
         * value of `from` is a value of `to` */
        if (fw < tw && (fs == ts || !fs))
            return v;
        if (fw == tw && fs == ts)
            return v;
        return ir_ext(g, IT_I32, v, (int)tw, ts);
    }
    if (tw == 4)
        return ft == IT_I64 ? ir_trunc(g, v) : v;
    if (ft == IT_I64)
        return v;
    return ir_ext(g, IT_I64, v, 4, fs);
}

unsigned lower_convert(struct cg *g, unsigned v, const struct type *from, const struct type *to)
{
    return convert_value(g, v, from, to, 1);
}

/* The same, without the range test of a floating value: the caller tested it against a
 * bit-field's width, which lies inside the field's type (14k). */
unsigned lower_convert_tested(struct cg *g, unsigned v, const struct type *from,
                              const struct type *to)
{
    return convert_value(g, v, from, to, 0);
}

static unsigned convert_node(struct cg *g, struct node *e, const struct type *to)
{
    unsigned v = lower_rvalue(g, e);

    return lower_convert(g, v, e->ety, to);
}

/* ---------------------------------------------------------------- operators */

static int cc_of(int punct, int is_signed)
{
    switch (punct) {
    case P_LT: return is_signed ? CC_LT : CC_ULT;
    case P_GT: return is_signed ? CC_GT : CC_UGT;
    case P_LE: return is_signed ? CC_LE : CC_ULE;
    case P_GE: return is_signed ? CC_GE : CC_UGE;
    case P_EQ: return CC_EQ;
    default: return CC_NE;
    }
}

static int is_comparison(int punct)
{
    return punct == P_LT || punct == P_GT || punct == P_LE || punct == P_GE ||
           punct == P_EQ || punct == P_NE;
}

/* The IR operation of an arithmetic operator in a type of the given signedness. */
static int arith_op(int punct, int is_signed)
{
    switch (punct) {
    case P_PLUS: case P_ADD_ASSIGN: case P_INC: return IR_ADD;
    case P_MINUS: case P_SUB_ASSIGN: case P_DEC: return IR_SUB;
    case P_STAR: case P_MUL_ASSIGN: return IR_MUL;
    case P_SLASH: case P_DIV_ASSIGN: return is_signed ? IR_SDIV : IR_UDIV;
    case P_PERCENT: case P_MOD_ASSIGN: return is_signed ? IR_SREM : IR_UREM;
    case P_AMP: case P_AND_ASSIGN: return IR_AND;
    case P_PIPE: case P_OR_ASSIGN: return IR_OR;
    case P_CARET: case P_XOR_ASSIGN: return IR_XOR;
    case P_SHL: case P_SHL_ASSIGN: return IR_SHL;
    default: return is_signed ? IR_SAR : IR_SHR; /* >> >>= */
    }
}

/* Element size of the object type a pointer points to (the analysis allows pointer
 * arithmetic only on complete object types). */
static uint64_t elem_size(const struct type *p)
{
    return cg_size(p->base);
}

/* An integer index of type t scaled to a byte offset for pointer arithmetic (I64). An
 * __int128 index is reduced to its low half: an offset beyond 64 bits leaves every
 * object anyway (C17 6.5.6p8). */
static unsigned scaled_index(struct cg *g, unsigned i, const struct type *t, uint64_t size)
{
    unsigned v;

    if (i == 0)
        return 0;
    if (ir_type_of(g, i) == IT_I128)
        v = l128_lo(g, i);
    else
        v = ir_type_of(g, i) == IT_I64 ? i : ir_ext(g, IT_I64, i, 4, signed_type(t));
    if (size == 1)
        return v;
    return ir_binop(g, IR_MUL, IT_I64, v, ir_const(g, IT_I64, (int64_t)size));
}

/* p + i or p - i: p a pointer value, i an integer value of type it (its node in, for
 * a constant's sign). With the checks (14k) the sum must not wrap around. */
static unsigned pointer_step(struct cg *g, int op, unsigned p, const struct type *pt,
                             unsigned i, const struct type *it, const struct node *in)
{
    unsigned off = scaled_index(g, i, it, elem_size(pt));
    int sign = 0;

    if (off == 0)
        return 0;
    if (!chk_on(g, SAN_UNDEFINED))
        return ir_binop(g, op, IT_I64, p, off);
    if (in != NULL && is_folded(in)) {
        /* the byte offset as the sum takes it: modulo 2^64, read as signed */
        uint64_t o = node_value(in).lo * elem_size(pt);

        if (op == IR_SUB)
            o = 0 - o;
        sign = (int64_t)o < 0 ? -1 : 1;
    }
    if (op == IR_SUB) /* p - x is p + -x, as GCC checks it */
        off = ir_unop(g, IR_NEG, IT_I64, off);
    return chk_ptr_add(g, p, off, sign);
}

/* An arithmetic, bitwise or shift operation on two values of type t (shifts: b has
 * its own promoted type bt and is converted to a's IR type; the count's value is what
 * matters, C17 6.5.7p3). bn is b's node. With the checks (14k): signed overflow,
 * division by zero and MIN / -1, shift counts and signed left shifts trap. */
static unsigned arith(struct cg *g, int punct, const struct type *t, unsigned a, unsigned b,
                      const struct type *bt, const struct node *bn)
{
    int it = ir_type_of(g, a);
    int sgn = signed_type(t);
    int op = arith_op(punct, sgn);
    int san = chk_on(g, SAN_UNDEFINED) && !IT_FLOATING(it);

    if (a == 0 || b == 0)
        return 0;
    if (IT_FLOATING(it) && (op == IR_SDIV || op == IR_UDIV))
        op = IR_FDIV;
    if (op == IR_SHL || op == IR_SAR || op == IR_SHR) {
        if (san)
            chk_shift(g, op, it, a, b, bt, bn, sgn);
        b = lower_convert(g, b, bt, it == IT_I128 ? g->s->basic[TY_UINT128]
                                 : it == IT_I64 ? g->s->basic[TY_ULONG] : g->s->basic[TY_UINT]);
    } else if (san && (op == IR_SDIV || op == IR_UDIV || op == IR_SREM || op == IR_UREM)) {
        chk_divide(g, op, a, b);
    } else if (san && sgn && (op == IR_ADD || op == IR_SUB || op == IR_MUL)) {
        return chk_signed_op(g, op, it, a, b);
    }
    return ir_binop(g, op, it, a, b);
}

static unsigned binary(struct cg *g, struct node *e)
{
    struct node *a = e->a, *b = e->b;
    const struct type *ta = a->ety, *tb = b->ety;
    unsigned va, vb;

    if (e->op == P_ANDAND || e->op == P_OROR || is_comparison(e->op)) {
        struct ir_block *t = ir_block(g), *f = ir_block(g), *end = ir_block(g);
        unsigned r = ir_vreg(g, IT_I32);
        struct ir_ins *i;

        lower_cond(g, e, t, f);
        ir_place(g, t);
        if ((i = ir_ins(g, IR_CONST, IT_I32)) != NULL) {
            i->dst = r;
            i->imm = 1;
        }
        ir_jmp(g, end);
        ir_place(g, f);
        if ((i = ir_ins(g, IR_CONST, IT_I32)) != NULL) {
            i->dst = r;
            i->imm = 0;
        }
        ir_place(g, end);
        return r;
    }
    if (is_pointer(ta) && is_pointer(tb)) { /* p - q */
        uint64_t size = elem_size(ta);

        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        va = ir_binop(g, IR_SUB, IT_I64, va, vb);
        if (size == 1)
            return va;
        return ir_binop(g, IR_SDIV, IT_I64, va, ir_const(g, IT_I64, (int64_t)size));
    }
    if (is_pointer(ta)) {
        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        return pointer_step(g, e->op == P_MINUS ? IR_SUB : IR_ADD, va, ta, vb, tb, b);
    }
    if (is_pointer(tb)) { /* i + p */
        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        return pointer_step(g, IR_ADD, vb, tb, va, ta, a);
    }
    va = lower_rvalue(g, a);
    vb = lower_rvalue(g, b);
    return arith(g, e->op, e->ety, va, vb, tb, b);
}

/* ------------------------------------------------------------- conditions */

/* Branches to t when the scalar e is nonzero (true), else to f. */
void lower_cond(struct cg *g, struct node *e, struct ir_block *t, struct ir_block *f)
{
    unsigned v;

    if (g->failed)
        return;
    ir_located(g, e->file, e->line);
    if (is_folded(e)) {
        ir_jmp(g, folded_true(e) ? t : f);
        return;
    }
    if (e->kind == N_BINARY && (e->op == P_ANDAND || e->op == P_OROR)) {
        struct ir_block *mid = ir_block(g);

        if (e->op == P_ANDAND)
            lower_cond(g, e->a, mid, f);
        else
            lower_cond(g, e->a, t, mid);
        ir_place(g, mid);
        lower_cond(g, e->b, t, f);
        return;
    }
    if (e->kind == N_UNARY && e->op == P_NOT) {
        lower_cond(g, e->a, f, t);
        return;
    }
    if (e->kind == N_COMMA) {
        lower_effect(g, e->a);
        lower_cond(g, e->b, t, f);
        return;
    }
    if (e->kind == N_BINARY && is_comparison(e->op)) {
        const struct type *ta = e->a->ety;
        unsigned a = lower_rvalue(g, e->a), b = lower_rvalue(g, e->b);

        ir_brcmp(g, cc_of(e->op, signed_type(ta) || is_floating(ta)), a, b, t, f);
        return;
    }
    v = lower_rvalue(g, e);
    if (v != 0 && IT_FLOATING(ir_type_of(g, v)))
        ir_brcmp(g, CC_NE, v, ir_const(g, ir_type_of(g, v), 0), t, f);
    else if (v != 0)
        ir_br(g, v, t, f);
}

/* --------------------------------------------------------------- assignment */

static int changes_nothing(const struct node *e);
static int is_fresh(const struct node *e);

unsigned lower_assign(struct cg *g, struct node *e)
{
    struct lval lv;
    struct type *lt = e->a->ety;
    unsigned v, old;

    if (is_struct_union(lt)) {
        unsigned src = lower_struct_value(g, e->b);
        uint64_t size = cg_size(lt);

        /* Evaluate the RHS value, not just its address, before a call or
         * other side effect computing the destination (C17 6.5.16p3). */
        if (!changes_nothing(e->a) && !is_fresh(e->b))
            src = lower_snapshot(g, src, e->b->ety);
        if (lower_lvalue(g, e->a, &lv) < 0)
            return 0;
        if (src != 0 && size != 0)
            lower_copy_vol(g, &lv.mem, src, size,
                           lower_is_volatile(lt) || lower_is_volatile(e->b->ety));
        return ir_addr(g, &lv.mem);
    }
    if (e->op == P_ASSIGN) {
        const struct node *lhs = e->a;
        const struct decl *f;

        while (lhs->kind == N_GENERIC && lhs->c != NULL)
            lhs = lhs->c;
        f = lhs->kind == N_MEMBER && lhs->decl != NULL && lhs->decl->bitfield
            ? lhs->decl : NULL;

        /* a floating value stored into a bit-field must fit its width (14k) */
        v = f != NULL ? chk_field_value(g, e->b, f->type, f->bwidth) : lower_rvalue(g, e->b);
        if (lower_lvalue(g, e->a, &lv) < 0)
            return 0;
        return lower_store(g, &lv, v);
    }
    if (lower_lvalue(g, e->a, &lv) < 0)
        return 0;
    old = lower_load(g, &lv);
    if (is_pointer(lt)) { /* p += i, p -= i */
        v = lower_rvalue(g, e->b);
        v = pointer_step(g, e->op == P_SUB_ASSIGN ? IR_SUB : IR_ADD, old, lt, v, e->b->ety,
                         e->b);
        return lower_store(g, &lv, v);
    }
    old = lower_convert(g, old, lt, e->cty);
    v = lower_rvalue(g, e->b);
    v = arith(g, e->op, e->cty, old, v, e->b->ety, e->b);
    if (lv.field != NULL && is_floating(e->cty) && lt->kind != TY_BOOL &&
        chk_on(g, SAN_FLOAT_CAST)) { /* the result must fit the bit-field (14k) */
        chk_float_range(g, v, lv.field->bwidth, signed_type(lt));
        v = lower_convert_tested(g, v, e->cty, lt);
    } else {
        v = lower_convert(g, v, e->cty, lt);
    }
    return lower_store(g, &lv, v);
}

/* ++ and -- (prefix and postfix) on integers, floating values and pointers. */
static unsigned incdec(struct cg *g, struct node *e, int punct, int postfix)
{
    struct lval lv;
    struct type *t = e->a->ety;
    unsigned old, v;

    if (lower_lvalue(g, e->a, &lv) < 0)
        return 0;
    old = lower_load(g, &lv);
    if (is_pointer(t)) {
        int64_t size = (int64_t)elem_size(t);

        if (chk_on(g, SAN_UNDEFINED)) /* 14k: the pointer must not wrap around */
            v = chk_ptr_add(g, old, ir_const(g, IT_I64, punct == P_INC ? size : -size),
                            punct == P_INC || size == 0 ? 1 : -1);
        else
            v = ir_binop(g, punct == P_INC ? IR_ADD : IR_SUB, IT_I64, old,
                         ir_const(g, IT_I64, size));
    } else {
        /* computed in the promoted type, converted back (a _Bool becomes 0 or 1) */
        struct type *pt = promoted(g->s, unqual(g->s, t));
        unsigned w = lower_convert(g, old, t, pt);
        int wt = ir_type_of(g, w);
        int op = punct == P_INC ? IR_ADD : IR_SUB;
        unsigned one = IT_FLOATING(wt) ? float_k(g, wt, FK_ONE, 0) : ir_const(g, wt, 1);

        if (!IT_FLOATING(wt) && signed_type(pt) && chk_on(g, SAN_UNDEFINED))
            v = chk_signed_op(g, op, wt, w, one); /* 14k: INT_MAX + 1 traps */
        else
            v = ir_binop(g, op, wt, w, one);
        v = lower_convert(g, v, pt, t);
    }
    v = lower_store(g, &lv, v);
    return postfix ? old : v;
}

/* --------------------------------------------------------------------- calls */

/* The direct target of a call (a function designator), or NULL. */
static struct decl *direct_callee(const struct node *f)
{
    while (f->kind == N_CONV && f->op == CV_FUNC)
        f = f->a;
    while (f->kind == N_GENERIC && f->c != NULL)
        f = f->c;
    if (f->kind == N_IDENT && f->decl != NULL && f->decl->kind == D_FUNC)
        return f->decl;
    return NULL;
}

/* Whether evaluating e plainly changes no object: names, constants and operators on
 * them. Anything else (calls, assignments, builtins, ...) may. */
static int changes_nothing(const struct node *e)
{
    if (e == NULL)
        return 1;
    switch (e->kind) {
    case N_INT: case N_FLOAT: case N_CHAR: case N_STRING: case N_IDENT:
        return 1;
    case N_UNARY:
        return e->op != P_INC && e->op != P_DEC && changes_nothing(e->a);
    case N_MEMBER: case N_CAST: case N_CONV:
        return changes_nothing(e->a);
    case N_INDEX: case N_BINARY:
        return changes_nothing(e->a) && changes_nothing(e->b);
    default:
        return 0;
    }
}

/* Whether the structure value e is a temporary of its own: a call's result or what
 * va_arg reads. */
static int is_fresh(const struct node *e)
{
    while (e->kind == N_CONV || e->kind == N_CAST)
        e = e->a;
    return e->kind == N_CALL || e->kind == N_BUILTIN;
}

/*
 * A call (C17 6.5.2.2; System V ABI 3.2.3). Arguments are evaluated left to right
 * after the function designator (D-140 choice 13). An aggregate argument in registers
 * is copied to a frame slot padded to whole eightbytes, from which the back end loads
 * the registers; one in memory is copied by the back end from its address to the
 * stack, after every argument: so if it is the address of an object that a later
 * argument may change, the value is copied to a frame slot first (D-144 choice 7). An
 * aggregate result in memory goes to a new frame slot whose address is passed as the
 * hidden first argument; one in registers or %st0 is stored by the back end to a new
 * padded slot. lower_struct_value() takes the slot's address as the call's value.
 *
 * %al gets the number of vector registers used for a call to a variadic function (the
 * ABI asks for an upper bound) and for a call through a type without a prototype (the
 * callee may be variadic: undefined, 6.5.2.2p6, but GCC keeps such calls working).
 */
static unsigned call_value(struct cg *g, struct node *e, unsigned *agg_addr)
{
    struct type *pt = e->a->ety, *ft;
    struct decl *callee;
    struct node *arg;
    unsigned n = 0, k, fv = 0, first = 0, changer = 0, *args;
    struct ir_callagg *aggs = NULL;
    struct ir_agg *ragg = NULL;
    unsigned rslot = 0;
    struct ir_ins *i;
    int rt = IT_NONE;
    unsigned dst = 0;

    if (pt == NULL || pt->kind != TY_POINTER || pt->base->kind != TY_FUNC) {
        cg_error(g, e->file, e->line, "internal error: call through a non-function type");
        return 0;
    }
    ft = pt->base;
    if (cg_check_func_type(g, ft, e->file, e->line, 1) < 0)
        return 0;
    for (arg = e->b; arg != NULL; arg = arg->next) {
        if (!is_struct_union(arg->ety) &&
            cg_ir_type(g, arg->ety, arg->file, arg->line) == IT_NONE)
            return 0;
        if (!changes_nothing(arg))
            changer = n;
        n++;
    }
    if (is_struct_union(ft->base)) {
        ragg = ir_alloc(g, sizeof *ragg);
        if (ragg == NULL || abi_classify(g, ft->base, ragg, e->file, e->line) < 0)
            return 0;
        rslot = ir_slot(g, ragg->ret_memory ? ragg->size : abi_padded(ragg),
                        ragg->align < 8 ? 8 : ragg->align, NULL);
        if (rslot == 0)
            return 0;
        first = ragg->ret_memory;
    }
    callee = direct_callee(e->a);
    if (callee == NULL)
        fv = lower_rvalue(g, e->a);
    args = ir_alloc(g, (n + first == 0 ? 1 : n + first) * sizeof *args);
    if (args == NULL)
        return 0;
    for (arg = e->b, k = first; arg != NULL; arg = arg->next, k++) {
        struct ir_agg *a;
        unsigned src;

        if (!is_struct_union(arg->ety)) {
            args[k] = lower_rvalue(g, arg);
            if (args[k] == 0)
                return 0;
            continue;
        }
        if (aggs == NULL && (aggs = ir_alloc(g, (n + first) * sizeof *aggs)) == NULL)
            return 0;
        a = ir_alloc(g, sizeof *a);
        if (a == NULL || abi_classify(g, arg->ety, a, arg->file, arg->line) < 0)
            return 0;
        src = lower_struct_value(g, arg);
        if (src == 0)
            return 0;
        aggs[k].cls = a;
        if (a->memory && (k - first >= changer || is_fresh(arg) || a->size == 0)) {
            args[k] = src;
        } else if (a->memory) {
            args[k] = lower_snapshot(g, src, arg->ety);
            if (args[k] == 0)
                return 0;
        } else {
            struct ir_mem m;

            m.base = MB_FRAME;
            m.v = ir_slot(g, abi_padded(a), 16, NULL);
            m.sym = NULL;
            m.off = 0;
            if (m.v == 0)
                return 0;
            lower_copy_vol(g, &m, src, a->size, lower_is_volatile(arg->ety));
            aggs[k].slot = m.v;
            args[k] = 0;
        }
    }
    if (first) {
        struct ir_mem m;

        m.base = MB_FRAME;
        m.v = rslot;
        m.sym = NULL;
        m.off = 0;
        args[0] = ir_addr(g, &m);
    }
    if (ragg == NULL && !is_void(ft->base)) {
        rt = cg_ir_type(g, ft->base, e->file, e->line);
        if (rt == IT_NONE)
            return 0;
        dst = ir_vreg(g, rt);
    }
    ir_located(g, e->file, e->line);
    i = ir_ins(g, IR_CALL, rt);
    if (i == NULL)
        return 0;
    i->dst = dst;
    i->args = args;
    i->nargs = n + first;
    i->aggs = aggs;
    if (callee != NULL)
        i->sym = cg_decl_sym(g, callee);
    else
        i->a = fv;
    i->sign = ft->proto != FN_PROTOTYPE || ft->variadic;
    if (ragg != NULL) {
        struct ir_mem m;

        m.base = MB_FRAME;
        m.v = rslot;
        m.sym = NULL;
        m.off = 0;
        if (!ragg->ret_memory) {
            i->agg = ragg;
            i->mem = m;
        }
        if (agg_addr != NULL)
            *agg_addr = ir_addr(g, &m);
        return 0;
    }
    if (dst == 0)
        return 0;
    return lower_canonical(g, dst, ft->base);
}

static unsigned call(struct cg *g, struct node *e)
{
    return call_value(g, e, NULL);
}

/* The address of the structure or union a call returns (lmem.c). */
unsigned lower_struct_call(struct cg *g, struct node *e)
{
    unsigned a = 0;

    (void)call_value(g, e, &a);
    return a;
}

/* ----------------------------------------------------------------- values */

unsigned lower_conditional(struct cg *g, struct node *e)
{
    struct ir_block *t = ir_block(g), *f = ir_block(g), *end = ir_block(g);
    unsigned r = 0, v;
    int is_void_type = e->ety->kind == TY_VOID, is_agg = is_struct_union(e->ety);

    if (!is_void_type)
        r = ir_vreg(g, is_agg ? IT_I64 : cg_ir_type(g, e->ety, e->file, e->line));
    lower_cond(g, e->a, t, f);
    ir_place(g, t);
    if (is_void_type)
        lower_effect(g, e->b);
    else if ((v = is_agg ? lower_struct_value(g, e->b) : convert_node(g, e->b, e->ety)) != 0)
        ir_copy_to(g, r, v);
    ir_jmp(g, end);
    ir_place(g, f);
    if (is_void_type)
        lower_effect(g, e->c);
    else if ((v = is_agg ? lower_struct_value(g, e->c) : convert_node(g, e->c, e->ety)) != 0)
        ir_copy_to(g, r, v);
    ir_place(g, end);
    return r;
}

static unsigned conversion(struct cg *g, struct node *e)
{
    switch (e->op) {
    case CV_DECAY: case CV_FUNC:
        g->addr_node = e->a; /* an address, no access (14k: no access check) */
        return lower_address(g, e->a);
    default:
        if (is_struct_union(e->ety))
            return lower_struct_value(g, e->a);
        return convert_node(g, e->a, e->ety);
    }
}

/*
 * A classification of floating value v (I32, 0 or 1): isnan (v != v), isinf (v is
 * +inf or -inf), isfinite (-MAX <= v <= MAX), isnormal (MIN <= |v| <= MAX, MIN the
 * smallest normal value), signbit (the sign bit, read from memory). Comparisons are
 * quiet: a quiet NaN raises no exception.
 */
static unsigned classify_float(struct cg *g, int which, unsigned v)
{
    int t = ir_type_of(g, v);
    unsigned a, b;

    switch (which) {
    case B_ISNAN:
        return ir_setcc(g, CC_NE, v, v);
    case B_ISINF:
        a = ir_setcc(g, CC_EQ, v, float_k(g, t, FK_INF, 0));
        b = ir_setcc(g, CC_EQ, v, float_k(g, t, FK_INF, 1));
        return ir_binop(g, IR_OR, IT_I32, a, b);
    case B_ISFINITE:
        a = ir_setcc(g, CC_LE, v, float_k(g, t, FK_MAX, 0));
        b = ir_setcc(g, CC_GE, v, float_k(g, t, FK_MAX, 1));
        return ir_binop(g, IR_AND, IT_I32, a, b);
    case B_ISNORMAL: {
        unsigned pos, neg;

        a = ir_setcc(g, CC_GE, v, float_k(g, t, FK_MIN, 0));
        b = ir_setcc(g, CC_LE, v, float_k(g, t, FK_MAX, 0));
        pos = ir_binop(g, IR_AND, IT_I32, a, b);
        a = ir_setcc(g, CC_LE, v, float_k(g, t, FK_MIN, 1));
        b = ir_setcc(g, CC_GE, v, float_k(g, t, FK_MAX, 1));
        neg = ir_binop(g, IR_AND, IT_I32, a, b);
        return ir_binop(g, IR_OR, IT_I32, pos, neg);
    }
    default: { /* B_SIGNBIT: the top bit of the float's 4 bytes, the double's 8, the
                  long double's 10 (bit 15 of its last 2) */
        struct ir_mem m;
        int size = t == IT_F32 ? 4 : t == IT_F64 ? 8 : 10;

        m.base = MB_FRAME;
        m.v = ir_slot(g, 16, 16, NULL);
        m.sym = NULL;
        m.off = 0;
        if (m.v == 0)
            return 0;
        ir_store(g, &m, v, size, 0);
        m.off = t == IT_F32 ? 0 : t == IT_F64 ? 4 : 8;
        a = ir_load(g, IT_I32, &m, t == IT_F80 ? 2 : 4, 0, 0);
        return ir_binop(g, IR_SHR, IT_I32, a, ir_const(g, IT_I32, t == IT_F80 ? 15 : 31));
    }
    }
}

/* __builtin_fpclassify(nan, infinite, normal, subnormal, zero, x): the argument for
 * x's class. Every argument is evaluated, in order. */
static unsigned fpclassify(struct cg *g, struct node *e)
{
    static const int tests[] = { B_ISNAN, B_ISINF, B_ISNORMAL, -1 };
    static const int pick[] = { 0, 1, 2, 4 }; /* -1: zero */
    unsigned vals[5], x, r;
    struct node *arg = e->a;
    struct ir_block *end;
    int k;

    for (k = 0; k < 5 && arg != NULL; k++, arg = arg->next)
        vals[k] = lower_rvalue(g, arg);
    if (arg == NULL || k != 5) {
        cg_error(g, e->file, e->line, "internal error: __builtin_fpclassify arguments");
        return 0;
    }
    x = lower_rvalue(g, arg);
    if (x == 0 || g->failed)
        return 0;
    r = ir_vreg(g, IT_I32);
    end = ir_block(g);
    for (k = 0; k < 4; k++) {
        struct ir_block *yes = ir_block(g), *no = ir_block(g);

        if (tests[k] >= 0)
            ir_br(g, classify_float(g, tests[k], x), yes, no);
        else
            ir_brcmp(g, CC_EQ, x, ir_const(g, ir_type_of(g, x), 0), yes, no);
        ir_place(g, yes);
        ir_copy_to(g, r, vals[pick[k]]);
        ir_jmp(g, end);
        ir_place(g, no);
    }
    ir_copy_to(g, r, vals[3]); /* subnormal */
    ir_place(g, end);
    return r;
}

static unsigned builtin(struct cg *g, struct node *e)
{
    switch (e->builtin) {
    case B_ISNAN: case B_ISINF: case B_ISFINITE: case B_ISNORMAL: case B_SIGNBIT: {
        unsigned v = lower_rvalue(g, e->a);

        return v == 0 || g->failed ? 0 : classify_float(g, e->builtin, v);
    }
    case B_FPCLASSIFY:
        return fpclassify(g, e);
    default:
        break;
    }
    if (e->builtin >= B_HUGE_VAL && e->builtin <= B_NANL) {
        /* constants, folded by the analysis (sconst.c) */
        cg_error(g, e->file, e->line, "internal error: floating builtin without a value");
        return 0;
    }
    return lower_builtin(g, e);
}

static unsigned unary(struct cg *g, struct node *e)
{
    unsigned v;
    int t;

    switch (e->op) {
    case P_AMP:
        g->addr_node = e->a; /* an address, no access (14k: no access check) */
        return lower_address(g, e->a);
    case P_STAR: {
        struct lval lv;

        if (e->ety->kind == TY_FUNC)
            return lower_rvalue(g, e->a);
        if (lower_lvalue(g, e, &lv) < 0)
            return 0;
        return lower_load(g, &lv);
    }
    case P_PLUS:
        return lower_rvalue(g, e->a);
    case P_MINUS: case P_TILDE:
        v = lower_rvalue(g, e->a);
        t = ir_type_of(g, v);
        if (v == 0 || t == IT_NONE)
            return 0;
        if (e->op == P_MINUS && !IT_FLOATING(t) && signed_type(e->ety) &&
            chk_on(g, SAN_UNDEFINED))
            return chk_signed_op(g, IR_NEG, t, v, 0); /* 14k: -INT_MIN traps */
        return ir_unop(g, e->op == P_MINUS ? IR_NEG : IR_NOT, t, v);
    case P_NOT:
        v = lower_rvalue(g, e->a);
        if (v == 0)
            return 0;
        return ir_setcc(g, CC_EQ, v, ir_const(g, ir_type_of(g, v), 0));
    case P_INC: case P_DEC:
        return incdec(g, e, e->op, 0);
    default:
        cg_error(g, e->file, e->line, "internal error: unknown unary operator");
        return 0;
    }
}

/* The value of scalar expression e (0 for void or after an error). */
unsigned lower_rvalue(struct cg *g, struct node *e)
{
    int t;

    if (g->failed || e == NULL)
        return 0;
    ir_located(g, e->file, e->line);
    if (e->ety == NULL) {
        cg_error(g, e->file, e->line, "internal error: expression without a type");
        return 0;
    }
    if (e->ety->kind == TY_VOID) {
        lower_effect(g, e);
        return 0;
    }
    if (is_folded(e)) {
        t = cg_ir_type(g, e->ety, e->file, e->line);
        if (IT_FLOATING(t))
            return ir_fconst(g, t, e->ival, e->ihi); /* the value's bits (sconst.c) */
        if (t == IT_I128)
            return l128_const(g, node_value(e).lo, node_value(e).hi);
        return t == IT_NONE ? 0 : ir_const(g, t, const_i64(e));
    }
    if (is_struct_union(e->ety))
        return lower_struct_value(g, e);
    if (e->ety->kind == TY_ARRAY)
        return lower_address(g, e);
    if (e->kind != N_CONV && e->kind != N_CAST && e->ety->kind != TY_FUNC &&
        cg_ir_type(g, e->ety, e->file, e->line) == IT_NONE)
        return 0;
    switch (e->kind) {
    case N_IDENT: case N_INDEX: case N_MEMBER: case N_COMPOUND: case N_STRING: {
        struct lval lv;

        if (e->ety->kind == TY_FUNC)
            return lower_address(g, e);
        if (lower_lvalue(g, e, &lv) < 0)
            return 0;
        return lower_load(g, &lv);
    }
    case N_FLOAT: /* always folded (sconst.c) */
        cg_error(g, e->file, e->line, "internal error: floating constant without a value");
        return 0;
    case N_INT: case N_CHAR:
        return ir_const(g, cg_ir_type(g, e->ety, e->file, e->line), const_i64(e));
    case N_GENERIC:
        return lower_rvalue(g, e->c);
    case N_CALL:
        return call(g, e);
    case N_POSTINC: case N_POSTDEC:
        return incdec(g, e, e->kind == N_POSTINC ? P_INC : P_DEC, 1);
    case N_UNARY:
        return unary(g, e);
    case N_CAST:
        return convert_node(g, e->a, e->ety);
    case N_BINARY:
        return binary(g, e);
    case N_COND:
        return lower_conditional(g, e);
    case N_ASSIGN:
        return lower_assign(g, e);
    case N_COMMA:
        lower_effect(g, e->a);
        return lower_rvalue(g, e->b);
    case N_CONV:
        return conversion(g, e);
    case N_BUILTIN:
        return builtin(g, e);
    case N_SIZEOF_EXPR: case N_SIZEOF_TYPE: case N_ALIGNOF:
    default:
        cg_error(g, e->file, e->line, "internal error: cannot generate code for this "
                 "expression");
        return 0;
    }
}

/* Evaluates e for its side effects only. */
void lower_effect(struct cg *g, struct node *e)
{
    if (g->failed || e == NULL)
        return;
    ir_located(g, e->file, e->line);
    if (is_folded(e))
        return;
    switch (e->kind) {
    case N_COMMA:
        lower_effect(g, e->a);
        lower_effect(g, e->b);
        return;
    case N_CAST:
        if (e->ety->kind == TY_VOID) {
            lower_effect(g, e->a);
            return;
        }
        break;
    case N_COND:
        if (e->ety->kind == TY_VOID) {
            (void)lower_conditional(g, e);
            return;
        }
        break;
    case N_CALL:
        (void)call(g, e);
        return;
    case N_ASSIGN:
        (void)lower_assign(g, e);
        return;
    case N_IDENT: case N_STRING: case N_SIZEOF_EXPR: case N_SIZEOF_TYPE: case N_ALIGNOF:
        /* nothing to evaluate, unless a volatile (C17 5.1.2.3p2) or atomic object is
         * read */
        if (e->kind != N_IDENT || e->ety == NULL ||
            !(e->ety->quals & (Q_VOLATILE | Q_ATOMIC)) ||
            !is_scalar(e->ety))
            return;
        break;
    default:
        break;
    }
    if (e->ety != NULL && e->ety->kind == TY_VOID) {
        if (e->kind == N_CONV || e->kind == N_GENERIC)
            lower_effect(g, e->kind == N_CONV ? e->a : e->c);
        else if (e->kind == N_BUILTIN)
            (void)builtin(g, e);
        else
            cg_error(g, e->file, e->line, "internal error: void expression");
        return;
    }
    if (e->ety != NULL && (is_struct_union(e->ety) || e->ety->kind == TY_ARRAY)) {
        g->addr_node = e; /* nothing is read (14k: no access check) */
        (void)lower_address(g, e);
        return;
    }
    (void)lower_rvalue(g, e);
}
