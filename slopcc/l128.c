/*
 * __int128 and unsigned __int128 (14f, docs/slopcc/README.md §14): every operation on
 * an I128 value is lowered here to I64 operations on its two halves, so the back end
 * only moves 128-bit values (load, store, copy, pass, return) and the assembler sees
 * one new instruction, the 64 x 64 -> 128-bit `mulq` (IR_UMULW).
 *
 * ir.c sends every I128 operation here (ir_binop, ir_unop, ir_setcc, ir_brcmp, ir_br,
 * ir_const, ir_ext, ir_trunc), so the rest of the lowering treats __int128 like any
 * other integer type. Values are two's complement in 128 bits; `pair` joins two halves,
 * `trunc` (to I64) and `hi` take them apart.
 *
 *   add, sub     the low halves, then the high halves with the carry or borrow, which
 *                is an unsigned comparison of the low halves (0 or 1);
 *   mul          the full product of the low halves (IR_UMULW) plus the two cross
 *                products in the high half (the low 128 bits are the same for signed
 *                and unsigned operands);
 *   shifts       by the count modulo 128 (a count of 128 or more is undefined, C17
 *                6.5.7p3; the processor's 64-bit shifts mask their count too): 0, below
 *                64 and from 64 on are three cases joined in one result;
 *   comparisons  equality on both halves; an order on the high halves (signed or not
 *                by the type), and on the low halves (unsigned) when those are equal;
 *   division     the unsigned quotient and remainder by restoring binary long division
 *                (one bit of the quotient per step, 128 steps) unless both values fit
 *                in 64 bits, where the processor's `div` does it; a divisor of zero
 *                divides by zero in 64 bits (SIGFPE, as the other integer types do);
 *                signed operands are divided as their magnitudes, the signs applied to
 *                the quotient and remainder afterwards (C17 6.5.5p6). This is emitted
 *                inline: no helper function is called (AGENTS.md §3 forbids libgcc's
 *                __divti3 and friends; D-144 records the choice).
 *
 * Conversions from the floating types truncate toward zero (6.3.1.4p1) through two
 * 64-bit conversions of the value scaled by 2^-64; conversions to them round once, to
 * nearest with ties to even, in integer arithmetic before an exact conversion (see
 * l128_to_float).
 */

#include "ir.h"

static unsigned k64(struct cg *g, int64_t v)
{
    return ir_const(g, IT_I64, v);
}

unsigned l128_pair(struct cg *g, unsigned lo, unsigned hi)
{
    if (lo == 0 || hi == 0)
        return 0;
    return ir_binop(g, IR_PAIR, IT_I128, lo, hi);
}

unsigned l128_const(struct cg *g, uint64_t lo, uint64_t hi)
{
    /* IR emission allocates vregs. Sequence siblings explicitly, high first
     * to preserve the GCC-built compiler's existing dumps. */
    unsigned high = k64(g, (int64_t)hi);

    return l128_pair(g, k64(g, (int64_t)lo), high);
}

unsigned l128_lo(struct cg *g, unsigned v)
{
    if (v == 0)
        return 0;
    return ir_binop(g, IR_TRUNC, IT_I64, v, 0);
}

unsigned l128_hi(struct cg *g, unsigned v)
{
    if (v == 0)
        return 0;
    return ir_binop(g, IR_HI, IT_I64, v, 0);
}

/* An I32 or I64 value extended to 128 bits, signed or not. */
unsigned l128_from(struct cg *g, unsigned v, int sign)
{
    unsigned lo;

    if (v == 0)
        return 0;
    lo = ir_type_of(g, v) == IT_I64 ? v : ir_ext(g, IT_I64, v, 4, sign);
    return l128_pair(g, lo, sign ? ir_binop(g, IR_SAR, IT_I64, lo, k64(g, 63)) : k64(g, 0));
}

/* 1 (I64) if a < b unsigned, else 0: the carry of a subtraction. */
static unsigned below(struct cg *g, unsigned a, unsigned b)
{
    return ir_ext(g, IT_I64, ir_setcc(g, CC_ULT, a, b), 4, 0);
}

static unsigned add128(struct cg *g, unsigned alo, unsigned ahi, unsigned blo, unsigned bhi)
{
    unsigned lo = ir_binop(g, IR_ADD, IT_I64, alo, blo);
    unsigned hi = ir_binop(g, IR_ADD, IT_I64, ahi, bhi);

    return l128_pair(g, lo, ir_binop(g, IR_ADD, IT_I64, hi, below(g, lo, alo)));
}

static unsigned sub128(struct cg *g, unsigned alo, unsigned ahi, unsigned blo, unsigned bhi)
{
    unsigned lo = ir_binop(g, IR_SUB, IT_I64, alo, blo);
    unsigned hi = ir_binop(g, IR_SUB, IT_I64, ahi, bhi);

    return l128_pair(g, lo, ir_binop(g, IR_SUB, IT_I64, hi, below(g, alo, blo)));
}

static unsigned mul128(struct cg *g, unsigned alo, unsigned ahi, unsigned blo, unsigned bhi)
{
    unsigned p = ir_binop(g, IR_UMULW, IT_I128, alo, blo);
    unsigned hi = l128_hi(g, p);

    hi = ir_binop(g, IR_ADD, IT_I64, hi, ir_binop(g, IR_MUL, IT_I64, alo, bhi));
    hi = ir_binop(g, IR_ADD, IT_I64, hi, ir_binop(g, IR_MUL, IT_I64, ahi, blo));
    return l128_pair(g, l128_lo(g, p), hi);
}

/* a shifted by the count n (I64, already reduced modulo 128): op IR_SHL, IR_SHR or
 * IR_SAR. */
static unsigned shift128(struct cg *g, int op, unsigned alo, unsigned ahi, unsigned n)
{
    struct ir_block *zero = ir_block(g), *small = ir_block(g), *big = ir_block(g);
    struct ir_block *nonzero = ir_block(g), *end = ir_block(g);
    unsigned lo = ir_vreg(g, IT_I64), hi = ir_vreg(g, IT_I64);
    unsigned c64 = k64(g, 64), back, x, y;

    ir_brcmp(g, CC_EQ, n, k64(g, 0), zero, nonzero);
    ir_place(g, zero);
    ir_copy_to(g, lo, alo);
    ir_copy_to(g, hi, ahi);
    ir_jmp(g, end);
    ir_place(g, nonzero);
    ir_brcmp(g, CC_ULT, n, c64, small, big);
    ir_place(g, small);
    back = ir_binop(g, IR_SUB, IT_I64, c64, n); /* 1 to 63 */
    if (op == IR_SHL) {
        ir_copy_to(g, lo, ir_binop(g, IR_SHL, IT_I64, alo, n));
        x = ir_binop(g, IR_SHL, IT_I64, ahi, n);
        y = ir_binop(g, IR_SHR, IT_I64, alo, back);
        ir_copy_to(g, hi, ir_binop(g, IR_OR, IT_I64, x, y));
    } else {
        x = ir_binop(g, IR_SHR, IT_I64, alo, n);
        y = ir_binop(g, IR_SHL, IT_I64, ahi, back);
        ir_copy_to(g, lo, ir_binop(g, IR_OR, IT_I64, x, y));
        ir_copy_to(g, hi, ir_binop(g, op, IT_I64, ahi, n));
    }
    ir_jmp(g, end);
    ir_place(g, big);
    x = ir_binop(g, IR_SUB, IT_I64, n, c64); /* 0 to 63 */
    if (op == IR_SHL) {
        ir_copy_to(g, lo, k64(g, 0));
        ir_copy_to(g, hi, ir_binop(g, IR_SHL, IT_I64, alo, x));
    } else {
        ir_copy_to(g, lo, ir_binop(g, op, IT_I64, ahi, x));
        ir_copy_to(g, hi, op == IR_SAR ? ir_binop(g, IR_SAR, IT_I64, ahi, k64(g, 63))
                                       : k64(g, 0));
    }
    ir_place(g, end);
    return l128_pair(g, lo, hi);
}

/* The two's complement negation of the value (lo, hi), as I64 halves in *rlo, *rhi. */
static void neg_halves(struct cg *g, unsigned lo, unsigned hi, unsigned *rlo, unsigned *rhi)
{
    unsigned z = k64(g, 0), v = sub128(g, z, z, lo, hi);

    *rlo = l128_lo(g, v);
    *rhi = l128_hi(g, v);
}

/*
 * Unsigned division of (nlo, nhi) by (dlo, dhi): the quotient and remainder halves in
 * q[0..1] and r[0..1], each a fresh vreg.
 */
static void udivmod(struct cg *g, unsigned nlo, unsigned nhi, unsigned dlo, unsigned dhi,
                    unsigned *q, unsigned *r)
{
    struct ir_block *fast = ir_block(g), *slow = ir_block(g), *t1 = ir_block(g);
    struct ir_block *loop = ir_block(g), *sub = ir_block(g), *next = ir_block(g);
    struct ir_block *cmp = ir_block(g), *cmplo = ir_block(g), *end = ir_block(g);
    unsigned z = k64(g, 0), one = k64(g, 1), c63 = k64(g, 63);
    unsigned qlo = ir_vreg(g, IT_I64), qhi = ir_vreg(g, IT_I64);
    unsigned rlo = ir_vreg(g, IT_I64), rhi = ir_vreg(g, IT_I64), i = ir_vreg(g, IT_I64);
    unsigned top, out, x, d;

    /* both in 64 bits (or a zero divisor, which then faults in `div`) */
    ir_brcmp(g, CC_EQ, dhi, z, t1, slow);
    ir_place(g, t1);
    {
        struct ir_block *t2 = ir_block(g);

        ir_brcmp(g, CC_EQ, nhi, z, fast, t2);
        ir_place(g, t2);
        ir_brcmp(g, CC_EQ, dlo, z, fast, slow);
    }
    ir_place(g, fast);
    ir_copy_to(g, qlo, ir_binop(g, IR_UDIV, IT_I64, nlo, dlo));
    ir_copy_to(g, qhi, z);
    ir_copy_to(g, rlo, ir_binop(g, IR_UREM, IT_I64, nlo, dlo));
    ir_copy_to(g, rhi, z);
    ir_jmp(g, end);
    /* the long division: q holds the dividend and shifts the quotient in from the
     * right, one bit per step; r collects the bits shifted out of it */
    ir_place(g, slow);
    ir_copy_to(g, qlo, nlo);
    ir_copy_to(g, qhi, nhi);
    ir_copy_to(g, rlo, z);
    ir_copy_to(g, rhi, z);
    ir_copy_to(g, i, k64(g, 128));
    ir_place(g, loop);
    top = ir_binop(g, IR_SHR, IT_I64, qhi, c63);
    out = ir_binop(g, IR_SHR, IT_I64, rhi, c63); /* the bit leaving r: r >= 2^128 */
    x = ir_binop(g, IR_SHL, IT_I64, rhi, one);
    ir_copy_to(g, rhi, ir_binop(g, IR_OR, IT_I64, x, ir_binop(g, IR_SHR, IT_I64, rlo, c63)));
    x = ir_binop(g, IR_SHL, IT_I64, rlo, one);
    ir_copy_to(g, rlo, ir_binop(g, IR_OR, IT_I64, x, top));
    x = ir_binop(g, IR_SHL, IT_I64, qhi, one);
    ir_copy_to(g, qhi, ir_binop(g, IR_OR, IT_I64, x, ir_binop(g, IR_SHR, IT_I64, qlo, c63)));
    ir_copy_to(g, qlo, ir_binop(g, IR_SHL, IT_I64, qlo, one));
    /* r >= d: r overflowed, or its high half is above d's, or equal with the low
     * half at least d's */
    ir_brcmp(g, CC_NE, out, z, sub, cmp);
    ir_place(g, cmp);
    {
        struct ir_block *eq = ir_block(g);

        ir_brcmp(g, CC_UGT, rhi, dhi, sub, eq);
        ir_place(g, eq);
        ir_brcmp(g, CC_EQ, rhi, dhi, cmplo, next);
    }
    ir_place(g, cmplo);
    ir_brcmp(g, CC_UGE, rlo, dlo, sub, next);
    ir_place(g, sub);
    d = sub128(g, rlo, rhi, dlo, dhi);
    ir_copy_to(g, rlo, l128_lo(g, d));
    ir_copy_to(g, rhi, l128_hi(g, d));
    ir_copy_to(g, qlo, ir_binop(g, IR_OR, IT_I64, qlo, one));
    ir_place(g, next);
    ir_copy_to(g, i, ir_binop(g, IR_SUB, IT_I64, i, one));
    ir_brcmp(g, CC_NE, i, z, loop, end);
    ir_place(g, end);
    q[0] = qlo;
    q[1] = qhi;
    r[0] = rlo;
    r[1] = rhi;
}

/* The magnitude of the signed value (lo, hi) into m[0..1], and its sign (I64: 1 if
 * negative) as the result. */
static unsigned magnitude(struct cg *g, unsigned lo, unsigned hi, unsigned *m)
{
    struct ir_block *neg = ir_block(g), *end = ir_block(g);
    unsigned sign = ir_binop(g, IR_SHR, IT_I64, hi, k64(g, 63)), nlo, nhi;

    m[0] = ir_vreg(g, IT_I64);
    m[1] = ir_vreg(g, IT_I64);
    ir_copy_to(g, m[0], lo);
    ir_copy_to(g, m[1], hi);
    ir_brcmp(g, CC_NE, sign, k64(g, 0), neg, end);
    ir_place(g, neg);
    neg_halves(g, lo, hi, &nlo, &nhi);
    ir_copy_to(g, m[0], nlo);
    ir_copy_to(g, m[1], nhi);
    ir_place(g, end);
    return sign;
}

/* (lo, hi) negated when sign (I64, 0 or 1) is 1. */
static unsigned apply_sign(struct cg *g, unsigned lo, unsigned hi, unsigned sign)
{
    struct ir_block *neg = ir_block(g), *end = ir_block(g);
    unsigned r = ir_vreg(g, IT_I128), nlo, nhi;

    ir_copy_to(g, r, l128_pair(g, lo, hi));
    ir_brcmp(g, CC_NE, sign, k64(g, 0), neg, end);
    ir_place(g, neg);
    neg_halves(g, lo, hi, &nlo, &nhi);
    ir_copy_to(g, r, l128_pair(g, nlo, nhi));
    ir_place(g, end);
    return r;
}

static unsigned divide(struct cg *g, int op, unsigned alo, unsigned ahi, unsigned blo,
                       unsigned bhi)
{
    unsigned q[2], r[2], ma[2], mb[2], sa, sb;

    if (op == IR_UDIV || op == IR_UREM) {
        udivmod(g, alo, ahi, blo, bhi, q, r);
        return op == IR_UDIV ? l128_pair(g, q[0], q[1]) : l128_pair(g, r[0], r[1]);
    }
    sa = magnitude(g, alo, ahi, ma);
    sb = magnitude(g, blo, bhi, mb);
    udivmod(g, ma[0], ma[1], mb[0], mb[1], q, r);
    if (op == IR_SDIV)
        return apply_sign(g, q[0], q[1], ir_binop(g, IR_XOR, IT_I64, sa, sb));
    return apply_sign(g, r[0], r[1], sa); /* the remainder has the dividend's sign */
}

/* add sub mul sdiv udiv srem urem and or xor shl sar shr on two I128 values (a shift
 * count b is I128 too, as lower_convert gives it the left operand's type). */
unsigned l128_binop(struct cg *g, int op, unsigned a, unsigned b)
{
    unsigned alo, ahi, blo, bhi;

    if (a == 0 || b == 0 || g->failed)
        return 0;
    alo = l128_lo(g, a);
    ahi = l128_hi(g, a);
    blo = l128_lo(g, b);
    switch (op) {
    case IR_SHL: case IR_SAR: case IR_SHR:
        return shift128(g, op, alo, ahi, ir_binop(g, IR_AND, IT_I64, blo, k64(g, 127)));
    default:
        break;
    }
    bhi = l128_hi(g, b);
    switch (op) {
    case IR_ADD: return add128(g, alo, ahi, blo, bhi);
    case IR_SUB: return sub128(g, alo, ahi, blo, bhi);
    case IR_MUL: return mul128(g, alo, ahi, blo, bhi);
    case IR_AND: case IR_OR: case IR_XOR:
        ahi = ir_binop(g, op, IT_I64, ahi, bhi);
        return l128_pair(g, ir_binop(g, op, IT_I64, alo, blo), ahi);
    case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
        return divide(g, op, alo, ahi, blo, bhi);
    default:
        cg_error(g, g->lfile, g->lline, "internal error: __int128 operation %s",
                 ir_op_name(op));
        return 0;
    }
}

unsigned l128_unop(struct cg *g, int op, unsigned a)
{
    unsigned lo, hi;

    if (a == 0 || g->failed)
        return 0;
    lo = l128_lo(g, a);
    hi = l128_hi(g, a);
    if (op == IR_NOT) {
        hi = ir_unop(g, IR_NOT, IT_I64, hi);
        return l128_pair(g, ir_unop(g, IR_NOT, IT_I64, lo), hi);
    }
    if (op == IR_NEG) {
        unsigned z = k64(g, 0);

        return sub128(g, z, z, lo, hi);
    }
    cg_error(g, g->lfile, g->lline, "internal error: __int128 operation %s", ir_op_name(op));
    return 0;
}

/* The unsigned condition of cc for the low halves (equal high halves). */
static int low_cc(int cc)
{
    switch (cc) {
    case CC_LT: return CC_ULT;
    case CC_LE: return CC_ULE;
    case CC_GT: return CC_UGT;
    case CC_GE: return CC_UGE;
    default: return cc;
    }
}

/* The strict condition the high halves decide when they differ. */
static int high_cc(int cc)
{
    switch (cc) {
    case CC_LE: return CC_LT;
    case CC_GE: return CC_GT;
    case CC_ULE: return CC_ULT;
    case CC_UGE: return CC_UGT;
    default: return cc;
    }
}

void l128_brcmp(struct cg *g, int cc, unsigned a, unsigned b, struct ir_block *t,
                struct ir_block *f)
{
    unsigned alo, ahi, blo, bhi;
    struct ir_block *same;

    if (a == 0 || b == 0 || g->failed)
        return;
    alo = l128_lo(g, a);
    ahi = l128_hi(g, a);
    blo = l128_lo(g, b);
    bhi = l128_hi(g, b);
    if (cc == CC_EQ || cc == CC_NE) {
        unsigned x = ir_binop(g, IR_XOR, IT_I64, alo, blo);
        unsigned y = ir_binop(g, IR_XOR, IT_I64, ahi, bhi);

        unsigned zero = k64(g, 0);

        ir_brcmp(g, cc, ir_binop(g, IR_OR, IT_I64, x, y), zero, t, f);
        return;
    }
    same = ir_block(g);
    {
        struct ir_block *differ = ir_block(g);

        ir_brcmp(g, CC_EQ, ahi, bhi, same, differ);
        ir_place(g, differ);
        ir_brcmp(g, high_cc(cc), ahi, bhi, t, f);
    }
    ir_place(g, same);
    ir_brcmp(g, low_cc(cc), alo, blo, t, f);
}

unsigned l128_setcc(struct cg *g, int cc, unsigned a, unsigned b)
{
    struct ir_block *t = ir_block(g), *f = ir_block(g), *end = ir_block(g);
    unsigned r = ir_vreg(g, IT_I32);

    l128_brcmp(g, cc, a, b, t, f);
    ir_place(g, t);
    ir_copy_to(g, r, ir_const(g, IT_I32, 1));
    ir_jmp(g, end);
    ir_place(g, f);
    ir_copy_to(g, r, ir_const(g, IT_I32, 0));
    ir_place(g, end);
    return r;
}

/* ------------------------------------------------------------- conversions */

/* The floating constant 2^e (e from -64 to 127) of IR type tt, by its bits. */
static unsigned pow2(struct cg *g, int tt, int e)
{
    if (tt == IT_F32)
        return ir_fconst(g, tt, (uint64_t)(127 + e) << 23, 0);
    if (tt == IT_F64)
        return ir_fconst(g, tt, (uint64_t)(1023 + e) << 52, 0);
    return ir_fconst(g, tt, (uint64_t)1 << 63, (uint64_t)(16383 + e));
}

/* 2^s for a run-time s (I64, 0 to 127) as a value of type tt: its exponent field
 * built as an integer and read back as the floating type through a frame slot. */
static unsigned pow2_var(struct cg *g, int tt, unsigned s)
{
    struct ir_mem m;
    unsigned e;

    m.base = MB_FRAME;
    m.v = ir_slot(g, 16, 16, NULL);
    m.sym = NULL;
    m.off = 0;
    if (m.v == 0)
        return 0;
    if (tt == IT_F32) {
        unsigned shift = k64(g, 23);

        e = ir_binop(g, IR_SHL, IT_I64, ir_binop(g, IR_ADD, IT_I64, s, k64(g, 127)), shift);
        ir_store(g, &m, ir_trunc(g, e), 4, 0);
        return ir_load(g, tt, &m, 4, 0, 0);
    }
    if (tt == IT_F64) {
        unsigned shift = k64(g, 52);

        e = ir_binop(g, IR_SHL, IT_I64, ir_binop(g, IR_ADD, IT_I64, s, k64(g, 1023)), shift);
        ir_store(g, &m, e, 8, 0);
        return ir_load(g, tt, &m, 8, 0, 0);
    }
    ir_store(g, &m, k64(g, INT64_MIN), 8, 0);
    m.off = 8;
    e = ir_binop(g, IR_ADD, IT_I64, s, k64(g, 16383));
    ir_store(g, &m, ir_trunc(g, e), 2, 0);
    m.off = 0;
    return ir_load(g, tt, &m, 10, 0, 0);
}

/* An unsigned 64-bit value converted exactly to tt (it has at most as many significant
 * bits as tt's significand, or is converted with tt's rounding: the caller decides). */
static unsigned u64_to_float(struct cg *g, unsigned v, int tt)
{
    return lower_convert(g, v, g->s->basic[TY_ULONG],
                         g->s->basic[tt == IT_F32 ? TY_FLOAT : tt == IT_F64 ? TY_DOUBLE
                                                                            : TY_LDOUBLE]);
}

/*
 * An I128 value converted to floating type tt (6.3.1.4p2, rounded to nearest with ties
 * to even). A value that fits in 64 bits is converted as an unsigned long (correctly
 * rounded already). A larger one is rounded in integer arithmetic to p significant bits
 * (24, 53 or 64, tt's precision): with n its bit length and s = n - p, the top p bits
 * v = x >> s are incremented when the bits shifted out are more than half of 2^s, or
 * exactly half and v is odd; then v (at most 2^p, exact in tt) is converted and scaled
 * by 2^s, exactly. A negative signed value is converted as its magnitude and negated.
 */
unsigned l128_to_float(struct cg *g, unsigned x, int sign, int tt)
{
    struct ir_block *small = ir_block(g), *large = ir_block(g), *end = ir_block(g);
    struct ir_block *up = ir_block(g), *noup = ir_block(g), *chk = ir_block(g);
    unsigned m[2], neg = 0, r = ir_vreg(g, tt), lo, hi, n, s, v, rest, half, z = k64(g, 0);
    int prec = tt == IT_F32 ? 24 : tt == IT_F64 ? 53 : 64;

    if (x == 0 || g->failed)
        return 0;
    lo = l128_lo(g, x);
    hi = l128_hi(g, x);
    if (sign) {
        neg = magnitude(g, lo, hi, m);
        lo = m[0];
        hi = m[1];
    }
    ir_brcmp(g, CC_EQ, hi, z, small, large);
    ir_place(g, small);
    ir_copy_to(g, r, u64_to_float(g, lo, tt));
    ir_jmp(g, end);
    ir_place(g, large);
    /* n = 128 - clz(hi) - 64 + 64 = 128 - clz128 */
    unsigned leading = ir_ext(g, IT_I64, ir_unop(g, IR_CLZ, IT_I32, hi), 4, 0);
    n = ir_binop(g, IR_SUB, IT_I64, k64(g, 128), leading);
    s = ir_binop(g, IR_SUB, IT_I64, n, k64(g, prec)); /* 1 to 104 */
    v = l128_lo(g, shift128(g, IR_SHR, lo, hi, s));
    /* the bits shifted out, x & (2^s - 1), and half = 2^(s-1), as 128-bit values */
    {
        unsigned bit = shift128(g, IR_SHL, k64(g, 1), z, s);
        unsigned one = k64(g, 1);
        unsigned bit_hi = l128_hi(g, bit);
        unsigned mask = sub128(g, l128_lo(g, bit), bit_hi, one, z);
        unsigned rest_hi = ir_binop(g, IR_AND, IT_I64, hi, l128_hi(g, mask));
        unsigned rest_lo = ir_binop(g, IR_AND, IT_I64, lo, l128_lo(g, mask));

        rest = l128_pair(g, rest_lo, rest_hi);
        unsigned shift = ir_binop(g, IR_SUB, IT_I64, s, k64(g, 1));
        half = shift128(g, IR_SHL, k64(g, 1), z, shift);
    }
    {
        unsigned vv = ir_vreg(g, IT_I64), ss = ir_vreg(g, IT_I64);
        struct ir_block *tie = ir_block(g);

        ir_copy_to(g, vv, v);
        ir_copy_to(g, ss, s);
        l128_brcmp(g, CC_UGT, rest, half, up, chk);
        ir_place(g, chk);
        l128_brcmp(g, CC_EQ, rest, half, tie, noup);
        ir_place(g, tie);
        ir_brcmp(g, CC_NE, ir_binop(g, IR_AND, IT_I64, v, k64(g, 1)), z, up, noup);
        ir_place(g, up);
        ir_copy_to(g, vv, ir_binop(g, IR_ADD, IT_I64, v, k64(g, 1)));
        {
            /* 2^64 - 1 + 1 wraps (only for p = 64): 2^63, one more bit of scale */
            struct ir_block *wrap = ir_block(g);

            ir_brcmp(g, CC_EQ, vv, z, wrap, noup);
            ir_place(g, wrap);
            ir_copy_to(g, vv, k64(g, INT64_MIN));
            ir_copy_to(g, ss, ir_binop(g, IR_ADD, IT_I64, s, k64(g, 1)));
        }
        ir_place(g, noup);
        unsigned scale = pow2_var(g, tt, ss);
        ir_copy_to(g, r, ir_binop(g, IR_MUL, tt, u64_to_float(g, vv, tt), scale));
    }
    ir_place(g, end);
    if (sign) {
        struct ir_block *ng = ir_block(g), *done = ir_block(g);

        ir_brcmp(g, CC_NE, neg, z, ng, done);
        ir_place(g, ng);
        ir_copy_to(g, r, ir_unop(g, IR_NEG, tt, r));
        ir_place(g, done);
    }
    return r;
}

/*
 * A floating value converted to I128, truncated toward zero (6.3.1.4p1; a value out of
 * the type's range is undefined, 14k). Its magnitude y (below 2^128) is split: hi =
 * trunc(y * 2^-64) and lo = trunc(y - hi * 2^64), both exact in the floating type
 * (scaling by a power of two is exact, hi has no more significant bits than y, and the
 * subtraction removes y's top bits), each converted as an unsigned long.
 */
unsigned l128_from_float(struct cg *g, unsigned v, int sign)
{
    int ft = ir_type_of(g, v);
    struct type *ul = g->s->basic[TY_ULONG];
    struct type *fty = g->s->basic[ft == IT_F32 ? TY_FLOAT : ft == IT_F64 ? TY_DOUBLE
                                                                          : TY_LDOUBLE];
    struct ir_block *neg = ir_block(g), *pos = ir_block(g);
    unsigned y = ir_vreg(g, ft), isneg = ir_vreg(g, IT_I64), hi, lo, h;

    if (v == 0 || g->failed)
        return 0;
    ir_copy_to(g, y, v);
    ir_copy_to(g, isneg, k64(g, 0));
    if (sign) {
        ir_brcmp(g, CC_LT, v, ir_fconst(g, ft, 0, 0), neg, pos);
        ir_place(g, neg);
        ir_copy_to(g, y, ir_unop(g, IR_NEG, ft, v));
        ir_copy_to(g, isneg, k64(g, 1));
        ir_place(g, pos);
    }
    h = ir_binop(g, IR_MUL, ft, y, pow2(g, ft, -64));
    hi = lower_convert(g, h, fty, ul);
    unsigned scale = pow2(g, ft, 64);
    h = ir_binop(g, IR_MUL, ft, lower_convert(g, hi, ul, fty), scale);
    lo = lower_convert(g, ir_binop(g, IR_SUB, ft, y, h), fty, ul);
    if (!sign)
        return l128_pair(g, lo, hi);
    return apply_sign(g, lo, hi, isneg);
}
