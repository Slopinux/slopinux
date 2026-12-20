/*
 * The x86-64 back end (ir.h, docs/slopcc/README.md §10): instruction selection for one
 * checked IR function and its frame, written as AT&T assembly text in the subset that
 * README §10 "What slopcc emits" lists (the contract with the assembler, 14g).
 *
 * The scheme of 14d is uniform and simple (register allocation is 14l): every vreg has
 * an 8-byte home in the frame; an instruction loads its operands into scratch
 * registers (%rax, %rcx; %rdx for division; %rsi, %rdi, %rcx for block copies),
 * computes, and stores the result to its home. No value stays in a register between
 * IR instructions, so no callee-saved register (%rbx, %r12-%r15) is ever used, and
 * %rbp is saved by the prologue.
 *
 * Frame (System V ABI 3.2.2): %rbp points at the saved %rbp, the return address is at
 * 8(%rbp), stack arguments from 16(%rbp). Below %rbp come the frame slots (automatic
 * objects, each at its alignment, at most 16), then the vreg homes; the total is a
 * multiple of 16, so %rsp is 16-byte aligned after the prologue and at every call
 * (stack arguments take a multiple of 16 bytes, pushed by `subq` and stored with
 * `movq`, freed by `addq` after the call). Frames are limited to IR_MAX_FRAME bytes, so
 * every displacement fits in 32 bits.
 *
 * Code model: small, not position-independent (the project links static ET_EXEC
 * binaries, ARCHITECTURE.md §4): symbols are addressed %rip-relative (`sym+off(%rip)`,
 * R_X86_64_PC32, |off| < 2^24), direct calls are `call sym` (R_X86_64_PLT32, resolved
 * statically by the linker), indirect calls `call *%r11`.
 *
 * Floating values (14e, README §13): float and double are computed with SSE2 scalar
 * instructions in %xmm0 with a memory operand, long double with the x87 unit (loaded
 * with fldt, stored with fstpt; the x87 stack is empty between IR instructions). In a
 * function with a long double vreg every home is 16 bytes (a long double takes 10 of
 * them). Moves, copies, constants and negation of floating values use the integer
 * registers (negation flips the sign bit). The home after the last vreg's is scratch
 * space (the x87 control word while a long double is converted to an integer).
 *
 * Thread-local objects (D-200): the local-exec model of "ELF Handling For Thread-Local
 * Storage" for every one, also an external one defined in another unit, because the
 * program is a static executable: `%fs:sym@tpoff+off` (R_X86_64_TPOFF32, a negative
 * offset from the thread pointer), and their address as the thread pointer, which the
 * ABI keeps at %fs:0, plus `$sym@tpoff+off`.
 *
 * Atomic objects: a load is an ordinary `mov` of the whole object, a sequentially
 * consistent store is `xchg`, which locks by itself and orders the store before every
 * later load (Intel SDM Vol. 3 "Memory Ordering"; README §10 "Thread features").
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "x86.h"

static const char *const arg64[6] = { "%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9" };
static const char *const arg32[6] = { "%edi", "%esi", "%edx", "%ecx", "%r8d", "%r9d" };

/*
 * Where an argument is passed (System V ABI 3.2.3): in one or two registers, an
 * eightbyte each (an integer register, an SSE register, or none for an eightbyte of
 * padding), or in the stack argument area.
 */
enum { AL_REGS, AL_MEM };

struct argloc {
    unsigned char where;     /* AL_* */
    unsigned char n;         /* AL_REGS: eightbytes */
    unsigned char kind[2];   /* AL_REGS: AC_INT (%rdi...), AC_SSE (%xmm0...), AC_NONE */
    unsigned char reg[2];    /* the n-th register of its kind */
    uint64_t off;            /* AL_MEM: offset in the stack argument area */
    uint64_t size;           /* AL_MEM: bytes there */
};

/* An argument or parameter: a scalar of an IR type, or an aggregate's class. */
struct argdesc {
    unsigned char type;
    const struct ir_agg *agg;
};

/*
 * Classifies arguments args[0..n-1] in order: integers and pointers take one of the
 * six integer registers, __int128 two, float and double one of %xmm0-7, an aggregate
 * in registers the registers of its eightbytes' classes; an argument for which the
 * registers do not all remain goes, whole, to the stack argument area, in order, at an
 * offset aligned to 8 (16 for long double, __int128 and aggregates aligned to 16), in
 * whole eightbytes; long double (class X87) and aggregates in memory always go there.
 * Returns the area's size, a multiple of 16; *nint and *nsse get the registers used,
 * *end the area's unrounded end (va_start's overflow_arg_area).
 */
static uint64_t classify(const struct argdesc *args, unsigned n, struct argloc *loc,
                         unsigned *nint, unsigned *nsse, uint64_t *end)
{
    unsigned k, ni = 0, ns = 0;
    uint64_t off = 0;

    for (k = 0; k < n; k++) {
        const struct ir_agg *a = args[k].agg;
        int t = args[k].type, mem = 0;
        unsigned char kind[2] = { AC_NONE, AC_NONE }, parts = 1, e, wi = 0, ws = 0;
        uint64_t size = 8, align = 8;

        if (a != NULL) {
            size = (a->size + 7) & ~(uint64_t)7;
            align = a->align > 8 ? 16 : 8;
            mem = a->memory;
            parts = a->n;
            kind[0] = a->cls[0];
            kind[1] = a->cls[1];
        } else if (t == IT_I32 || t == IT_I64) {
            kind[0] = AC_INT;
        } else if (t == IT_F32 || t == IT_F64) {
            kind[0] = AC_SSE;
        } else if (t == IT_I128) {
            kind[0] = kind[1] = AC_INT;
            parts = 2;
            size = align = 16;
        } else { /* IT_F80 */
            mem = 1;
            size = align = 16;
        }
        for (e = 0; e < parts && !mem; e++) {
            wi += kind[e] == AC_INT;
            ws += kind[e] == AC_SSE;
        }
        if (!mem && ni + wi <= 6 && ns + ws <= 8) {
            loc[k].where = AL_REGS;
            loc[k].n = parts;
            for (e = 0; e < parts; e++) {
                loc[k].kind[e] = kind[e];
                loc[k].reg[e] = kind[e] == AC_INT ? (unsigned char)ni++
                                : kind[e] == AC_SSE ? (unsigned char)ns++ : 0;
            }
            continue;
        }
        off = (off + align - 1) & ~(align - 1);
        loc[k].where = AL_MEM;
        loc[k].off = off;
        loc[k].size = size;
        off += size;
    }
    *nint = ni;
    *nsse = ns;
    *end = off;
    return (off + 15) & ~(uint64_t)15;
}

/* The registers of a value returned in registers: its eightbytes' kinds in *kind and
 * their registers (%rax then %rdx; %xmm0 then %xmm1) in *reg. */
static void ret_regs(const struct ir_agg *a, int type, unsigned char *kind, unsigned char *reg,
                     unsigned *n)
{
    unsigned e, ni = 0, ns = 0;

    if (a == NULL) { /* __int128 */
        (void)type;
        kind[0] = kind[1] = AC_INT;
        reg[0] = 0;
        reg[1] = 1;
        *n = 2;
        return;
    }
    *n = a->n;
    for (e = 0; e < a->n; e++) {
        kind[e] = a->cls[e];
        reg[e] = a->cls[e] == AC_INT ? (unsigned char)ni++ : a->cls[e] == AC_SSE
                 ? (unsigned char)ns++ : 0;
    }
}

static const char *const ret64[2] = { "%rax", "%rdx" };

void x86_ins(struct cg *g, const char *mnemonic, const char *operands)
{
    out_put(g, "\t", 1);
    out_str(g, mnemonic);
    if (operands != NULL && operands[0] != '\0') {
        out_put(g, "\t", 1);
        out_str(g, operands);
    }
    out_put(g, "\n", 1);
}

/* An instruction with formatted operands of any length (out_vfmt). */
void x86_ins_fmt(struct cg *g, const char *mnemonic, const char *fmt, ...)
{
    va_list ap;

    out_put(g, "\t", 1);
    out_str(g, mnemonic);
    out_put(g, "\t", 1);
    va_start(ap, fmt);
    out_vfmt(g, fmt, ap);
    va_end(ap);
    out_put(g, "\n", 1);
}

/* The number of vreg v's home: v itself, or after register allocation (14l) its
 * place among the vregs that have one; the scratch home is the one after the last. */
static unsigned home_number(const struct frame *fr, unsigned v)
{
    if (!fr->ra)
        return v;
    return v == fr->f->nvregs ? fr->f->nhomes + 1 : fr->f->hidx[v];
}

/* "-N(%rbp)": the home of vreg v, plus `add` bytes. */
void x86_home_at(const struct frame *fr, unsigned v, int add, char *buf, size_t size)
{
    (void)snprintf(buf, size, "%lld(%%rbp)",
                   (long long)(fr->vreg_base - fr->stride * (int64_t)home_number(fr, v) + add));
}

void x86_home(const struct frame *fr, unsigned v, char *buf, size_t size)
{
    x86_home_at(fr, v, 0, buf, size);
}

/* Whether vreg v is moved as 64 bits (else 32; a long double is moved in two parts). */
int x86_is64(const struct frame *fr, unsigned v)
{
    return fr->f->vtype[v] == IT_I64 || fr->f->vtype[v] == IT_F64;
}

/* "ss" or "sd": the suffix of the SSE instructions on a float or double. */
static const char *sse(int t)
{
    return t == IT_F32 ? "ss" : "sd";
}

/* An SSE instruction `op` with the suffix of type t, then `cvt`'s suffix `tail`. */
void x86_sse_fmt(struct cg *g, const char *op, int t, const char *tail, const char *fmt,
                    ...)
{
    char mn[24];
    va_list ap;

    (void)snprintf(mn, sizeof mn, "%s%s%s", op, sse(t), tail);
    out_put(g, "\t", 1);
    out_str(g, mn);
    out_put(g, "\t", 1);
    va_start(ap, fmt);
    out_vfmt(g, fmt, ap);
    va_end(ap);
    out_put(g, "\n", 1);
}

/* Loads vreg v into the scratch register named r32 / r64 by its width (from its home,
 * its register or, for a constant, the value itself). */
void x86_load_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64)
{
    char h[48];

    if (x86_in_reg(fr, v)) {
        const char *name = x86_vreg_name(fr, v, x86_is64(fr, v) ? 8 : 4);
        const char *to = x86_is64(fr, v) ? r64 : r32;

        if (strcmp(name, to) != 0)
            x86_ins_fmt(fr->g, x86_is64(fr, v) ? "movq" : "movl", "%s, %s", name, to);
        return;
    }
    if (x86_is_const(fr, v)) {
        int64_t c = fr->f->cval[v];

        if (x86_is64(fr, v))
            x86_imm64(fr->g, c, r64);
        else if (c == 0)
            x86_ins_fmt(fr->g, "xorl", "%s, %s", r32, r32);
        else
            x86_ins_fmt(fr->g, "movl", "$%lld, %s", (long long)(int32_t)c, r32);
        return;
    }
    x86_home(fr, v, h, sizeof h);
    if (x86_is64(fr, v))
        x86_ins_fmt(fr->g, "movq", "%s, %s", h, r64);
    else
        x86_ins_fmt(fr->g, "movl", "%s, %s", h, r32);
}

void x86_store_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64)
{
    char h[48];

    if (x86_in_reg(fr, v)) {
        const char *name = x86_vreg_name(fr, v, x86_is64(fr, v) ? 8 : 4);
        const char *from = x86_is64(fr, v) ? r64 : r32;

        if (strcmp(name, from) != 0)
            x86_ins_fmt(fr->g, x86_is64(fr, v) ? "movq" : "movl", "%s, %s", from, name);
        return;
    }
    x86_home(fr, v, h, sizeof h);
    if (x86_is64(fr, v))
        x86_ins_fmt(fr->g, "movq", "%s, %s", r64, h);
    else
        x86_ins_fmt(fr->g, "movl", "%s, %s", r32, h);
}

/*
 * The operand text of memory operand m, in buf (MEM_TEXT bytes) or, for a symbol name
 * too long for it, in the code generator's scratch buffer (room for the longest name
 * was made before the writing pass); a vreg base is loaded into `base` (a 64-bit
 * scratch register) first. Only a symbol name has no bounded length.
 */
const char *x86_mem_text(const struct frame *fr, const struct ir_mem *m, const char *base,
                            char *buf)
{
    struct cg *g = fr->g;

    switch (m->base) {
    case MB_FRAME:
        (void)snprintf(buf, MEM_TEXT, "%lld(%%rbp)",
                       (long long)(fr->f->slots[m->v].frame_off + m->off));
        return buf;
    case MB_SYMBOL: {
        size_t need = strlen(m->sym->name) + 32;
        char *to = buf;

        if (need > MEM_TEXT) {
            g->scratch.len = 0;
            if (out_room(g, &g->scratch, need) < 0) {
                g->write_failed = 1;
                return "";
            }
            to = g->scratch.data;
        }
        const char *pre = m->sym->is_tls ? "%fs:" : "";
        const char *op = m->sym->is_tls ? "@tpoff" : "", *post = m->sym->is_tls ? "" : "(%rip)";

        if (m->off == 0)
            (void)snprintf(to, need, "%s%s%s%s", pre, m->sym->name, op, post);
        else
            (void)snprintf(to, need, "%s%s%s%+lld%s", pre, m->sym->name, op,
                           (long long)m->off, post);
        return to;
    }
    default:
        if (x86_in_reg(fr, m->v))
            base = x86_vreg_name(fr, m->v, 8); /* used where it is (14l) */
        else
            x86_load_reg(fr, m->v, NULL, base);
        if (m->off == 0)
            (void)snprintf(buf, MEM_TEXT, "(%s)", base);
        else
            (void)snprintf(buf, MEM_TEXT, "%lld(%s)", (long long)m->off, base);
        return buf;
    }
}

/* Copies the whole 16-byte home of long double vreg a to dst's. */
static void copy_home16(const struct frame *fr, unsigned dst, unsigned a)
{
    char h[48];
    int k;

    for (k = 0; k < 16; k += 8) {
        x86_home_at(fr, a, k, h, sizeof h);
        x86_ins_fmt(fr->g, "movq", "%s, %%rax", h);
        x86_home_at(fr, dst, k, h, sizeof h);
        x86_ins_fmt(fr->g, "movq", "%%rax, %s", h);
    }
}

/* Pops %st(0) into long double vreg v's home. */
static void fstp_home(const struct frame *fr, unsigned v)
{
    char h[48];

    x86_home(fr, v, h, sizeof h);
    x86_ins(fr->g, "fstpt", h);
}

/* The address of memory operand m into the 64-bit register `to`, which also serves as the
 * operand's base. */
void x86_address(const struct frame *fr, const struct ir_mem *m, const char *to)
{
    struct cg *g = fr->g;
    char buf[MEM_TEXT];

    if (m->base == MB_SYMBOL && m->sym->is_tls) {
        x86_ins_fmt(g, "movq", "%%fs:0, %s", to);
        if (m->off == 0)
            x86_ins_fmt(g, "addq", "$%s@tpoff, %s", m->sym->name, to);
        else
            x86_ins_fmt(g, "addq", "$%s@tpoff%+lld, %s", m->sym->name, (long long)m->off, to);
        return;
    }
    x86_ins_fmt(g, "leaq", "%s, %s", x86_mem_text(fr, m, to, buf), to);
}

const char *x86_cc_suffix(int cc)
{
    static const char *const s[] = { "e", "ne", "l", "le", "g", "ge", "b", "be", "a", "ae" };

    return s[cc];
}

int x86_invert_cc(int cc)
{
    static const int inv[] = { CC_NE, CC_EQ, CC_GE, CC_GT, CC_LE, CC_LT, CC_UGE, CC_UGT,
                               CC_ULE, CC_ULT };

    return inv[cc];
}

void x86_label_ref(char *buf, size_t size, const struct ir_block *b)
{
    (void)snprintf(buf, size, ".LB%u", b->id);
}

/* Jumps to t when the flags say cc, else to f; `next` is the block laid out next. */
void x86_branch(struct cg *g, int cc, const struct ir_block *t, const struct ir_block *f,
                   const struct ir_block *next)
{
    char lt[32], lf[32], mn[8];

    x86_label_ref(lt, sizeof lt, t);
    x86_label_ref(lf, sizeof lf, f);
    if (t == next) {
        (void)snprintf(mn, sizeof mn, "j%s", x86_cc_suffix(x86_invert_cc(cc)));
        x86_ins(g, mn, lf);
        return;
    }
    (void)snprintf(mn, sizeof mn, "j%s", x86_cc_suffix(cc));
    x86_ins(g, mn, lt);
    if (f != next)
        x86_ins(g, "jmp", lf);
}

/* After an add, sub, imul or neg marked trapv (14k): to the trap block when the signed
 * result overflowed (the processor's overflow flag). */
void x86_trap_on_overflow(struct cg *g, const struct ir_ins *i)
{
    char l[32];

    if (!i->trapv)
        return;
    x86_label_ref(l, sizeof l, i->t);
    x86_ins(g, "jo", l);
}

void x86_imm64(struct cg *g, int64_t v, const char *reg)
{
    if (v >= INT32_MIN && v <= INT32_MAX)
        x86_ins_fmt(g, "movq", "$%lld, %s", (long long)v, reg);
    else
        x86_ins_fmt(g, "movabsq", "$%lld, %s", (long long)v, reg);
}

static void binary(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const ops[] = { "add", "sub", "imul", NULL, NULL, NULL, NULL,
                                       "and", "or", "xor", "shl", "sar", "shr" };
    struct cg *g = fr->g;
    int w = i->type == IT_I64;
    const char *ax = w ? "%rax" : "%eax", *cx = w ? "%rcx" : "%ecx";
    char mn[16];

    x86_load_reg(fr, i->a, "%eax", "%rax");
    x86_load_reg(fr, i->b, "%ecx", "%rcx");
    switch (i->op) {
    case IR_SDIV: case IR_SREM:
        x86_ins(g, w ? "cqto" : "cltd", NULL);
        x86_ins(g, w ? "idivq" : "idivl", cx);
        break;
    case IR_UDIV: case IR_UREM:
        x86_ins(g, "xorl", "%edx, %edx");
        x86_ins(g, w ? "divq" : "divl", cx);
        break;
    case IR_SHL: case IR_SAR: case IR_SHR:
        (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_ADD], w ? 'q' : 'l');
        x86_ins_fmt(g, mn, "%%cl, %s", ax);
        break;
    default:
        (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_ADD], w ? 'q' : 'l');
        x86_ins_fmt(g, mn, "%s, %s", cx, ax);
        x86_trap_on_overflow(g, i);
        break;
    }
    if (i->op == IR_SREM || i->op == IR_UREM)
        x86_store_reg(fr, i->dst, "%edx", "%rdx");
    else
        x86_store_reg(fr, i->dst, "%eax", "%rax");
}

/* add, sub, mul, fdiv of two floating values. */
static void float_binary(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const names[] = { "add", "sub", "mul", "div" };
    struct cg *g = fr->g;
    const char *op = names[i->op == IR_FDIV ? 3 : i->op - IR_ADD];
    char ha[48], hb[48], hd[48];

    x86_home(fr, i->a, ha, sizeof ha);
    x86_home(fr, i->b, hb, sizeof hb);
    x86_home(fr, i->dst, hd, sizeof hd);
    if (i->type == IT_F80) {
        /* %st(0) = a, %st(1) = b; `fsub %st(1), %st` is %st(0) - %st(1) */
        char mn[8];

        x86_ins(g, "fldt", hb);
        x86_ins(g, "fldt", ha);
        (void)snprintf(mn, sizeof mn, "f%s", op);
        x86_ins(g, mn, "%st(1), %st");
        x86_ins(g, "fstpt", hd);
        x86_ins(g, "fstp", "%st(0)");
        return;
    }
    x86_sse_fmt(g, "mov", i->type, "", "%s, %%xmm0", ha);
    x86_sse_fmt(g, op, i->type, "", "%s, %%xmm0", hb);
    x86_sse_fmt(g, "mov", i->type, "", "%%xmm0, %s", hd);
}

/* Negation flips the sign bit (also of zeros, infinities and NaNs, as C asks). */
static void float_neg(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    char h[48];

    switch (i->type) {
    case IT_F32:
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_imm64(g, INT32_MIN, "%rcx");
        x86_ins(g, "xorl", "%ecx, %eax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IT_F64:
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_imm64(g, INT64_MIN, "%rcx");
        x86_ins(g, "xorq", "%rcx, %rax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    default:
        x86_home(fr, i->a, h, sizeof h);
        x86_ins_fmt(g, "movq", "%s, %%rax", h);
        x86_home(fr, i->dst, h, sizeof h);
        x86_ins_fmt(g, "movq", "%%rax, %s", h);
        x86_home_at(fr, i->a, 8, h, sizeof h);
        x86_ins_fmt(g, "movzwl", "%s, %%eax", h);
        x86_imm64(g, 0x8000, "%rcx");
        x86_ins(g, "xorl", "%ecx, %eax");
        x86_home_at(fr, i->dst, 8, h, sizeof h);
        x86_ins_fmt(g, "movw", "%%ax, %s", h);
        return;
    }
}

/* A 128-bit load or store: two 8-byte moves through %rax. */
static void move128(const struct frame *fr, const struct ir_ins *i, int is_store)
{
    char buf[MEM_TEXT], h[48];
    struct ir_mem m = i->mem;
    int k;

    for (k = 0; k < 16; k += 8) {
        const char *t;

        m.off = i->mem.off + k;
        if (is_store) {
            x86_home_at(fr, i->a, k, h, sizeof h);
            x86_ins_fmt(fr->g, "movq", "%s, %%rax", h);
            t = x86_mem_text(fr, &m, "%rcx", buf);
            x86_ins_fmt(fr->g, "movq", "%%rax, %s", t);
        } else {
            t = x86_mem_text(fr, &m, "%rcx", buf);
            x86_ins_fmt(fr->g, "movq", "%s, %%rax", t);
            x86_home_at(fr, i->dst, k, h, sizeof h);
            x86_ins_fmt(fr->g, "movq", "%%rax, %s", h);
        }
    }
}

static void load(const struct frame *fr, const struct ir_ins *i)
{
    char buf[MEM_TEXT];
    const char *m;

    if (i->type == IT_I128) {
        move128(fr, i, 0);
        return;
    }
    m = x86_mem_text(fr, &i->mem, "%rcx", buf);

    if (i->type == IT_F80) {
        /* fldt and fstpt move the 10 bytes unchanged (no conversion, no exception) */
        x86_ins(fr->g, "fldt", m);
        fstp_home(fr, i->dst);
        return;
    }
    switch (i->size) {
    case 1: x86_ins_fmt(fr->g, i->sign ? "movsbl" : "movzbl", "%s, %%eax", m); break;
    case 2: x86_ins_fmt(fr->g, i->sign ? "movswl" : "movzwl", "%s, %%eax", m); break;
    case 4: x86_ins_fmt(fr->g, "movl", "%s, %%eax", m); break;
    default: x86_ins_fmt(fr->g, "movq", "%s, %%rax", m); break;
    }
    x86_store_reg(fr, i->dst, "%eax", "%rax");
}

static void store(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const mn[] = { NULL, "movb", "movw", NULL, "movl", NULL, NULL, NULL,
                                      "movq" };
    static const char *const xchg[] = { NULL, "xchgb", "xchgw", NULL, "xchgl", NULL, NULL,
                                        NULL, "xchgq" };
    static const char *const reg[] = { NULL, "%al", "%ax", NULL, "%eax", NULL, NULL, NULL,
                                       "%rax" };
    char buf[MEM_TEXT], h[48];
    const char *m;

    if (i->type == IT_I128) {
        move128(fr, i, 1);
        return;
    }
    if (i->type == IT_F80) {
        x86_home(fr, i->a, h, sizeof h);
        x86_ins(fr->g, "fldt", h);
        m = x86_mem_text(fr, &i->mem, "%rcx", buf);
        x86_ins(fr->g, "fstpt", m);
        return;
    }
    x86_load_reg(fr, i->a, "%eax", "%rax");
    m = x86_mem_text(fr, &i->mem, "%rcx", buf);
    x86_ins_fmt(fr->g, i->order == MO_SEQ_CST ? xchg[i->size] : mn[i->size], "%s, %s",
            reg[i->size], m);
}

/*
 * xchg, xadd, cmpxchg: one instruction that reads and writes the object while no other
 * processor can (xchg with memory locks by itself, the others with the lock prefix).
 * Each is a full barrier on x86-64, so every memory order has the same code.
 */
static void read_modify_write(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const a[] = { NULL, "%al", "%ax", NULL, "%eax", NULL, NULL, NULL,
                                     "%rax" };
    static const char *const d[] = { NULL, "%dl", "%dx", NULL, "%edx", NULL, NULL, NULL,
                                     "%rdx" };
    struct cg *g = fr->g;
    char buf[MEM_TEXT], mn[24];
    const char *m, *op = i->op == IR_XCHG ? "xchg" : i->op == IR_XADD ? "lock xadd"
                                                                      : "lock cmpxchg";

    x86_load_reg(fr, i->a, "%eax", "%rax");
    if (i->op == IR_CMPXCHG)
        x86_load_reg(fr, i->b, "%edx", "%rdx");
    m = x86_mem_text(fr, &i->mem, "%rcx", buf);
    (void)snprintf(mn, sizeof mn, "%s%c", op, i->size == 1 ? 'b' : i->size == 2 ? 'w'
                                              : i->size == 4 ? 'l' : 'q');
    x86_ins_fmt(g, mn, "%s, %s", i->op == IR_CMPXCHG ? d[i->size] : a[i->size], m);
    if (i->size == 1)
        x86_ins(g, i->sign ? "movsbl" : "movzbl", "%al, %eax");
    else if (i->size == 2)
        x86_ins(g, i->sign ? "movswl" : "movzwl", "%ax, %eax");
    x86_store_reg(fr, i->dst, "%eax", "%rax");
}

static void ext(const struct frame *fr, const struct ir_ins *i)
{
    x86_load_reg(fr, i->a, "%eax", "%rax");
    switch (i->size) {
    case 1: x86_ins(fr->g, i->sign ? "movsbl" : "movzbl", "%al, %eax"); break;
    case 2: x86_ins(fr->g, i->sign ? "movswl" : "movzwl", "%ax, %eax"); break;
    default:
        if (i->sign)
            x86_ins(fr->g, "movslq", "%eax, %rax");
        else
            x86_ins(fr->g, "movl", "%eax, %eax");
        break;
    }
    x86_store_reg(fr, i->dst, "%eax", "%rax");
}

/*
 * Compares two integers, or two floating values a and b for condition cc. For floating
 * values the result is the flags of an unordered compare (ucomis, fucomip: ZF, PF, CF
 * all 1 for unordered operands); lt and le compare b with a. Returns the condition to
 * test on the flags: the integer cc itself, CC_UGT for gt and lt, CC_UGE for ge and le
 * (false when unordered), CC_EQ and CC_NE for eq and ne, which then also need the
 * parity flag (float_flags).
 */
static int compare(const struct frame *fr, int cc, unsigned a, unsigned b)
{
    struct cg *g = fr->g;
    int t = fr->f->vtype[a];
    char ha[48], hb[48];

    if (!IT_FLOATING(t)) {
        x86_load_reg(fr, a, "%eax", "%rax");
        x86_load_reg(fr, b, "%ecx", "%rcx");
        x86_ins(g, t == IT_I64 ? "cmpq" : "cmpl", t == IT_I64 ? "%rcx, %rax" : "%ecx, %eax");
        return cc;
    }
    if (cc == CC_LT || cc == CC_LE) {
        unsigned x = a;

        a = b;
        b = x;
        cc = cc == CC_LT ? CC_GT : CC_GE;
    }
    x86_home(fr, a, ha, sizeof ha);
    x86_home(fr, b, hb, sizeof hb);
    if (t == IT_F80) {
        x86_ins(g, "fldt", hb);
        x86_ins(g, "fldt", ha);
        x86_ins(g, "fucomip", "%st(1), %st");
        x86_ins(g, "fstp", "%st(0)");
    } else {
        x86_sse_fmt(g, "mov", t, "", "%s, %%xmm0", ha);
        x86_sse_fmt(g, "ucomi", t, "", "%s, %%xmm0", hb);
    }
    return cc == CC_GT ? CC_UGT : cc == CC_GE ? CC_UGE : cc;
}

/* %eax = 1 if the flags of a compare (compare()'s result fc) say true, else 0. */
void x86_flags_to_eax(struct cg *g, int fc, int floating)
{
    char mn[8];

    (void)snprintf(mn, sizeof mn, "set%s", x86_cc_suffix(fc));
    x86_ins(g, mn, "%al");
    x86_ins(g, "movzbl", "%al, %eax");
    if (floating && (fc == CC_EQ || fc == CC_NE)) {
        /* equal: ZF and not PF; not equal: not ZF, or PF (unordered) */
        x86_ins(g, fc == CC_EQ ? "setnp" : "setp", "%cl");
        x86_ins(g, "movzbl", "%cl, %ecx");
        x86_ins(g, fc == CC_EQ ? "andl" : "orl", "%ecx, %eax");
    }
}

/* "D(%rbp)" of frame slot `slot` plus off. */
void x86_slot_at(const struct frame *fr, unsigned slot, int64_t off, char *buf, size_t size)
{
    (void)snprintf(buf, size, "%lld(%%rbp)", (long long)(fr->f->slots[slot].frame_off + off));
}

/* Loads the eightbytes of an aggregate (or __int128) in registers: from frame slot
 * `slot` (from the home of vreg `home_v` when slot is 0) into the registers loc says,
 * or with to_mem stores them there. */
static void move_parts(const struct frame *fr, unsigned n, const unsigned char *kind,
                       const unsigned char *reg, const char *const *int_regs, unsigned slot,
                       int64_t slot_off, unsigned home_v, int to_mem)
{
    struct cg *g = fr->g;
    unsigned e;
    char m[48];

    for (e = 0; e < n; e++) {
        if (kind[e] == AC_NONE)
            continue;
        if (slot != 0)
            x86_slot_at(fr, slot, slot_off + 8 * (int64_t)e, m, sizeof m);
        else
            x86_home_at(fr, home_v, 8 * (int)e, m, sizeof m);
        if (kind[e] == AC_INT) {
            if (to_mem)
                x86_ins_fmt(g, "movq", "%s, %s", int_regs[reg[e]], m);
            else
                x86_ins_fmt(g, "movq", "%s, %s", m, int_regs[reg[e]]);
        } else if (to_mem) {
            x86_ins_fmt(g, "movsd", "%%xmm%u, %s", (unsigned)reg[e], m);
        } else {
            x86_ins_fmt(g, "movsd", "%s, %%xmm%u", m, (unsigned)reg[e]);
        }
    }
}

static void call(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    unsigned k, nint, nsse;
    struct argdesc *desc = ir_alloc(g, (i->nargs + 1) * sizeof *desc);
    struct argloc *loc = ir_alloc(g, (i->nargs + 1) * sizeof *loc);
    uint64_t area, end;
    char h[48];

    if (desc == NULL || loc == NULL)
        return;
    for (k = 0; k < i->nargs; k++) {
        if (i->aggs != NULL && i->aggs[k].cls != NULL)
            desc[k].agg = i->aggs[k].cls;
        else
            desc[k].type = fr->f->vtype[i->args[k]];
    }
    area = classify(desc, i->nargs, loc, &nint, &nsse, &end);
    if (area != 0)
        x86_ins_fmt(g, "subq", "$%llu, %%rsp", (unsigned long long)area);
    for (k = 0; k < i->nargs; k++) {
        const struct ir_agg *a = desc[k].agg;
        uint64_t part, parts;

        if (loc[k].where != AL_MEM)
            continue;
        if (a != NULL && a->memory) {
            /* an aggregate in memory: copied from its address */
            x86_ins_fmt(g, "leaq", "%llu(%%rsp), %%rdi", (unsigned long long)loc[k].off);
            x86_load_reg(fr, i->args[k], NULL, "%rsi");
            x86_imm64(g, (int64_t)a->size, "%rcx");
            x86_ins(g, "rep movsb", NULL);
            continue;
        }
        parts = loc[k].size / 8;
        for (part = 0; part < parts; part++) {
            if (a != NULL) { /* an aggregate in registers that went to the stack */
                x86_slot_at(fr, i->aggs[k].slot, 8 * (int64_t)part, h, sizeof h);
            } else if (fr->ra && (x86_in_reg(fr, i->args[k]) || x86_is_const(fr, i->args[k]))) {
                /* an integer (14l): the 8-byte slot takes the register's 32 or 64 bits */
                x86_load_reg(fr, i->args[k], "%eax", "%rax");
                x86_ins_fmt(g, "movq", "%%rax, %llu(%%rsp)",
                            (unsigned long long)(loc[k].off + part * 8));
                continue;
            } else {
                x86_home_at(fr, i->args[k], (int)part * 8, h, sizeof h);
            }
            x86_ins_fmt(g, "movq", "%s, %%rax", h);
            x86_ins_fmt(g, "movq", "%%rax, %llu(%%rsp)", (unsigned long long)(loc[k].off + part * 8));
        }
    }
    for (k = 0; k < i->nargs; k++) {
        if (loc[k].where != AL_REGS)
            continue;
        if (desc[k].agg != NULL) {
            move_parts(fr, loc[k].n, loc[k].kind, loc[k].reg, arg64, i->aggs[k].slot, 0, 0, 0);
        } else if (desc[k].type == IT_I128) {
            move_parts(fr, 2, loc[k].kind, loc[k].reg, arg64, 0, 0, i->args[k], 0);
        } else if (loc[k].kind[0] == AC_INT) {
            x86_load_reg(fr, i->args[k], arg32[loc[k].reg[0]], arg64[loc[k].reg[0]]);
        } else {
            x86_home(fr, i->args[k], h, sizeof h);
            x86_sse_fmt(g, "mov", desc[k].type, "", "%s, %%xmm%u", h, (unsigned)loc[k].reg[0]);
        }
    }
    if (i->sym == NULL)
        x86_load_reg(fr, i->a, NULL, "%r11");
    if (i->sign)
        x86_ins_fmt(g, "movl", "$%u, %%eax", nsse);
    if (i->sym != NULL)
        x86_ins(g, "call", i->sym->name);
    else
        x86_ins(g, "call", "*%r11");
    if (area != 0)
        x86_ins_fmt(g, "addq", "$%llu, %%rsp", (unsigned long long)area);
    if (i->agg != NULL) {
        unsigned char kind[2], reg[2];
        unsigned n;

        if (i->agg->ret_x87) {
            x86_slot_at(fr, i->mem.v, i->mem.off, h, sizeof h);
            x86_ins(g, "fstpt", h);
            return;
        }
        ret_regs(i->agg, IT_NONE, kind, reg, &n);
        move_parts(fr, n, kind, reg, ret64, i->mem.v, i->mem.off, 0, 1);
        return;
    }
    if (i->dst == 0)
        return;
    if (i->type == IT_I128) {
        unsigned char kind[2], reg[2];
        unsigned n;

        ret_regs(NULL, IT_I128, kind, reg, &n);
        move_parts(fr, n, kind, reg, ret64, 0, 0, i->dst, 1);
    } else if (i->type == IT_F80) {
        fstp_home(fr, i->dst);
    } else if (IT_FLOATING(i->type)) {
        x86_home(fr, i->dst, h, sizeof h);
        x86_sse_fmt(g, "mov", i->type, "", "%%xmm0, %s", h);
    } else {
        x86_store_reg(fr, i->dst, "%eax", "%rax");
    }
}

static void param(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    const struct argloc *l = &fr->params[i->imm];
    char h[48];
    int64_t off = 16 + (int64_t)l->off;

    if (i->agg != NULL && l->where == AL_REGS) {
        /* an aggregate in registers (one of class MEMORY has no IR_PARAM: its slot is
         * where the caller put it): stored to its slot */
        move_parts(fr, l->n, l->kind, l->reg, arg64, i->mem.v, i->mem.off, 0, 1);
        return;
    }
    if (i->agg != NULL) {
        /* one that found no registers left: copied from the stack, eightbyte by
         * eightbyte */
        uint64_t k;

        for (k = 0; k < l->size; k += 8) {
            x86_ins_fmt(g, "movq", "%lld(%%rbp), %%rax", (long long)(off + (int64_t)k));
            x86_slot_at(fr, i->mem.v, i->mem.off + (int64_t)k, h, sizeof h);
            x86_ins_fmt(g, "movq", "%%rax, %s", h);
        }
        return;
    }
    if (l->where == AL_REGS && i->type == IT_I128) {
        move_parts(fr, 2, l->kind, l->reg, arg64, 0, 0, i->dst, 1);
        return;
    }
    if (l->where == AL_REGS && l->kind[0] == AC_INT) {
        x86_store_reg(fr, i->dst, arg32[l->reg[0]], arg64[l->reg[0]]);
        return;
    }
    if (l->where == AL_REGS) {
        x86_home(fr, i->dst, h, sizeof h);
        x86_sse_fmt(g, "mov", i->type, "", "%%xmm%u, %s", (unsigned)l->reg[0], h);
        return;
    }
    if (i->type == IT_F80 || i->type == IT_I128) {
        int k;

        for (k = 0; k < 16; k += 8) {
            x86_ins_fmt(g, "movq", "%lld(%%rbp), %%rax", (long long)(off + k));
            x86_home_at(fr, i->dst, k, h, sizeof h);
            x86_ins_fmt(g, "movq", "%%rax, %s", h);
        }
    } else {
        if (x86_is64(fr, i->dst))
            x86_ins_fmt(g, "movq", "%lld(%%rbp), %%rax", (long long)off);
        else
            x86_ins_fmt(g, "movl", "%lld(%%rbp), %%eax", (long long)off);
        x86_store_reg(fr, i->dst, "%eax", "%rax");
    }
}

static void constant(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    char h[48];

    x86_home(fr, i->dst, h, sizeof h);
    if (i->type == IT_I32 || i->type == IT_F32) {
        x86_ins_fmt(g, "movl", "$%lld, %s", (long long)(int32_t)(uint32_t)(uint64_t)i->imm, h);
    } else if (i->imm >= INT32_MIN && i->imm <= INT32_MAX) {
        x86_ins_fmt(g, "movq", "$%lld, %s", (long long)i->imm, h);
    } else {
        x86_imm64(g, i->imm, "%rax");
        x86_ins_fmt(g, "movq", "%%rax, %s", h);
    }
    if (i->type == IT_F80) {
        x86_imm64(g, i->imm_hi, "%rax");
        x86_home_at(fr, i->dst, 8, h, sizeof h);
        x86_ins_fmt(g, "movw", "%%ax, %s", h);
    }
}

/* itof, ftoi and fconv. */
static void float_convert(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    int from = fr->f->vtype[i->a], to = i->type;
    char ha[48], hd[48];

    x86_home(fr, i->a, ha, sizeof ha);
    x86_home(fr, i->dst, hd, sizeof hd);
    switch (i->op) {
    case IR_ITOF:
        if (to == IT_F80) {
            x86_ins(g, "fildq", ha);
            x86_ins(g, "fstpt", hd);
        } else {
            x86_sse_fmt(g, "cvtsi2", to, "q", "%s, %%xmm0", ha);
            x86_sse_fmt(g, "mov", to, "", "%%xmm0, %s", hd);
        }
        return;
    case IR_FTOI:
        if (from == IT_F80) {
            /* fistp rounds as the control word says: truncate (rounding control 11)
             * for this instruction only, in a copy of the control word */
            char s[48], s2[48];

            x86_home(fr, fr->f->nvregs, s, sizeof s);
            x86_home_at(fr, fr->f->nvregs, 2, s2, sizeof s2);
            x86_ins(g, "fnstcw", s);
            x86_ins_fmt(g, "movzwl", "%s, %%eax", s);
            x86_imm64(g, 0xc00, "%rcx");
            x86_ins(g, "orl", "%ecx, %eax");
            x86_ins_fmt(g, "movw", "%%ax, %s", s2);
            x86_ins(g, "fldt", ha);
            x86_ins(g, "fldcw", s2);
            x86_ins(g, "fistpq", hd);
            x86_ins(g, "fldcw", s);
        } else {
            x86_sse_fmt(g, "cvtt", from, "2siq", "%s, %%rax", ha);
            x86_ins_fmt(g, "movq", "%%rax, %s", hd);
        }
        return;
    default: /* IR_FCONV */
        if (from == IT_F80) {
            x86_ins(g, "fldt", ha);
            x86_ins(g, to == IT_F32 ? "fstps" : "fstpl", hd);
        } else if (to == IT_F80) {
            x86_ins(g, from == IT_F32 ? "flds" : "fldl", ha);
            x86_ins(g, "fstpt", hd);
        } else {
            x86_ins_fmt(g, from == IT_F32 ? "cvtss2sd" : "cvtsd2ss", "%s, %%xmm0", ha);
            x86_sse_fmt(g, "mov", to, "", "%%xmm0, %s", hd);
        }
        return;
    }
}

/* va_start (System V ABI 3.5.7): gp_offset and fp_offset past the registers the named
 * parameters took, overflow_arg_area at the first stack argument after them,
 * reg_save_area at the area the prologue wrote. */
static void va_start_code(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    char h[48];

    x86_load_reg(fr, i->a, NULL, "%rdi");
    x86_imm64(g, 8 * (int64_t)fr->named_int, "%rax");
    x86_ins(g, "movl", "%eax, (%rdi)");
    x86_imm64(g, 48 + 16 * (int64_t)fr->named_sse, "%rax");
    x86_ins(g, "movl", "%eax, 4(%rdi)");
    x86_ins_fmt(g, "leaq", "%lld(%%rbp), %%rax", (long long)(16 + fr->named_stack));
    x86_ins(g, "movq", "%rax, 8(%rdi)");
    x86_slot_at(fr, fr->f->va_slot, 0, h, sizeof h);
    x86_ins_fmt(g, "leaq", "%s, %%rax", h);
    x86_ins(g, "movq", "%rax, 16(%rdi)");
}

/* The %N name of an asm operand in its register: %eax for an int, %rax for a long. */
static void asm_operand(struct cg *g, const struct ir_asmop *o, const char *mem)
{
    char t[16];

    switch (o->kind) {
    case AO_REG:
        out_put(g, "%", 1);
        out_str(g, asm_reg_name(o->reg, o->size));
        return;
    case AO_XMM:
        (void)snprintf(t, sizeof t, "%%xmm%u", (unsigned)o->reg);
        out_str(g, t);
        return;
    case AO_X87:
        out_str(g, "%st");
        return;
    default:
        out_str(g, mem);
        return;
    }
}

/* Moves an asm operand's value between its register and the home of vreg v. */
static void asm_move(const struct frame *fr, const struct ir_asmop *o, unsigned v, int load_it)
{
    struct cg *g = fr->g;
    char h[48], r[16];

    x86_home(fr, v, h, sizeof h);
    switch (o->kind) {
    case AO_REG:
        (void)snprintf(r, sizeof r, "%%%s", asm_reg_name(o->reg, x86_is64(fr, v) ? 8 : 4));
        if (load_it)
            x86_ins_fmt(g, x86_is64(fr, v) ? "movq" : "movl", "%s, %s", h, r);
        else
            x86_ins_fmt(g, x86_is64(fr, v) ? "movq" : "movl", "%s, %s", r, h);
        return;
    case AO_XMM:
        if (load_it)
            x86_sse_fmt(g, "mov", o->ftype, "", "%s, %%xmm%u", h, (unsigned)o->reg);
        else
            x86_sse_fmt(g, "mov", o->ftype, "", "%%xmm%u, %s", (unsigned)o->reg, h);
        return;
    default: /* AO_X87 */
        if (load_it)
            x86_ins(g, o->ftype == IT_F80 ? "fldt" : o->ftype == IT_F64 ? "fldl" : "flds", h);
        else
            x86_ins(g, o->ftype == IT_F80 ? "fstpt" : o->ftype == IT_F64 ? "fstpl" : "fstps", h);
        return;
    }
}

/*
 * An __asm__ statement (lasm.c): the base registers of memory operands reached
 * through an address, the inputs into their registers (an x87 input pushed on the
 * stack), the template with every operand named, the outputs stored back (an x87
 * output popped; an x87 input that is no output popped too).
 */
static void asm_code(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    const struct ir_asm *a = i->asm_;
    char **mem = ir_alloc(g, (a->nops + 1) * sizeof *mem);
    unsigned k, x87_in = 0, x87_out = 0;
    size_t p;

    if (mem == NULL)
        return;
    for (k = 0; k < a->nops; k++) {
        const struct ir_asmop *o = &a->ops[k];
        char buf[MEM_TEXT];
        const char *t;
        size_t n;

        if (o->kind != AO_MEM)
            continue;
        t = x86_mem_text(fr, &o->mem, o->reg == 4 ? "%rdi" : "%rcx", buf);
        n = strlen(t);
        mem[k] = ir_alloc(g, n + 1);
        if (mem[k] == NULL)
            return;
        memcpy(mem[k], t, n + 1);
    }
    for (k = 0; k < a->nops; k++) {
        const struct ir_asmop *o = &a->ops[k];

        if (o->in && o->kind != AO_MEM) {
            asm_move(fr, o, o->v, 1);
            x87_in += o->kind == AO_X87;
        }
        x87_out += o->out && o->kind == AO_X87;
    }
    /* each template line as a tab and its text without leading blanks; an empty
     * line writes nothing (D-144 choice 8) */
    p = 0;
    while (p < a->len) {
        while (p < a->len && (a->text[p] == ' ' || a->text[p] == '\t'))
            p++;
        if (p == a->len)
            break;
        if (a->text[p] == '\n') {
            p++;
            continue;
        }
        out_put(g, "\t", 1);
        for (; p < a->len && a->text[p] != '\n'; p++) {
            if (a->text[p] == '\1' && p + 1 < a->len) {
                unsigned idx = (unsigned char)a->text[++p] - 1u;

                asm_operand(g, &a->ops[idx], mem[idx]);
            } else {
                out_put(g, &a->text[p], 1);
            }
        }
        out_put(g, "\n", 1);
    }
    for (k = 0; k < a->nops; k++) {
        const struct ir_asmop *o = &a->ops[k];

        if (o->out && o->kind != AO_MEM)
            asm_move(fr, o, o->dst, 0);
    }
    if (x87_in != 0 && x87_out == 0)
        x86_ins(g, "fstp", "%st(0)");
}

static void count_to_rcx(struct cg *g, int64_t n)
{
    x86_imm64(g, n, "%rcx");
}

/* n bytes (at most IR_SMALL_COPY) from the address in %rcx to the one in %rdi, in
 * loads and stores of 8, 4, 2 and 1 bytes through %rax, at increasing offsets (so an
 * exact overlap, a structure assigned to itself, copies each byte onto itself). */
static void small_copy(struct cg *g, int64_t n)
{
    int64_t off = 0;

    while (off < n) {
        int64_t k = n - off >= 8 ? 8 : n - off >= 4 ? 4 : n - off >= 2 ? 2 : 1;
        char src[32], dst[32];

        if (off == 0) {
            (void)snprintf(src, sizeof src, "(%%rcx)");
            (void)snprintf(dst, sizeof dst, "(%%rdi)");
        } else {
            (void)snprintf(src, sizeof src, "%lld(%%rcx)", (long long)off);
            (void)snprintf(dst, sizeof dst, "%lld(%%rdi)", (long long)off);
        }
        if (k == 8) {
            x86_ins_fmt(g, "movq", "%s, %%rax", src);
            x86_ins_fmt(g, "movq", "%%rax, %s", dst);
        } else if (k == 4) {
            x86_ins_fmt(g, "movl", "%s, %%eax", src);
            x86_ins_fmt(g, "movl", "%%eax, %s", dst);
        } else if (k == 2) {
            x86_ins_fmt(g, "movzwl", "%s, %%eax", src);
            x86_ins_fmt(g, "movw", "%%ax, %s", dst);
        } else {
            x86_ins_fmt(g, "movzbl", "%s, %%eax", src);
            x86_ins_fmt(g, "movb", "%%al, %s", dst);
        }
        off += k;
    }
}

static void instruction(const struct frame *fr, const struct ir_ins *i,
                        const struct ir_block *next)
{
    struct cg *g = fr->g;
    char h[48];

    if (fr->ra && x86_reg_instruction(fr, i, next))
        return; /* written with the vregs where the allocation put them (x86reg.c) */
    switch (i->op) {
    case IR_CONST:
        constant(fr, i);
        return;
    case IR_ADDR:
        x86_address(fr, &i->mem, "%rax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_PARAM:
        param(fr, i);
        return;
    case IR_COPY:
        if (i->type == IT_F80 || i->type == IT_I128) {
            copy_home16(fr, i->dst, i->a);
            return;
        }
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_LOAD:
        load(fr, i);
        return;
    case IR_STORE:
        store(fr, i);
        return;
    case IR_ADD: case IR_SUB: case IR_MUL:
        if (IT_FLOATING(i->type)) {
            float_binary(fr, i);
            return;
        }
        binary(fr, i);
        return;
    case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM: case IR_AND: case IR_OR:
    case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
        binary(fr, i);
        return;
    case IR_FDIV:
        float_binary(fr, i);
        return;
    case IR_NEG: case IR_NOT:
        if (IT_FLOATING(i->type)) {
            float_neg(fr, i);
            return;
        }
        x86_load_reg(fr, i->a, "%eax", "%rax");
        if (i->type == IT_I64)
            x86_ins(g, i->op == IR_NEG ? "negq" : "notq", "%rax");
        else
            x86_ins(g, i->op == IR_NEG ? "negl" : "notl", "%eax");
        x86_trap_on_overflow(g, i);
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_SETCC:
        x86_flags_to_eax(g, compare(fr, i->cc, i->a, i->b), IT_FLOATING(i->type));
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_EXT:
        ext(fr, i);
        return;
    case IR_TRUNC: /* to I32 from I64, or to I64 from I128: the low bytes */
        if (i->type == IT_I32 && (x86_in_reg(fr, i->a) || x86_is_const(fr, i->a))) {
            x86_load_reg(fr, i->a, NULL, "%rax"); /* 14l: %eax is its low half */
            x86_store_reg(fr, i->dst, "%eax", "%rax");
            return;
        }
        x86_home(fr, i->a, h, sizeof h);
        if (i->type == IT_I64)
            x86_ins_fmt(g, "movq", "%s, %%rax", h);
        else
            x86_ins_fmt(g, "movl", "%s, %%eax", h);
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_HI:
        x86_home_at(fr, i->a, 8, h, sizeof h);
        x86_ins_fmt(g, "movq", "%s, %%rax", h);
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_PAIR:
        x86_load_reg(fr, i->a, NULL, "%rax");
        x86_home(fr, i->dst, h, sizeof h);
        x86_ins_fmt(g, "movq", "%%rax, %s", h);
        x86_load_reg(fr, i->b, NULL, "%rax");
        x86_home_at(fr, i->dst, 8, h, sizeof h);
        x86_ins_fmt(g, "movq", "%%rax, %s", h);
        return;
    case IR_UMULW:
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_load_reg(fr, i->b, "%ecx", "%rcx");
        x86_ins(g, "mulq", "%rcx");
        x86_home(fr, i->dst, h, sizeof h);
        x86_ins_fmt(g, "movq", "%%rax, %s", h);
        x86_home_at(fr, i->dst, 8, h, sizeof h);
        x86_ins_fmt(g, "movq", "%%rdx, %s", h);
        return;
    case IR_CLZ: case IR_CTZ: {
        int w = fr->f->vtype[i->a] == IT_I64;

        x86_load_reg(fr, i->a, "%eax", "%rax");
        if (i->op == IR_CTZ) {
            x86_ins(g, w ? "bsfq" : "bsfl", w ? "%rax, %rax" : "%eax, %eax");
        } else {
            /* bsr gives the index of the highest set bit: the count is 63 or 31 minus
             * it, which for an index in range is its exclusive or with 63 or 31 */
            x86_ins(g, w ? "bsrq" : "bsrl", w ? "%rax, %rax" : "%eax, %eax");
            x86_imm64(g, w ? 63 : 31, "%rcx");
            x86_ins(g, "xorl", "%ecx, %eax");
        }
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    }
    case IR_BSWAP:
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_ins(g, i->type == IT_I64 ? "bswapq" : "bswapl", i->type == IT_I64 ? "%rax" : "%eax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_COPYN:
        x86_address(fr, &i->mem, "%rdi");
        x86_load_reg(fr, i->b, NULL, "%rsi");
        x86_load_reg(fr, i->c, NULL, "%rcx");
        x86_ins(g, "rep movsb", NULL);
        return;
    case IR_VASTART:
        va_start_code(fr, i);
        return;
    case IR_ASM:
        asm_code(fr, i);
        return;
    case IR_XCHG: case IR_XADD: case IR_CMPXCHG:
        read_modify_write(fr, i);
        return;
    case IR_THREADPTR:
        x86_ins(g, "movq", "%fs:0, %rax");
        x86_store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_ITOF: case IR_FTOI: case IR_FCONV:
        float_convert(fr, i);
        return;
    case IR_CALL:
        call(fr, i);
        return;
    case IR_ZERO:
        x86_address(fr, &i->mem, "%rdi");
        count_to_rcx(g, i->imm);
        x86_ins(g, "xorl", "%eax, %eax");
        x86_ins(g, "rep stosb", NULL);
        return;
    case IR_COPYMEM:
        x86_address(fr, &i->mem, "%rdi");
        if (i->imm <= IR_SMALL_COPY && !i->is_volatile) {
            x86_load_reg(fr, i->b, NULL, "%rcx");
            small_copy(g, i->imm);
            return;
        }
        x86_load_reg(fr, i->b, NULL, "%rsi");
        count_to_rcx(g, i->imm);
        x86_ins(g, "rep movsb", NULL);
        return;
    case IR_JMP:
        if (i->t != next) {
            x86_label_ref(h, sizeof h, i->t);
            x86_ins(g, "jmp", h);
        }
        return;
    case IR_BR:
        x86_load_reg(fr, i->a, "%eax", "%rax");
        x86_ins(g, i->type == IT_I64 ? "testq" : "testl", i->type == IT_I64 ? "%rax, %rax"
                                                                        : "%eax, %eax");
        x86_branch(g, CC_NE, i->t, i->f, next);
        return;
    case IR_BRCMP: {
        int fc = compare(fr, i->cc, i->a, i->b);

        if (IT_FLOATING(i->type) && (fc == CC_EQ || fc == CC_NE)) {
            x86_flags_to_eax(g, fc, 1);
            x86_ins(g, "testl", "%eax, %eax");
            fc = CC_NE;
        }
        x86_branch(g, fc, i->t, i->f, next);
        return;
    }
    case IR_RET:
        if (i->agg != NULL && i->agg->ret_x87) {
            x86_slot_at(fr, i->mem.v, i->mem.off, h, sizeof h);
            x86_ins(g, "fldt", h);
        } else if (i->agg != NULL) {
            unsigned char kind[2], reg[2];
            unsigned n;

            ret_regs(i->agg, IT_NONE, kind, reg, &n);
            move_parts(fr, n, kind, reg, ret64, i->mem.v, i->mem.off, 0, 0);
        } else if (i->a != 0 && i->type == IT_I128) {
            unsigned char kind[2], reg[2];
            unsigned n;

            ret_regs(NULL, IT_I128, kind, reg, &n);
            move_parts(fr, n, kind, reg, ret64, 0, 0, i->a, 0);
        } else if (i->a != 0) {
            x86_home(fr, i->a, h, sizeof h);
            if (i->type == IT_F80)
                x86_ins(g, "fldt", h);
            else if (IT_FLOATING(i->type))
                x86_sse_fmt(g, "mov", i->type, "", "%s, %%xmm0", h);
            else
                x86_load_reg(fr, i->a, "%eax", "%rax");
        }
        if (fr->ra)
            x86_restore_saved(fr);
        x86_ins(g, "leave", NULL);
        x86_ins(g, "ret", NULL);
        return;
    case IR_TRAP:
        x86_ins(g, "ud2", NULL);
        return;
    default:
        return;
    }
}

/* Assigns frame offsets; the frame size, or -1 if it is too large. */
static int64_t layout(struct frame *fr)
{
    struct ir_func *f = fr->f;
    uint64_t off = 0, total;
    unsigned k, homes;

    fr->ra = f->loc != NULL;
    for (k = 1; k < f->nslots; k++) {
        struct ir_slot *s = &f->slots[k];
        uint64_t a = s->align > 16 ? 16 : s->align;

        if (s->incoming != 0 || s->promoted != 0)
            continue; /* in the caller's frame (x86_function), or a vreg now (14l) */
        if (s->size > IR_MAX_FRAME || off > IR_MAX_FRAME)
            return -1;
        off += s->size;
        off = (off + a - 1) & ~(a - 1);
        s->frame_off = -(int64_t)off;
    }
    fr->stride = 8;
    for (k = 1; k < f->nvregs; k++) {
        if (f->vtype[k] == IT_F80 || f->vtype[k] == IT_I128)
            fr->stride = 16;
    }
    off = (off + (uint64_t)fr->stride - 1) & ~((uint64_t)fr->stride - 1);
    /* homes of vregs 1 to nvregs - 1, and the scratch home nvregs; after register
     * allocation (14l) only the vregs that have one, then the scratch home */
    homes = !fr->ra ? f->nvregs : f->nhomes + (f->scratch ? 1u : 0u);
    if (off > IR_MAX_FRAME || (uint64_t)homes > (IR_MAX_FRAME - off) / (uint64_t)fr->stride)
        return -1;
    fr->vreg_base = -(int64_t)off;
    total = off + (uint64_t)fr->stride * homes;
    if (fr->ra) {
        /* the callee-saved registers the function uses, below the homes */
        for (k = 0; k < X86_NREGS; k++) {
            if (f->saved >> k & 1u) {
                total += 8;
                fr->save_off[k] = -(int64_t)total;
            }
        }
    }
    total = (total + 15) & ~(uint64_t)15;
    if (total > IR_MAX_FRAME)
        return -1;
    return (int64_t)total;
}

/* Lays out f's frame in both passes (and for --dump-ir), so that the frame limit is
 * found before anything is written; 0, or -1 after the error. */
int x86_frame(struct cg *g, struct ir_func *f)
{
    struct frame fr;

    memset(&fr, 0, sizeof fr);
    fr.g = g;
    fr.f = f;
    if (layout(&fr) < 0) {
        cg_error(g, f->file, f->line, "function frame too large: more than %llu bytes",
                 (unsigned long long)IR_MAX_FRAME);
        return -1;
    }
    return 0;
}

void x86_function(struct cg *g, struct ir_func *f)
{
    struct frame fr;
    const struct ir_block *b;
    int64_t size;

    memset(&fr, 0, sizeof fr);
    fr.g = g;
    fr.f = f;
    fr.params = NULL;
    size = layout(&fr);
    if (size < 0) {
        /* x86_frame() accepted this frame in pass 1 */
        cg_error(g, f->file, f->line, "internal error: frame layout");
        return;
    }
    fr.named_int = fr.named_sse = 0;
    fr.named_stack = 0;
    if (f->nparams != 0) {
        struct argdesc *desc = ir_alloc(g, f->nparams * sizeof *desc);
        unsigned k;

        fr.params = ir_alloc(g, f->nparams * sizeof *fr.params);
        if (fr.params == NULL || desc == NULL)
            return;
        for (k = 0; k < f->nparams; k++) {
            desc[k].type = f->ptype[k];
            desc[k].agg = f->pagg != NULL ? f->pagg[k] : NULL;
        }
        (void)classify(desc, f->nparams, fr.params, &fr.named_int, &fr.named_sse,
                       &fr.named_stack);
        /* an aggregate passed in memory stays where the caller put it */
        for (k = 1; k < f->nslots; k++) {
            struct ir_slot *s = &f->slots[k];

            if (s->incoming != 0 && s->incoming <= f->nparams)
                s->frame_off = 16 + (int64_t)fr.params[s->incoming - 1].off;
        }
    }
    out_section(g, SEC_TEXT);
    out_symbol_head(g, f->sym, f->global, 1);
    x86_ins(g, "pushq", "%rbp");
    x86_ins(g, "movq", "%rsp, %rbp");
    if (size != 0)
        x86_ins_fmt(g, "subq", "$%lld, %%rsp", (long long)size);
    if (fr.ra) {
        unsigned k;

        for (k = 0; k < X86_NREGS; k++) {
            if (f->saved >> k & 1u)
                x86_ins_fmt(g, "movq", "%s, %lld(%%rbp)", x86_reg_name(k, 8),
                            (long long)fr.save_off[k]);
        }
    }
    if (f->variadic) {
        /* the register save area (System V ABI 3.5.7): %rdi-%r9 at 0-40, %xmm0-7 at
         * 48-160 (16 bytes each; only the low 8 are ever read: no vector types) */
        unsigned k;
        char m[48];

        for (k = 0; k < 6; k++) {
            x86_slot_at(&fr, f->va_slot, 8 * (int64_t)k, m, sizeof m);
            x86_ins_fmt(g, "movq", "%s, %s", arg64[k], m);
        }
        for (k = 0; k < 8; k++) {
            x86_slot_at(&fr, f->va_slot, 48 + 16 * (int64_t)k, m, sizeof m);
            x86_ins_fmt(g, "movsd", "%%xmm%u, %s", k, m);
        }
    }
    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        out_fmt(g, ".LB%u:\n", b->id);
        for (i = b->head; i != NULL; i = i->next)
            instruction(&fr, i, b->next);
    }
}
