/*
 * Constant folding and propagation (14l, docs/slopcc/README.md §18, D-148).
 *
 * A vreg with exactly one definition, an IR_CONST, is a known constant wherever it is
 * used (a use before that definition reads an indeterminate value, which may be any
 * value, so the constant is as good as any). An instruction whose operands are all
 * known constants is replaced by an IR_CONST of its result, computed exactly as the
 * processor computes it (x86.c: two's complement wrapping in 32 or 64 bits), and a
 * branch on known constants by a jump; this is repeated until nothing changes, so
 * constants propagate through copies, conversions and promoted variables (opromote.c).
 *
 * Never folded (the operation stays, with its run-time behaviour):
 *  - a division or remainder by zero, and INT_MIN / -1 and INT_MIN % -1 (they raise
 *    SIGFPE at run time);
 *  - a shift by a count outside 0 to width - 1 (x86 masks the count; C leaves it
 *    undefined, and 14k checks it before the shift);
 *  - an addition, subtraction, multiplication or negation marked trapv (14k) whose
 *    result overflows: its trap must still happen; one that does not overflow is folded
 *    and its trap edge disappears with it;
 *  - clz and ctz of 0 (bsr and bsf leave the result undefined);
 *  - anything on __int128 values;
 *  - floating arithmetic (+ - * / and the conversion to an integer), which can round or
 *    raise an exception flag (C17 F.8.4 lets a translator fold only what cannot);
 *    folded are only the operations that are exact and raise no flag: negation (the
 *    sign bit flipped, as x86.c does), a conversion to a wider floating type and a
 *    comparison of values that are zero, normal or infinite (a NaN raises invalid in an
 *    ordered compare and a subnormal the denormal flag), and an integer converted to a
 *    floating type that holds it exactly (D-143's exact arithmetic, sfval.c, decides).
 */

#include "ir.h"

static int known(const struct vinfo *vi, unsigned v, int64_t *val)
{
    const struct ir_ins *d;

    if (v == 0 || vi->ndef[v] != 1)
        return 0;
    d = vi->def[v];
    if (d->op != IR_CONST)
        return 0;
    if (val != NULL)
        *val = d->imm;
    return 1;
}

/* An I32 result is kept sign-extended in imm, as ir_const() does. */
static int64_t norm(int t, uint64_t v)
{
    return t == IT_I32 ? (int64_t)(int32_t)(uint32_t)v : (int64_t)v;
}

static void make_const(struct ir_ins *i, int64_t v, unsigned short hi)
{
    i->op = IR_CONST;
    i->imm = v;
    i->imm_hi = hi;
    i->a = i->b = i->c = 0;
    i->trapv = 0;
    i->t = i->f = NULL;
    i->cc = 0;
    i->size = 0;
    i->sign = 0;
    i->mem.base = MB_NOBASE;
}

static void make_jmp(struct ir_ins *i, struct ir_block *to)
{
    i->op = IR_JMP;
    i->type = IT_NONE;
    i->a = i->b = 0;
    i->t = to;
    i->f = NULL;
    i->cc = 0;
}

static int compare_int(int cc, int t, int64_t a, int64_t b)
{
    uint64_t ua = t == IT_I32 ? (uint32_t)(uint64_t)a : (uint64_t)a;
    uint64_t ub = t == IT_I32 ? (uint32_t)(uint64_t)b : (uint64_t)b;

    switch (cc) {
    case CC_EQ: return a == b;
    case CC_NE: return a != b;
    case CC_LT: return a < b;
    case CC_LE: return a <= b;
    case CC_GT: return a > b;
    case CC_GE: return a >= b;
    case CC_ULT: return ua < ub;
    case CC_ULE: return ua <= ub;
    case CC_UGT: return ua > ub;
    default: return ua >= ub;
    }
}

static int fkind(int t)
{
    return t == IT_F32 ? TY_FLOAT : t == IT_F64 ? TY_DOUBLE : TY_LDOUBLE;
}

/* The constant definition of a floating vreg as an fval, if it is zero, normal or
 * infinite (not a NaN, a subnormal or an x87 unnormal). */
static int known_float(const struct vinfo *vi, unsigned v, int t, struct fval *r)
{
    const struct ir_ins *d;
    uint64_t lo, e, frac;

    if (!known(vi, v, NULL))
        return 0;
    d = vi->def[v];
    lo = (uint64_t)d->imm;
    switch (t) {
    case IT_F32:
        lo &= 0xffffffffu;
        e = (lo >> 23) & 0xff;
        frac = lo & 0x7fffff;
        if ((e == 0 && frac != 0) || (e == 0xff && frac != 0))
            return 0;
        break;
    case IT_F64:
        e = (lo >> 52) & 0x7ff;
        frac = lo & (((uint64_t)1 << 52) - 1);
        if ((e == 0 && frac != 0) || (e == 0x7ff && frac != 0))
            return 0;
        break;
    default:
        e = d->imm_hi & 0x7fffu;
        if (e == 0 ? lo != 0 : (lo >> 63) == 0)
            return 0; /* a subnormal, or a value without the integer bit */
        if (e == 0x7fff && lo != (uint64_t)1 << 63)
            return 0; /* a NaN */
        break;
    }
    *r = fv_decode(fkind(t), lo, d->imm_hi);
    return 1;
}

static int compare_float(int cc, int c)
{
    switch (cc) {
    case CC_EQ: return c == 0;
    case CC_NE: return c != 0;
    case CC_LT: return c < 0;
    case CC_LE: return c <= 0;
    case CC_GT: return c > 0;
    default: return c >= 0;
    }
}

/* The condition a cc b on known operands of type t: 0 or 1, or -1 if not known. */
static int eval_compare(const struct vinfo *vi, int cc, int t, unsigned a, unsigned b)
{
    int64_t x, y;
    struct fval fa, fb;

    if (t == IT_I32 || t == IT_I64)
        return known(vi, a, &x) && known(vi, b, &y) ? compare_int(cc, t, x, y) : -1;
    if (!IT_FLOATING(t) || !known_float(vi, a, t, &fa) || !known_float(vi, b, t, &fb))
        return -1;
    return compare_float(cc, fv_cmp(fa, fb));
}

/* An integer binary operation on known operands: 1 and *r, or 0 if it is not folded. */
static int eval_binary(const struct ir_ins *i, int64_t a, int64_t b, int64_t *r)
{
    int t = i->type, w = t == IT_I32 ? 32 : 64;
    uint64_t ua = t == IT_I32 ? (uint32_t)(uint64_t)a : (uint64_t)a;
    uint64_t ub = t == IT_I32 ? (uint32_t)(uint64_t)b : (uint64_t)b;
    int64_t min = t == IT_I32 ? INT32_MIN : INT64_MIN;
    int64_t max = t == IT_I32 ? INT32_MAX : INT64_MAX;

    switch (i->op) {
    case IR_ADD:
        if (i->trapv && (b > 0 ? a > max - b : a < min - b))
            return 0;
        *r = norm(t, ua + ub);
        return 1;
    case IR_SUB:
        if (i->trapv && (b < 0 ? a > max + b : a < min + b))
            return 0;
        *r = norm(t, ua - ub);
        return 1;
    case IR_MUL:
        if (i->trapv) {
            /* exact: a and b are in range, so the product fits 128 bits */
            int neg = (a < 0) != (b < 0);
            uint64_t ma = a < 0 ? 0 - (uint64_t)a : (uint64_t)a;
            uint64_t mb = b < 0 ? 0 - (uint64_t)b : (uint64_t)b;
            uint64_t lim = neg ? (uint64_t)max + 1 : (uint64_t)max;

            if (ma != 0 && mb > lim / ma)
                return 0;
        }
        *r = norm(t, ua * ub);
        return 1;
    case IR_SDIV: case IR_SREM:
        if (b == 0 || (a == min && b == -1))
            return 0;
        *r = norm(t, (uint64_t)(i->op == IR_SDIV ? a / b : a % b));
        return 1;
    case IR_UDIV: case IR_UREM:
        if (ub == 0)
            return 0;
        *r = norm(t, i->op == IR_UDIV ? ua / ub : ua % ub);
        return 1;
    case IR_AND: *r = norm(t, ua & ub); return 1;
    case IR_OR: *r = norm(t, ua | ub); return 1;
    case IR_XOR: *r = norm(t, ua ^ ub); return 1;
    case IR_SHL: case IR_SAR: case IR_SHR:
        if (b < 0 || b >= w)
            return 0;
        if (i->op == IR_SHL)
            *r = norm(t, ua << b);
        else if (i->op == IR_SHR)
            *r = norm(t, ua >> b);
        else /* arithmetic shift of the sign-extended value, without shifting a
                negative value right (implementation-defined in C) */
            *r = a < 0 ? norm(t, ~(~(uint64_t)a >> b)) : norm(t, (uint64_t)a >> b);
        return 1;
    default:
        return 0;
    }
}

static int eval_unary(const struct ir_func *f, const struct ir_ins *i, int64_t a, int64_t *r)
{
    int t = i->type;
    uint64_t ua = t == IT_I32 ? (uint32_t)(uint64_t)a : (uint64_t)a;
    int from = f->vtype[i->a];
    unsigned k, n;

    switch (i->op) {
    case IR_COPY:
        *r = a;
        return 1;
    case IR_NEG:
        if (i->trapv && a == (t == IT_I32 ? INT32_MIN : INT64_MIN))
            return 0;
        *r = norm(t, 0 - ua);
        return 1;
    case IR_NOT:
        *r = norm(t, ~ua);
        return 1;
    case IR_EXT:
        if (i->size == 4)
            *r = i->sign ? (int64_t)(int32_t)(uint32_t)(uint64_t)a
                         : (int64_t)(uint32_t)(uint64_t)a;
        else if (i->size == 2)
            *r = i->sign ? (int64_t)(int16_t)(uint16_t)(uint64_t)a
                         : (int64_t)(uint16_t)(uint64_t)a;
        else
            *r = i->sign ? (int64_t)(int8_t)(uint8_t)(uint64_t)a
                         : (int64_t)(uint8_t)(uint64_t)a;
        return 1;
    case IR_TRUNC:
        if (t != IT_I32)
            return 0; /* the low half of an __int128 */
        *r = norm(IT_I32, (uint64_t)a);
        return 1;
    case IR_BSWAP:
        n = t == IT_I32 ? 4 : 8;
        *r = 0;
        for (k = 0; k < n; k++)
            *r = (int64_t)(((uint64_t)*r << 8) | ((ua >> (8 * k)) & 0xffu));
        *r = norm(t, (uint64_t)*r);
        return 1;
    case IR_CLZ: case IR_CTZ: {
        unsigned w = from == IT_I32 ? 32 : 64;
        uint64_t x = from == IT_I32 ? (uint32_t)(uint64_t)a : (uint64_t)a;

        if (x == 0)
            return 0;
        n = 0;
        if (i->op == IR_CTZ) {
            while (((x >> n) & 1u) == 0)
                n++;
        } else {
            while (((x >> (w - 1 - n)) & 1u) == 0)
                n++;
        }
        *r = (int64_t)n;
        return 1;
    }
    default:
        return 0;
    }
}

/* A floating operation on known operands, folded only when it is exact and raises no
 * flag (see the comment at the top). */
static int eval_float(const struct vinfo *vi, const struct ir_func *f, struct ir_ins *i)
{
    int t = i->type;
    int64_t x;
    struct fval a, r;
    uint64_t lo, hi;

    switch (i->op) {
    case IR_COPY:
        if (!known(vi, i->a, NULL))
            return 0;
        make_const(i, vi->def[i->a]->imm, vi->def[i->a]->imm_hi);
        return 1;
    case IR_NEG: {
        const struct ir_ins *d;

        if (!known(vi, i->a, NULL))
            return 0;
        d = vi->def[i->a];
        if (t == IT_F32)
            make_const(i, (int64_t)(((uint64_t)d->imm ^ 0x80000000u) & 0xffffffffu), 0);
        else if (t == IT_F64)
            make_const(i, (int64_t)((uint64_t)d->imm ^ ((uint64_t)1 << 63)), 0);
        else
            make_const(i, d->imm, (unsigned short)(d->imm_hi ^ 0x8000u));
        return 1;
    }
    case IR_FCONV: {
        int from = f->vtype[i->a];

        if ((from == IT_F64 && t == IT_F32) || from == IT_F80 || !known_float(vi, i->a, from, &a))
            return 0; /* narrowing can round */
        if (fv_convert(a, fkind(t), &r) != 0)
            return 0;
        fv_encode(r, &lo, &hi);
        make_const(i, (int64_t)lo, (unsigned short)hi);
        return 1;
    }
    case IR_ITOF: {
        struct cint c, back;

        if (!known(vi, i->a, &x))
            return 0;
        c.lo = (uint64_t)x;
        c.hi = x < 0 ? ~(uint64_t)0 : 0;
        if (fv_from_int(c, 1, fkind(t), &r) != 0 || r.cls == FV_INF)
            return 0;
        /* exact when the rounded value converts back to the same integer */
        if (fv_to_int(r, 64, 1, &back) != 0 || back.lo != c.lo || back.hi != c.hi)
            return 0;
        fv_encode(r, &lo, &hi);
        make_const(i, (int64_t)lo, (unsigned short)hi);
        return 1;
    }
    default:
        return 0;
    }
}

/* Folds instruction i if its operands are known: 1 if it changed (2 for a branch made a
 * jump), else 0. */
static int fold_ins(const struct vinfo *vi, const struct ir_func *f, struct ir_ins *i)
{
    int64_t a, b, r;
    int c;

    switch (i->op) {
    case IR_BR:
        if (!known(vi, i->a, &a))
            return 0;
        make_jmp(i, a != 0 ? i->t : i->f);
        return 2;
    case IR_BRCMP:
        c = eval_compare(vi, i->cc, i->type, i->a, i->b);
        if (c < 0)
            return 0;
        make_jmp(i, c ? i->t : i->f);
        return 2;
    case IR_SETCC:
        c = eval_compare(vi, i->cc, i->type, i->a, i->b);
        if (c < 0)
            return 0;
        i->type = IT_I32;
        make_const(i, c, 0);
        return 1;
    default:
        break;
    }
    if (IT_FLOATING(i->type) || i->op == IR_FTOI)
        return i->op == IR_FTOI ? 0 : eval_float(vi, f, i);
    if (i->type != IT_I32 && i->type != IT_I64)
        return 0;
    switch (i->op) {
    case IR_ADD: case IR_SUB: case IR_MUL: case IR_SDIV: case IR_UDIV: case IR_SREM:
    case IR_UREM: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR:
    case IR_SHR:
        if (!known(vi, i->a, &a) || !known(vi, i->b, &b) || !eval_binary(i, a, b, &r))
            return 0;
        make_const(i, r, 0);
        return 1;
    case IR_COPY: case IR_NEG: case IR_NOT: case IR_EXT: case IR_TRUNC: case IR_BSWAP:
    case IR_CLZ: case IR_CTZ:
        if (!known(vi, i->a, &a) || f->vtype[i->a] == IT_I128 || !eval_unary(f, i, a, &r))
            return 0;
        make_const(i, r, 0);
        return 1;
    default:
        return 0;
    }
}

/* 0 when nothing changed the control flow, 1 when a branch became a jump, -1 when out
 * of memory. */
int opt_fold(struct cg *g, struct ir_func *f)
{
    struct vinfo vi;
    int progress, cfg = 0;

    if (opt_count(g, f, &vi) < 0)
        return -1;
    do {
        struct ir_block *b;

        progress = 0;
        for (b = f->blocks; b != NULL; b = b->next) {
            struct ir_ins *i;

            for (i = b->head; i != NULL; i = i->next) {
                int r;

                if (i->op == IR_CONST)
                    continue;
                r = fold_ins(&vi, f, i);
                progress |= r != 0;
                cfg |= r == 2;
            }
        }
    } while (progress);
    return cfg;
}
