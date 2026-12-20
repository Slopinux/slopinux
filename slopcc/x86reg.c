/*
 * Instruction selection with allocated vregs (14l, docs/slopcc/README.md §18, D-151):
 * after register allocation (ra.c) a vreg is in a register, in its frame home, or a
 * constant with no storage. The integer instructions that matter for speed and size
 * are written here with their operands where they are: a register, a memory operand
 * (a home, or an object addressed through a register) or an immediate, so that
 * `v3 = add v1, v2` with all three in registers is one `addl` instead of the two loads
 * and the store of the uniform scheme (x86.c). Every other instruction, and every
 * floating, long double and __int128 one, goes through x86.c, whose operand helpers
 * (x86_load_reg, x86_store_reg, x86_mem_text) know the locations too.
 *
 * Registers: the allocated ones (%r8 %r9 %r10 %rbx %r12-%r15) and the scratch
 * registers of x86.c (%rax, %rcx for a second operand or a count, %rdx for division).
 * The flags are dead between IR instructions, so `xorl %ebx, %ebx` may load a 0.
 * The forms written here are listed in README §18 "What slopcc emits with -O1".
 */

#include <stdio.h>
#include <string.h>

#include "x86.h"

static const char *const names[4][X86_NREGS] = {
    { "%al", "%cl", "%dl", "%sil", "%dil", "%r8b", "%r9b", "%r10b", "%r11b", "%bl",
      "%r12b", "%r13b", "%r14b", "%r15b" },
    { "%ax", "%cx", "%dx", "%si", "%di", "%r8w", "%r9w", "%r10w", "%r11w", "%bx",
      "%r12w", "%r13w", "%r14w", "%r15w" },
    { "%eax", "%ecx", "%edx", "%esi", "%edi", "%r8d", "%r9d", "%r10d", "%r11d", "%ebx",
      "%r12d", "%r13d", "%r14d", "%r15d" },
    { "%rax", "%rcx", "%rdx", "%rsi", "%rdi", "%r8", "%r9", "%r10", "%r11", "%rbx", "%r12",
      "%r13", "%r14", "%r15" },
};

const char *x86_reg_name(unsigned reg, int bytes)
{
    int k = bytes == 1 ? 0 : bytes == 2 ? 1 : bytes == 4 ? 2 : 3;

    return reg < X86_NREGS ? names[k][reg] : "?";
}

int x86_in_reg(const struct frame *fr, unsigned v)
{
    return fr->ra && v != 0 && v < fr->f->nvregs && fr->f->loc[v] >= RL_REG;
}

int x86_is_const(const struct frame *fr, unsigned v)
{
    return fr->ra && v != 0 && v < fr->f->nvregs && fr->f->loc[v] == RL_CONST;
}

static unsigned reg_of(const struct frame *fr, unsigned v)
{
    return fr->f->loc[v] - RL_REG;
}

const char *x86_vreg_name(const struct frame *fr, unsigned v, int bytes)
{
    return x86_reg_name(reg_of(fr, v), bytes);
}

void x86_restore_saved(const struct frame *fr)
{
    unsigned k;

    for (k = 0; k < X86_NREGS; k++) {
        if (fr->f->saved >> k & 1u)
            x86_ins_fmt(fr->g, "movq", "%lld(%%rbp), %s", (long long)fr->save_off[k],
                        x86_reg_name(k, 8));
    }
}

static int fits32(int64_t c)
{
    return c >= INT32_MIN && c <= INT32_MAX;
}

/* A constant into register r: the I32 value (sign-extended in c) in its 32 bits, or the
 * I64 value in all 64 (movl zero-extends, so it serves 0 to 2^32 - 1). */
static void const_to_reg(struct cg *g, int64_t c, int w, unsigned r)
{
    if (c == 0)
        x86_ins_fmt(g, "xorl", "%s, %s", x86_reg_name(r, 4), x86_reg_name(r, 4));
    else if (w == 4 || (c > 0 && c <= (int64_t)UINT32_MAX))
        x86_ins_fmt(g, "movl", "$%lld, %s", w == 4 ? (long long)(int32_t)c
                    : (long long)c, x86_reg_name(r, 4));
    else
        x86_imm64(g, c, x86_reg_name(r, 8));
}

/* Vreg v's value (w bytes) into register r. */
static void to_reg(const struct frame *fr, unsigned v, int w, unsigned r)
{
    char h[48];

    if (x86_in_reg(fr, v)) {
        if (reg_of(fr, v) != r)
            x86_ins_fmt(fr->g, w == 8 ? "movq" : "movl", "%s, %s", x86_vreg_name(fr, v, w),
                        x86_reg_name(r, w));
    } else if (x86_is_const(fr, v)) {
        const_to_reg(fr->g, fr->f->cval[v], w, r);
    } else {
        x86_home(fr, v, h, sizeof h);
        x86_ins_fmt(fr->g, w == 8 ? "movq" : "movl", "%s, %s", h, x86_reg_name(r, w));
    }
}

/* Register r (w bytes) into vreg v's location (a register or its home). */
static void from_reg(const struct frame *fr, unsigned r, int w, unsigned v)
{
    char h[48];

    if (x86_in_reg(fr, v)) {
        if (reg_of(fr, v) != r)
            x86_ins_fmt(fr->g, w == 8 ? "movq" : "movl", "%s, %s", x86_reg_name(r, w),
                        x86_vreg_name(fr, v, w));
        return;
    }
    x86_home(fr, v, h, sizeof h);
    x86_ins_fmt(fr->g, w == 8 ? "movq" : "movl", "%s, %s", x86_reg_name(r, w), h);
}

/*
 * The source operand text of vreg v (w bytes) for an instruction that takes a register,
 * a memory operand or, with `imm`, a 32-bit immediate: its register, its home or
 * `$C`. A constant that cannot be an immediate is loaded into `scratch` first.
 */
static const char *src(const struct frame *fr, unsigned v, int w, int imm, unsigned scratch,
                       char *buf, size_t size)
{
    if (x86_in_reg(fr, v))
        return x86_vreg_name(fr, v, w);
    if (x86_is_const(fr, v)) {
        int64_t c = fr->f->cval[v];

        if (imm && (w == 4 || fits32(c))) {
            (void)snprintf(buf, size, "$%lld", w == 4 ? (long long)(int32_t)c : (long long)c);
            return buf;
        }
        const_to_reg(fr->g, c, w, scratch);
        return x86_reg_name(scratch, w);
    }
    x86_home(fr, v, buf, size);
    return buf;
}

static int width(int type)
{
    return type == IT_I64 ? 8 : 4;
}

static int is_int(int type)
{
    return type == IT_I32 || type == IT_I64;
}

/* The register an instruction computes its result in: the result's own, or %rax when
 * the result lives in its home. */
static unsigned target(const struct frame *fr, unsigned dst)
{
    return x86_in_reg(fr, dst) ? reg_of(fr, dst) : X86_RAX;
}

/* add sub mul and or xor: `mov a, R; op b, R` with R the result's register. */
static void binary(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const ops[] = { "add", "sub", "imul", NULL, NULL, NULL, NULL,
                                       "and", "or", "xor" };
    int w = width(i->type);
    unsigned a = i->a, b = i->b, r = target(fr, i->dst);
    int commutative = i->op != IR_SUB;
    char mn[16], buf[48];
    const char *s;

    if (x86_in_reg(fr, b) && reg_of(fr, b) == r && !(x86_in_reg(fr, a) && reg_of(fr, a) == r)) {
        if (commutative) {
            unsigned t = a;

            a = b;
            b = t;
        } else {
            r = X86_RAX; /* r - x into x's register: computed in %rax */
        }
    }
    to_reg(fr, a, w, r);
    /* imul takes no 32-bit immediate in its two-operand form */
    s = src(fr, b, w, i->op != IR_MUL, X86_RCX, buf, sizeof buf);
    (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_ADD], w == 8 ? 'q' : 'l');
    x86_ins_fmt(fr->g, mn, "%s, %s", s, x86_reg_name(r, w));
    x86_trap_on_overflow(fr->g, i);
    if (!(x86_in_reg(fr, i->dst) && reg_of(fr, i->dst) == r))
        from_reg(fr, r, w, i->dst);
}

static void divide(const struct frame *fr, const struct ir_ins *i)
{
    int w = width(i->type);
    char buf[48];
    const char *s;
    int sgn = i->op == IR_SDIV || i->op == IR_SREM;

    to_reg(fr, i->a, w, X86_RAX);
    s = src(fr, i->b, w, 0, X86_RCX, buf, sizeof buf);
    if (sgn)
        x86_ins(fr->g, w == 8 ? "cqto" : "cltd", NULL);
    else
        x86_ins(fr->g, "xorl", "%edx, %edx");
    x86_ins_fmt(fr->g, sgn ? (w == 8 ? "idivq" : "idivl") : (w == 8 ? "divq" : "divl"), "%s", s);
    from_reg(fr, i->op == IR_SREM || i->op == IR_UREM ? X86_RDX : X86_RAX, w, i->dst);
}

static void shift(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const ops[] = { "shl", "sar", "shr" };
    int w = width(i->type);
    unsigned r = target(fr, i->dst);
    char mn[16], count[32];

    if (x86_is_const(fr, i->b) && fr->f->cval[i->b] >= 0 && fr->f->cval[i->b] < 8 * w) {
        (void)snprintf(count, sizeof count, "$%lld", (long long)fr->f->cval[i->b]);
    } else {
        /* the count first: the result's register may hold it */
        to_reg(fr, i->b, w, X86_RCX);
        (void)snprintf(count, sizeof count, "%%cl");
    }
    to_reg(fr, i->a, w, r);
    (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_SHL], w == 8 ? 'q' : 'l');
    x86_ins_fmt(fr->g, mn, "%s, %s", count, x86_reg_name(r, w));
    if (r == X86_RAX)
        from_reg(fr, r, w, i->dst);
}

static void unary(const struct frame *fr, const struct ir_ins *i)
{
    int w = width(i->type);
    unsigned r = target(fr, i->dst);

    to_reg(fr, i->a, w, r);
    x86_ins(fr->g, i->op == IR_NEG ? (w == 8 ? "negq" : "negl") : (w == 8 ? "notq" : "notl"),
            x86_reg_name(r, w));
    x86_trap_on_overflow(fr->g, i);
    if (r == X86_RAX)
        from_reg(fr, r, w, i->dst);
}

static int swapped_cc(int cc)
{
    static const int sw[] = { CC_EQ, CC_NE, CC_GT, CC_GE, CC_LT, CC_LE, CC_UGT, CC_UGE,
                              CC_ULT, CC_ULE };

    return sw[cc];
}

/* Compares integers a and b; returns the condition to test on the flags (cc, or its
 * mirror when the operands were swapped to put a constant second). */
static int compare(const struct frame *fr, int cc, unsigned a, unsigned b, int t)
{
    int w = width(t);
    char ba[48], bb[48];
    const char *sa, *sb;
    char mn[8];

    if (x86_is_const(fr, a) && !x86_is_const(fr, b)) {
        unsigned x = a;

        a = b;
        b = x;
        cc = swapped_cc(cc);
    }
    if (x86_is_const(fr, a)) {
        to_reg(fr, a, w, X86_RAX);
        sa = x86_reg_name(X86_RAX, w);
    } else {
        sa = src(fr, a, w, 0, X86_RAX, ba, sizeof ba);
    }
    sb = src(fr, b, w, 1, X86_RCX, bb, sizeof bb);
    if (sa[0] == '%' && x86_is_const(fr, b) && fr->f->cval[b] == 0) {
        (void)snprintf(mn, sizeof mn, "test%c", w == 8 ? 'q' : 'l');
        x86_ins_fmt(fr->g, mn, "%s, %s", sa, sa);
        return cc;
    }
    if (sa[0] != '%' && sb[0] != '%' && sb[0] != '$') {
        /* two memory operands: the first into %rax */
        to_reg(fr, a, w, X86_RAX);
        sa = x86_reg_name(X86_RAX, w);
    }
    (void)snprintf(mn, sizeof mn, "cmp%c", w == 8 ? 'q' : 'l');
    x86_ins_fmt(fr->g, mn, "%s, %s", sb, sa);
    return cc;
}

static void load(const struct frame *fr, const struct ir_ins *i)
{
    char buf[MEM_TEXT];
    const char *m = x86_mem_text(fr, &i->mem, "%rcx", buf);
    unsigned r = reg_of(fr, i->dst);

    switch (i->size) {
    case 1:
        x86_ins_fmt(fr->g, i->sign ? "movsbl" : "movzbl", "%s, %s", m, x86_reg_name(r, 4));
        break;
    case 2:
        x86_ins_fmt(fr->g, i->sign ? "movswl" : "movzwl", "%s, %s", m, x86_reg_name(r, 4));
        break;
    case 4:
        x86_ins_fmt(fr->g, "movl", "%s, %s", m, x86_reg_name(r, 4));
        break;
    default:
        x86_ins_fmt(fr->g, "movq", "%s, %s", m, x86_reg_name(r, 8));
        break;
    }
}

/* A store of a vreg in a register or of a constant: 1, or 0 for x86.c's form. */
static int store(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const mn[] = { NULL, "movb", "movw", NULL, "movl", NULL, NULL, NULL,
                                      "movq" };
    char buf[MEM_TEXT];
    const char *m;

    if (x86_in_reg(fr, i->a)) {
        m = x86_mem_text(fr, &i->mem, "%rcx", buf);
        x86_ins_fmt(fr->g, mn[i->size], "%s, %s", x86_vreg_name(fr, i->a, i->size), m);
        return 1;
    }
    if (x86_is_const(fr, i->a) && (i->size < 8 || fits32(fr->f->cval[i->a]))) {
        int64_t c = fr->f->cval[i->a];

        if (i->size == 1)
            c &= 0xff;
        else if (i->size == 2)
            c &= 0xffff;
        else if (i->size == 4)
            c = (int32_t)c;
        m = x86_mem_text(fr, &i->mem, "%rcx", buf);
        x86_ins_fmt(fr->g, mn[i->size], "$%lld, %s", (long long)c, m);
        return 1;
    }
    return 0;
}

static int ext(const struct frame *fr, const struct ir_ins *i)
{
    unsigned r = reg_of(fr, i->dst);
    char h[48];
    const char *s;

    if (x86_is_const(fr, i->a))
        return 0;
    if (i->size == 1 || i->size == 2) {
        if (x86_in_reg(fr, i->a)) {
            s = x86_vreg_name(fr, i->a, i->size);
        } else {
            x86_home(fr, i->a, h, sizeof h);
            s = h;
        }
        x86_ins_fmt(fr->g, i->size == 1 ? (i->sign ? "movsbl" : "movzbl")
                    : (i->sign ? "movswl" : "movzwl"), "%s, %s", s, x86_reg_name(r, 4));
        return 1;
    }
    if (x86_in_reg(fr, i->a)) {
        s = x86_vreg_name(fr, i->a, 4);
    } else {
        x86_home(fr, i->a, h, sizeof h);
        s = h;
    }
    if (i->sign)
        x86_ins_fmt(fr->g, "movslq", "%s, %s", s, x86_reg_name(r, 8));
    else /* writing the 32-bit register clears the upper half, even onto itself */
        x86_ins_fmt(fr->g, "movl", "%s, %s", s, x86_reg_name(r, 4));
    return 1;
}

/* trunc of an I64 to I32: its low half, which a register already is. */
static int trunc32(const struct frame *fr, const struct ir_ins *i)
{
    char h[48];

    if (!x86_in_reg(fr, i->dst)) {
        if (!x86_in_reg(fr, i->a))
            return 0;
        x86_home(fr, i->dst, h, sizeof h);
        x86_ins_fmt(fr->g, "movl", "%s, %s", x86_vreg_name(fr, i->a, 4), h);
        return 1;
    }
    if (x86_is_const(fr, i->a)) {
        const_to_reg(fr->g, (int32_t)fr->f->cval[i->a], 4, reg_of(fr, i->dst));
        return 1;
    }
    if (x86_in_reg(fr, i->a) && reg_of(fr, i->a) == reg_of(fr, i->dst))
        return 1;
    if (x86_in_reg(fr, i->a)) {
        x86_ins_fmt(fr->g, "movl", "%s, %s", x86_vreg_name(fr, i->a, 4),
                    x86_vreg_name(fr, i->dst, 4));
    } else {
        x86_home(fr, i->a, h, sizeof h);
        x86_ins_fmt(fr->g, "movl", "%s, %s", h, x86_vreg_name(fr, i->dst, 4));
    }
    return 1;
}

/* A copy of an integer: 1, or 0 for x86.c's form (both in homes). */
static int copy(const struct frame *fr, const struct ir_ins *i)
{
    int w = width(i->type);
    char h[48];

    if (x86_in_reg(fr, i->dst)) {
        to_reg(fr, i->a, w, reg_of(fr, i->dst));
        return 1;
    }
    if (x86_in_reg(fr, i->a)) {
        from_reg(fr, reg_of(fr, i->a), w, i->dst);
        return 1;
    }
    if (x86_is_const(fr, i->a) && fits32(fr->f->cval[i->a])) {
        x86_home(fr, i->dst, h, sizeof h);
        x86_ins_fmt(fr->g, w == 8 ? "movq" : "movl", "$%lld, %s",
                    (long long)fr->f->cval[i->a], h);
        return 1;
    }
    return 0;
}

int x86_reg_instruction(const struct frame *fr, const struct ir_ins *i,
                        const struct ir_block *next)
{
    struct cg *g = fr->g;
    char buf[MEM_TEXT];
    int fc;

    switch (i->op) {
    case IR_CONST:
        if (x86_is_const(fr, i->dst))
            return 1; /* no storage: each use takes the value */
        if (!x86_in_reg(fr, i->dst))
            return 0;
        const_to_reg(g, i->imm, width(i->type), reg_of(fr, i->dst));
        return 1;
    case IR_COPY:
        return is_int(i->type) && copy(fr, i);
    case IR_ADDR:
        if (!x86_in_reg(fr, i->dst))
            return 0;
        x86_ins_fmt(g, "leaq", "%s, %s", x86_mem_text(fr, &i->mem, "%rcx", buf),
                    x86_vreg_name(fr, i->dst, 8));
        return 1;
    case IR_LOAD:
        if (!is_int(i->type) || !x86_in_reg(fr, i->dst))
            return 0;
        load(fr, i);
        return 1;
    case IR_STORE:
        /* a sequentially consistent store is x86.c's xchg: a mov may be overtaken by a
         * later load */
        return is_int(i->type) && i->order != MO_SEQ_CST && store(fr, i);
    case IR_ADD: case IR_SUB: case IR_MUL: case IR_AND: case IR_OR: case IR_XOR:
        if (!is_int(i->type))
            return 0;
        binary(fr, i);
        return 1;
    case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
        divide(fr, i);
        return 1;
    case IR_SHL: case IR_SAR: case IR_SHR:
        shift(fr, i);
        return 1;
    case IR_NEG: case IR_NOT:
        if (!is_int(i->type))
            return 0;
        unary(fr, i);
        return 1;
    case IR_EXT:
        return x86_in_reg(fr, i->dst) && ext(fr, i);
    case IR_TRUNC:
        return i->type == IT_I32 && trunc32(fr, i);
    case IR_SETCC:
        if (!is_int(i->type))
            return 0;
        fc = compare(fr, i->cc, i->a, i->b, i->type);
        (void)snprintf(buf, sizeof buf, "set%s", x86_cc_suffix(fc));
        x86_ins(g, buf, "%al");
        x86_ins_fmt(g, "movzbl", "%%al, %s", x86_reg_name(target(fr, i->dst), 4));
        if (!x86_in_reg(fr, i->dst))
            from_reg(fr, X86_RAX, 4, i->dst);
        return 1;
    case IR_BR:
        if (x86_in_reg(fr, i->a)) {
            const char *n = x86_vreg_name(fr, i->a, width(i->type));

            x86_ins_fmt(g, i->type == IT_I64 ? "testq" : "testl", "%s, %s", n, n);
        } else if (x86_is_const(fr, i->a)) {
            return 0;
        } else {
            x86_home(fr, i->a, buf, sizeof buf);
            x86_ins_fmt(g, i->type == IT_I64 ? "cmpq" : "cmpl", "$0, %s", buf);
        }
        x86_branch(g, CC_NE, i->t, i->f, next);
        return 1;
    case IR_BRCMP:
        if (!is_int(i->type))
            return 0;
        fc = compare(fr, i->cc, i->a, i->b, i->type);
        x86_branch(g, fc, i->t, i->f, next);
        return 1;
    default:
        return 0;
    }
}
