/*
 * The checks that trap on undefined behaviour (14k, docs/slopcc/README.md §16, D-150):
 * what the project's UBSAN_FLAGS (`-fsanitize=undefined,float-cast-overflow
 * -fsanitize-trap=all`) ask of GCC, written from C17 and GCC's documentation of each
 * check. There is no runtime library: a check that fails stops the program with the
 * trap instruction GCC's -fsanitize-trap uses (ud2, SIGILL).
 *
 * Each check is lowered at the operation it guards, in the IR (README §16):
 *
 *   - most checks compare the operands and branch to the function's trap block, a block
 *     holding only `trap`, laid out after the function's last block (chk_require); the
 *     block where the operation is defined follows the check, so the code that runs
 *     when nothing is wrong has one compare and one conditional jump per test;
 *   - signed `+`, `-`, `*` and unary `-` in 32 and 64 bits carry `trapv`: the back end
 *     follows the instruction with `jo` to the trap block (the processor's overflow
 *     flag is exactly the signed overflow of the operation); 128-bit ones are tested on
 *     the halves (chk_signed_op);
 *   - `__builtin_unreachable` is `trap` itself (chk_trap_here).
 *
 * A check is exact about C17 (no trap where the behaviour is defined; README §16 lists
 * what each check covers and where GCC differs) and costs nothing where the operands
 * are constants that make it hold. The lowering calls these functions only when
 * chk_on() says the check is selected.
 */

#include "ir.h"

int chk_on(const struct cg *g, unsigned what)
{
    return (g->sanitize & what) != 0 && !g->unchecked;
}

/* The trap block of the function being lowered, made when the first check needs it and
 * placed at the end by chk_finish(). */
static struct ir_block *trap_block(struct cg *g)
{
    if (g->trap == NULL)
        g->trap = ir_block(g);
    return g->trap;
}

/* Continues when `a cc b` holds (for floating operands an unordered pair does not
 * hold), else traps. */
void chk_require(struct cg *g, int cc, unsigned a, unsigned b)
{
    struct ir_block *ok, *trap;

    if (a == 0 || b == 0 || g->failed)
        return;
    trap = trap_block(g);
    ok = ir_block(g);
    if (trap == NULL || ok == NULL)
        return;
    ir_brcmp(g, cc, a, b, ok, trap);
    ir_place(g, ok);
}

/* Traps here (__builtin_unreachable reached). */
void chk_trap_here(struct cg *g)
{
    (void)ir_ins(g, IR_TRAP, IT_NONE);
}

/* At the end of a function: lays out its trap block, if a check made one. */
void chk_finish(struct cg *g)
{
    if (g->trap == NULL || g->failed)
        return;
    ir_place(g, g->trap);
    chk_trap_here(g);
    g->trap = NULL;
}

static int type_signed(const struct type *t)
{
    return is_integer(t) && t->kind != TY_BOOL && is_signed_kind(int_kind(t));
}

static unsigned width_of(int it)
{
    return it == IT_I32 ? 32 : it == IT_I64 ? 64 : 128;
}

/* The most negative value of IR type it (a signed integer type of its width). */
static unsigned min_value(struct cg *g, int it)
{
    if (it == IT_I128)
        return l128_const(g, 0, (uint64_t)1 << 63);
    return ir_const(g, it, it == IT_I32 ? INT32_MIN : INT64_MIN);
}

/* ---------------------------------------------------------- integer arithmetic */

/* The sign bit of a 128-bit value as a branch: to `neg` when x < 0, else to `pos`. */
static void branch_sign128(struct cg *g, unsigned x, struct ir_block *neg, struct ir_block *pos)
{
    unsigned zero = ir_const(g, IT_I64, 0);

    ir_brcmp(g, CC_LT, l128_hi(g, x), zero, neg, pos);
}

/* Traps when the 128-bit value x is negative (its sign bit set). */
static void require_nonneg128(struct cg *g, unsigned x)
{
    unsigned zero = ir_const(g, IT_I64, 0);

    chk_require(g, CC_GE, l128_hi(g, x), zero);
}

/* |x| of a signed 128-bit value as an unsigned one (|MIN| = 2^127 is exact). */
static unsigned magnitude128(struct cg *g, unsigned x)
{
    struct ir_block *neg = ir_block(g), *end = ir_block(g);
    unsigned m = ir_vreg(g, IT_I128);

    ir_copy_to(g, m, x);
    branch_sign128(g, x, neg, end);
    ir_place(g, neg);
    ir_copy_to(g, m, ir_unop(g, IR_NEG, IT_I128, x));
    ir_place(g, end);
    return m;
}

/*
 * Traps unless the product of two signed 128-bit values fits (C17 6.5p5). With A and B
 * the magnitudes (halves a1:a0, b1:b0) the exact product is below 2^256; it fits when
 * it is at most 2^127 - 1, or 2^127 for a negative result. If both high halves are
 * nonzero it is at least 2^128; otherwise, with b1 = 0 after a swap, it is
 * (a1 * b0) * 2^64 + a0 * b0, whose part above 128 bits must be zero.
 */
static void require_mul128(struct cg *g, unsigned a, unsigned b)
{
    unsigned ma = magnitude128(g, a), mb = magnitude128(g, b);
    unsigned zero = ir_const(g, IT_I64, 0), hi_a = l128_hi(g, ma), hi_b = l128_hi(g, mb);
    unsigned big = ir_vreg(g, IT_I64), small = ir_vreg(g, IT_I128), cross, low, top;
    struct ir_block *swap = ir_block(g), *go = ir_block(g), *trap = trap_block(g);
    struct ir_block *one = ir_block(g);

    if (trap == NULL || g->failed)
        return;
    /* not both high halves nonzero */
    ir_brcmp(g, CC_EQ, hi_a, zero, one, swap);
    ir_place(g, swap);
    chk_require(g, CC_EQ, hi_b, zero);
    /* here hi_b == 0 or the jump from `one` (hi_a == 0): take the operand with the
     * nonzero (or zero) high half as `small`, the other's low half as `big` */
    ir_copy_to(g, small, ma);
    ir_copy_to(g, big, l128_lo(g, mb));
    ir_jmp(g, go);
    ir_place(g, one);
    ir_copy_to(g, small, mb);
    ir_copy_to(g, big, l128_lo(g, ma));
    ir_place(g, go);
    /* small * big, small of 128 bits and big of 64 */
    cross = ir_binop(g, IR_UMULW, IT_I128, l128_hi(g, small), big);
    chk_require(g, CC_EQ, l128_hi(g, cross), zero);
    low = ir_binop(g, IR_UMULW, IT_I128, l128_lo(g, small), big);
    unsigned low_hi = l128_hi(g, low);
    top = ir_binop(g, IR_ADD, IT_I64, l128_lo(g, cross), low_hi);
    chk_require(g, CC_UGE, top, l128_lo(g, cross)); /* no carry out of 128 bits */
    /* the product top:lo(low) against 2^127 - 1, plus 1 when the operands' signs
     * differ (the result is negative; a zero product is below either limit) */
    {
        unsigned b_hi = l128_hi(g, b);
        unsigned negative = ir_binop(g, IR_XOR, IT_I64, l128_hi(g, a), b_hi);
        unsigned sign = ir_binop(g, IR_SHR, IT_I64, negative, ir_const(g, IT_I64, 63));
        unsigned prod = l128_pair(g, l128_lo(g, low), top);
        unsigned extra = l128_pair(g, sign, ir_const(g, IT_I64, 0));
        unsigned max = l128_const(g, UINT64_MAX, INT64_MAX);
        unsigned limit = ir_binop(g, IR_ADD, IT_I128, max, extra);

        chk_require(g, CC_ULE, prod, limit);
    }
}

/*
 * A signed `+`, `-`, `*` (op) or unary `-` (op IR_NEG, b 0) in IR type it that traps
 * when the result does not fit (C17 6.5p5). 32 and 64 bits: the operation marked trapv;
 * 128 bits: the operation, then a test on the operands and the result.
 */
unsigned chk_signed_op(struct cg *g, int op, int it, unsigned a, unsigned b)
{
    unsigned r, changed;

    if (a == 0 || (op != IR_NEG && b == 0) || g->failed)
        return 0;
    if (it != IT_I128) {
        struct ir_block *trap = trap_block(g);
        unsigned d = ir_vreg(g, it);
        struct ir_ins *i = ir_ins(g, op, it);

        if (i == NULL || trap == NULL)
            return 0;
        i->dst = d;
        i->a = a;
        i->b = op == IR_NEG ? 0 : b;
        i->trapv = 1;
        i->t = trap;
        return d;
    }
    switch (op) {
    case IR_NEG: /* only -MIN does not fit */
        chk_require(g, CC_NE, a, min_value(g, it));
        return ir_unop(g, IR_NEG, it, a);
    case IR_ADD: /* overflow: a and b of one sign, the result of the other */
        r = ir_binop(g, IR_ADD, it, a, b);
        changed = ir_binop(g, IR_XOR, it, b, r);
        require_nonneg128(g, ir_binop(g, IR_AND, it, ir_binop(g, IR_XOR, it, a, r), changed));
        return r;
    case IR_SUB: /* overflow: a and b of different signs, the result's not a's */
        r = ir_binop(g, IR_SUB, it, a, b);
        changed = ir_binop(g, IR_XOR, it, a, r);
        require_nonneg128(g, ir_binop(g, IR_AND, it, ir_binop(g, IR_XOR, it, a, b), changed));
        return r;
    default:
        require_mul128(g, a, b);
        return ir_binop(g, IR_MUL, it, a, b);
    }
}

/* Before a / b or a % b (op IR_SDIV, IR_UDIV, IR_SREM, IR_UREM): traps when b is 0
 * (C17 6.5.5p5) and, signed, when the quotient is not representable: MIN / -1, which
 * makes MIN % -1 undefined too (6.5.5p6). */
void chk_divide(struct cg *g, int op, unsigned a, unsigned b)
{
    int it = ir_type_of(g, b);

    if (a == 0 || b == 0 || g->failed)
        return;
    chk_require(g, CC_NE, b, ir_const(g, it, 0));
    if (op == IR_SDIV || op == IR_SREM) {
        struct ir_block *minus1 = ir_block(g), *ok = ir_block(g), *trap = trap_block(g);

        if (trap == NULL || g->failed)
            return;
        ir_brcmp(g, CC_EQ, b, ir_const(g, it, -1), minus1, ok);
        ir_place(g, minus1);
        ir_brcmp(g, CC_EQ, a, min_value(g, it), trap, ok);
        ir_place(g, ok);
    }
}

/*
 * Before a << count, a >> count (op IR_SHL, IR_SAR, IR_SHR) in IR type it (the promoted
 * left operand's), with the count's value as it is in its own promoted type ct (C17
 * 6.5.7p3: undefined if negative or not below the width; the count is not converted to
 * the left operand's type, so `x << 4294967296L` is tested on its real value). For a
 * signed left operand of `<<` (6.5.7p4): undefined unless a is not negative and
 * a * 2^count is representable, i.e. the bits of a from bit (width - 1 - count) up are
 * all zero. cn is the count's node: a constant count in range needs no test;
 * left_signed: the left operand's type is signed.
 */
void chk_shift(struct cg *g, int op, int it, unsigned a, unsigned count,
               const struct type *ct, const struct node *cn, int left_signed)
{
    unsigned w = width_of(it), ut;
    int cit = ir_type_of(g, count), known = 0;
    int64_t k = 0;

    if (a == 0 || count == 0 || g->failed)
        return;
    if (cn != NULL && is_folded(cn)) {
        struct cint v = node_value(cn);

        if (v.hi == 0 && v.lo < w) { /* also in range for a signed count: not negative */
            known = 1;
            k = (int64_t)v.lo;
        }
    }
    if (!known)
        chk_require(g, CC_ULT, count, ir_const(g, cit, (int64_t)w)); /* negative: huge */
    if (op != IR_SHL || !left_signed)
        return;
    /* the shift that leaves the bits from (w - 1 - count) up */
    if (known) {
        ut = ir_const(g, it, (int64_t)(w - 1) - k);
    } else {
        const struct type *u = g->s->basic[it == IT_I32 ? TY_UINT : it == IT_I64 ? TY_ULONG
                                                                 : TY_UINT128];
        unsigned c = lower_convert(g, count, ct, u);

        ut = ir_binop(g, IR_SUB, it, ir_const(g, it, (int64_t)w - 1), c);
    }
    unsigned zero = ir_const(g, it, 0);
    chk_require(g, CC_EQ, ir_binop(g, IR_SHR, it, a, ut), zero);
}

/* ------------------------------------------------------- floating to integer */

/*
 * The floating constant +-2^k (plus_one: -(2^k + 1), which the caller asks for only
 * where it is exact, k < 64) in floating IR type ft, computed with sfval.c's exact
 * arithmetic (2^127 at most from an integer, doubled up to 2^k). 2^k beyond the format's
 * range rounds to infinity, which still bounds every finite value.
 */
static unsigned pow2_const(struct cg *g, int ft, unsigned k, int plus_one, int neg)
{
    int kind = ft == IT_F32 ? TY_FLOAT : ft == IT_F64 ? TY_DOUBLE : TY_LDOUBLE;
    unsigned e = k > 127 ? 127 : k;
    struct cint c = {0, 0}, two = {2, 0};
    struct fval v, f2;
    uint64_t lo, hi;

    if (e < 64)
        c.lo = (uint64_t)1 << e;
    else
        c.hi = (uint64_t)1 << (e - 64);
    if (plus_one)
        c.lo += 1;              /* e < 64: no carry */
    if (fv_from_int(c, 0, kind, &v) != 0 || fv_from_int(two, 0, kind, &f2) != 0) {
        cg_error(g, g->lfile, g->lline, "internal error: floating bound of 2^%u", k);
        return 0;
    }
    for (; e < k; e++)
        if (fv_arith(P_STAR, v, f2, &v) != 0) {
            cg_error(g, g->lfile, g->lline, "internal error: floating bound of 2^%u", k);
            return 0;
        }
    if (neg)
        v = fv_negate(v);
    fv_encode(v, &lo, &hi);
    return ir_fconst(g, ft, lo, hi);
}

/*
 * Before a floating value v is converted to an integer type of `bits` bits (C17
 * 6.3.1.4p1): traps unless its integral part is representable, i.e. for a signed type
 * -2^(bits-1) - 1 < v < 2^(bits-1), for an unsigned one -1 < v < 2^bits; a NaN fails
 * both. -2^(bits-1) - 1 is exact in the format when bits is at most its precision (24,
 * 53, 64); otherwise no value lies strictly between it and -2^(bits-1), which then is
 * the bound itself (v >= -2^(bits-1)).
 */
void chk_float_range(struct cg *g, unsigned v, unsigned bits, int is_signed)
{
    int ft = ir_type_of(g, v);
    unsigned prec = ft == IT_F32 ? 24 : ft == IT_F64 ? 53 : 64;

    if (v == 0 || g->failed || bits == 0)
        return;
    if (is_signed) {
        if (bits <= prec)
            chk_require(g, CC_GT, v, pow2_const(g, ft, bits - 1, 1, 1));
        else
            chk_require(g, CC_GE, v, pow2_const(g, ft, bits - 1, 0, 1));
        chk_require(g, CC_LT, v, pow2_const(g, ft, bits - 1, 0, 0));
    } else {
        chk_require(g, CC_GT, v, pow2_const(g, ft, 0, 0, 1));
        chk_require(g, CC_LT, v, pow2_const(g, ft, bits, 0, 0));
    }
}

/* Before the floating value v is converted to the integer type `to`. Never _Bool, which
 * takes every value (6.3.1.2): lower_convert() makes that conversion a comparison
 * before it gets here. */
void chk_float_to_int(struct cg *g, unsigned v, const struct type *to)
{
    chk_float_range(g, v, (unsigned)cg_size(to) * 8, type_signed(to));
}

/*
 * The value of x (converted to a bit-field's type ft) for a bit-field of `width` bits:
 * when x converts a floating value, the value must fit the bit-field's own width
 * (6.7.2.1p10: a bit-field has an integer type of its width; 6.3.1.4p1), which is
 * tested before the conversion. Folding to the backing integer type does
 * not prove the narrower range. A _Bool bit-field takes every value.
 */
unsigned chk_field_value(struct cg *g, struct node *x, const struct type *ft, unsigned width)
{
    if (chk_on(g, SAN_FLOAT_CAST) && x->kind == N_CONV && x->ety != NULL &&
        x->a->ety != NULL && is_floating(x->a->ety) && is_integer(x->ety) &&
        ft->kind != TY_BOOL && x->ety->kind != TY_BOOL) {
        unsigned v = lower_rvalue(g, x->a);

        chk_float_range(g, v, width, type_signed(ft));
        return lower_convert_tested(g, v, x->a->ety, x->ety);
    }
    return lower_rvalue(g, x);
}

/* ------------------------------------------------------------------ memory */

/*
 * Before an object of type t is accessed through the pointer value p (C17 6.5.3.2p4:
 * `*p`, `p->m`, `p[i]` as `*(p + i)`): traps when p is a null pointer or not aligned
 * to t's alignment (6.3.2.3p7). A packed structure has alignment 1: no alignment test.
 */
void chk_deref(struct cg *g, unsigned p, const struct type *t)
{
    uint64_t align = type_align(t);

    if (p == 0 || g->failed)
        return;
    chk_require(g, CC_NE, p, ir_const(g, IT_I64, 0));
    if (align > 1) {
        unsigned zero = ir_const(g, IT_I64, 0);

        chk_require(g, CC_EQ, ir_binop(g, IR_AND, IT_I64, p,
                                       ir_const(g, IT_I64, (int64_t)align - 1)), zero);
    }
}

/* After a _Bool object was loaded (its byte zero-extended in v): traps unless it is 0
 * or 1, the only values of _Bool (System V ABI 3.1.2; any other byte is a trap
 * representation, C17 6.2.6.1p5). */
void chk_bool(struct cg *g, unsigned v)
{
    chk_require(g, CC_ULE, v, ir_const(g, IT_I32, 1));
}

/*
 * p + off, a pointer moved by off bytes (a signed 64-bit value, as a pointer and an
 * integer are added, C17 6.5.6p8): traps when the address wraps around, i.e. off >= 0
 * and the result is below p, or off < 0 and it is not below p; no object spans the
 * wrap, so such a sum is undefined. sign: 1 when off is known not to be negative, -1
 * when it is known negative, 0 when not known.
 */
unsigned chk_ptr_add(struct cg *g, unsigned p, unsigned off, int sign)
{
    unsigned r;

    if (p == 0 || off == 0 || g->failed)
        return 0;
    r = ir_binop(g, IR_ADD, IT_I64, p, off);
    if (sign > 0) {
        chk_require(g, CC_UGE, r, p);
    } else if (sign < 0) {
        chk_require(g, CC_ULT, r, p);
    } else {
        struct ir_block *neg = ir_block(g), *pos = ir_block(g), *ok = ir_block(g);
        struct ir_block *trap = trap_block(g);

        if (trap == NULL || g->failed)
            return r;
        ir_brcmp(g, CC_LT, off, ir_const(g, IT_I64, 0), neg, pos);
        ir_place(g, pos);
        ir_brcmp(g, CC_UGE, r, p, ok, trap);
        ir_place(g, neg);
        ir_brcmp(g, CC_ULT, r, p, ok, trap);
        ir_place(g, ok);
    }
    return r;
}

/*
 * Before an array of n elements is indexed by i (the index's value, canonical in its
 * type it): traps unless 0 <= i < n (C17 6.5.6p8), or 0 <= i <= n where only the
 * address is taken (`&a[n]`, one past the end).
 */
void chk_index(struct cg *g, unsigned i, const struct type *it, uint64_t n, int lenient)
{
    int t = ir_type_of(g, i);
    unsigned v = i;

    if (i == 0 || g->failed || n > (uint64_t)INT64_MAX)
        return;
    if (t == IT_I128) {
        unsigned zero = ir_const(g, IT_I64, 0);

        chk_require(g, CC_EQ, l128_hi(g, i), zero);
        v = l128_lo(g, i);
    } else if (t == IT_I32) {
        v = ir_ext(g, IT_I64, i, 4, type_signed(it)); /* negative: huge */
    }
    if (lenient)
        chk_require(g, CC_ULE, v, ir_const(g, IT_I64, (int64_t)n));
    else
        chk_require(g, CC_ULT, v, ir_const(g, IT_I64, (int64_t)n));
}

/*
 * Whether array lvalue a is treated as a flexible array member, whose indexes are not
 * checked (GCC's documentation of -fsanitize=bounds: "flexible array members and
 * flexible array member-like arrays are not instrumented"; with GCC's default
 * -fstrict-flex-arrays=0 every trailing array member is one). As GCC does, a trailing
 * member counts only when the object holding it is reached through a pointer, so that
 * storage may follow it: `p->a`, `(*p).a`, `p[i].a`, and nested trailing members of
 * such an object (`p->s.a`, `p->arr[i].a` with arr trailing); `x.a` of a declared
 * object or of a structure value is checked (D-150 choice).
 */
static int member_trailing(const struct node *m);

static int at_end(const struct node *x)
{
    while (x->kind == N_GENERIC && x->c != NULL)
        x = x->c;
    switch (x->kind) {
    case N_UNARY:
        return x->op == P_STAR;
    case N_INDEX: {
        const struct node *arr = is_pointer(x->a->ety) ? x->a : x->b;

        if (arr->kind != N_CONV || arr->op != CV_DECAY)
            return 1; /* p[i]: an object behind a pointer */
        return at_end(arr->a);
    }
    case N_MEMBER:
        if (!member_trailing(x))
            return 0;
        return x->op == P_ARROW || at_end(x->a);
    default:
        return 0;
    }
}

/* Whether member m is last in what holds it (every member of a union is), also
 * through anonymous structure and union members. */
static int last_in(const struct tag *tag, const struct decl *m)
{
    const struct decl *d, *last = NULL;

    if (tag == NULL)
        return 0;
    for (d = tag->members; d != NULL; d = d->next) {
        if (d->kind != D_MEMBER)
            continue;
        if (tag->kind == TY_UNION &&
            (d == m || (d->name == NULL && is_struct_union(d->type) &&
                        last_in(d->type->tag, m))))
            return 1;
        last = d;
    }
    if (last == NULL || tag->kind == TY_UNION)
        return 0;
    return last == m || (last->name == NULL && is_struct_union(last->type) &&
                         last_in(last->type->tag, m));
}

static int member_trailing(const struct node *m)
{
    const struct type *s = m->op == P_ARROW ? m->a->ety->base : m->a->ety;

    return m->decl != NULL && s != NULL && is_struct_union(s) && last_in(s->tag, m->decl);
}

int chk_flexible(const struct node *a)
{
    while (a->kind == N_GENERIC && a->c != NULL)
        a = a->c;
    if (a->kind != N_MEMBER || !member_trailing(a))
        return 0;
    return a->op == P_ARROW || at_end(a->a);
}
