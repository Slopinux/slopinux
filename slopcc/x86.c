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

#include "ir.h"

static const char *const arg64[6] = { "%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9" };
static const char *const arg32[6] = { "%edi", "%esi", "%edx", "%ecx", "%r8d", "%r9d" };

struct frame {
    struct cg *g;
    struct ir_func *f;
    int64_t vreg_base;       /* home of vreg v: vreg_base - 8 * v (from %rbp) */
};

static void ins(struct cg *g, const char *mnemonic, const char *operands)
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
static void ins_fmt(struct cg *g, const char *mnemonic, const char *fmt, ...)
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

/* "-N(%rbp)": the home of vreg v. */
static void home(const struct frame *fr, unsigned v, char *buf, size_t size)
{
    (void)snprintf(buf, size, "%lld(%%rbp)", (long long)(fr->vreg_base - 8 * (int64_t)v));
}

static int is64(const struct frame *fr, unsigned v)
{
    return fr->f->vtype[v] == IT_I64;
}

/* Loads vreg v into the scratch register named r32 / r64 by its width. */
static void load_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64)
{
    char h[48];

    home(fr, v, h, sizeof h);
    if (is64(fr, v))
        ins_fmt(fr->g, "movq", "%s, %s", h, r64);
    else
        ins_fmt(fr->g, "movl", "%s, %s", h, r32);
}

static void store_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64)
{
    char h[48];

    home(fr, v, h, sizeof h);
    if (is64(fr, v))
        ins_fmt(fr->g, "movq", "%s, %s", r64, h);
    else
        ins_fmt(fr->g, "movl", "%s, %s", r32, h);
}

/*
 * The operand text of memory operand m, in buf (MEM_TEXT bytes) or, for a symbol name
 * too long for it, in the code generator's scratch buffer (room for the longest name
 * was made before the writing pass); a vreg base is loaded into `base` (a 64-bit
 * scratch register) first. Only a symbol name has no bounded length.
 */
#define MEM_TEXT 64

static const char *mem_text(const struct frame *fr, const struct ir_mem *m, const char *base,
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
    default: {
        char h[48];

        home(fr, m->v, h, sizeof h);
        ins_fmt(g, "movq", "%s, %s", h, base);
        if (m->off == 0)
            (void)snprintf(buf, MEM_TEXT, "(%s)", base);
        else
            (void)snprintf(buf, MEM_TEXT, "%lld(%s)", (long long)m->off, base);
        return buf;
    }
    }
}

/* The address of memory operand m in the 64-bit scratch register `to`, which also serves
 * as the operand's base. */
static void address(const struct frame *fr, const struct ir_mem *m, const char *to)
{
    struct cg *g = fr->g;
    char buf[MEM_TEXT];

    if (m->base == MB_SYMBOL && m->sym->is_tls) {
        ins_fmt(g, "movq", "%%fs:0, %s", to);
        if (m->off == 0)
            ins_fmt(g, "addq", "$%s@tpoff, %s", m->sym->name, to);
        else
            ins_fmt(g, "addq", "$%s@tpoff%+lld, %s", m->sym->name, (long long)m->off, to);
        return;
    }
    ins_fmt(g, "leaq", "%s, %s", mem_text(fr, m, to, buf), to);
}

static const char *cc_suffix(int cc)
{
    static const char *const s[] = { "e", "ne", "l", "le", "g", "ge", "b", "be", "a", "ae" };

    return s[cc];
}

static int invert_cc(int cc)
{
    static const int inv[] = { CC_NE, CC_EQ, CC_GE, CC_GT, CC_LE, CC_LT, CC_UGE, CC_UGT,
                               CC_ULE, CC_ULT };

    return inv[cc];
}

static void label_ref(char *buf, size_t size, const struct ir_block *b)
{
    (void)snprintf(buf, size, ".LB%u", b->id);
}

/* Jumps to t when the flags say cc, else to f; `next` is the block laid out next. */
static void branch(struct cg *g, int cc, const struct ir_block *t, const struct ir_block *f,
                   const struct ir_block *next)
{
    char lt[32], lf[32], mn[8];

    label_ref(lt, sizeof lt, t);
    label_ref(lf, sizeof lf, f);
    if (t == next) {
        (void)snprintf(mn, sizeof mn, "j%s", cc_suffix(invert_cc(cc)));
        ins(g, mn, lf);
        return;
    }
    (void)snprintf(mn, sizeof mn, "j%s", cc_suffix(cc));
    ins(g, mn, lt);
    if (f != next)
        ins(g, "jmp", lf);
}

static void imm64(struct cg *g, int64_t v, const char *reg)
{
    if (v >= INT32_MIN && v <= INT32_MAX)
        ins_fmt(g, "movq", "$%lld, %s", (long long)v, reg);
    else
        ins_fmt(g, "movabsq", "$%lld, %s", (long long)v, reg);
}

static void binary(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const ops[] = { "add", "sub", "imul", NULL, NULL, NULL, NULL,
                                       "and", "or", "xor", "shl", "sar", "shr" };
    struct cg *g = fr->g;
    int w = i->type == IT_I64;
    const char *ax = w ? "%rax" : "%eax", *cx = w ? "%rcx" : "%ecx";
    char mn[16];

    load_reg(fr, i->a, "%eax", "%rax");
    load_reg(fr, i->b, "%ecx", "%rcx");
    switch (i->op) {
    case IR_SDIV: case IR_SREM:
        ins(g, w ? "cqto" : "cltd", NULL);
        ins(g, w ? "idivq" : "idivl", cx);
        break;
    case IR_UDIV: case IR_UREM:
        ins(g, "xorl", "%edx, %edx");
        ins(g, w ? "divq" : "divl", cx);
        break;
    case IR_SHL: case IR_SAR: case IR_SHR:
        (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_ADD], w ? 'q' : 'l');
        ins_fmt(g, mn, "%%cl, %s", ax);
        break;
    default:
        (void)snprintf(mn, sizeof mn, "%s%c", ops[i->op - IR_ADD], w ? 'q' : 'l');
        ins_fmt(g, mn, "%s, %s", cx, ax);
        break;
    }
    if (i->op == IR_SREM || i->op == IR_UREM)
        store_reg(fr, i->dst, "%edx", "%rdx");
    else
        store_reg(fr, i->dst, "%eax", "%rax");
}

static void load(const struct frame *fr, const struct ir_ins *i)
{
    char buf[MEM_TEXT];
    const char *m = mem_text(fr, &i->mem, "%rcx", buf);

    switch (i->size) {
    case 1: ins_fmt(fr->g, i->sign ? "movsbl" : "movzbl", "%s, %%eax", m); break;
    case 2: ins_fmt(fr->g, i->sign ? "movswl" : "movzwl", "%s, %%eax", m); break;
    case 4: ins_fmt(fr->g, "movl", "%s, %%eax", m); break;
    default: ins_fmt(fr->g, "movq", "%s, %%rax", m); break;
    }
    store_reg(fr, i->dst, "%eax", "%rax");
}

static void store(const struct frame *fr, const struct ir_ins *i)
{
    static const char *const mn[] = { NULL, "movb", "movw", NULL, "movl", NULL, NULL, NULL,
                                      "movq" };
    static const char *const xchg[] = { NULL, "xchgb", "xchgw", NULL, "xchgl", NULL, NULL,
                                        NULL, "xchgq" };
    static const char *const reg[] = { NULL, "%al", "%ax", NULL, "%eax", NULL, NULL, NULL,
                                       "%rax" };
    char buf[MEM_TEXT];
    const char *m;

    load_reg(fr, i->a, "%eax", "%rax");
    m = mem_text(fr, &i->mem, "%rcx", buf);
    ins_fmt(fr->g, i->order == MO_SEQ_CST ? xchg[i->size] : mn[i->size], "%s, %s",
            reg[i->size], m);
}

static void ext(const struct frame *fr, const struct ir_ins *i)
{
    load_reg(fr, i->a, "%eax", "%rax");
    switch (i->size) {
    case 1: ins(fr->g, i->sign ? "movsbl" : "movzbl", "%al, %eax"); break;
    case 2: ins(fr->g, i->sign ? "movswl" : "movzwl", "%ax, %eax"); break;
    default:
        if (i->sign)
            ins(fr->g, "movslq", "%eax, %rax");
        else
            ins(fr->g, "movl", "%eax, %eax");
        break;
    }
    store_reg(fr, i->dst, "%eax", "%rax");
}

static void compare(const struct frame *fr, const struct ir_ins *i)
{
    load_reg(fr, i->a, "%eax", "%rax");
    load_reg(fr, i->b, "%ecx", "%rcx");
    ins(fr->g, i->type == IT_I64 ? "cmpq" : "cmpl", i->type == IT_I64 ? "%rcx, %rax"
                                                                      : "%ecx, %eax");
}

static void call(const struct frame *fr, const struct ir_ins *i)
{
    struct cg *g = fr->g;
    unsigned nstack = i->nargs > 6 ? i->nargs - 6 : 0, k;
    uint64_t area = ((uint64_t)nstack * 8 + 15) & ~(uint64_t)15;
    char h[48];

    if (area != 0)
        ins_fmt(g, "subq", "$%llu, %%rsp", (unsigned long long)area);
    for (k = 6; k < i->nargs; k++) {
        home(fr, i->args[k], h, sizeof h);
        ins_fmt(g, "movq", "%s, %%rax", h);
        ins_fmt(g, "movq", "%%rax, %llu(%%rsp)", (unsigned long long)(k - 6) * 8);
    }
    for (k = 0; k < i->nargs && k < 6; k++)
        load_reg(fr, i->args[k], arg32[k], arg64[k]);
    if (i->sym == NULL) {
        home(fr, i->a, h, sizeof h);
        ins_fmt(g, "movq", "%s, %%r11", h);
    }
    if (i->sign)
        ins(g, "movl", "$0, %eax");
    if (i->sym != NULL)
        ins(g, "call", i->sym->name);
    else
        ins(g, "call", "*%r11");
    if (area != 0)
        ins_fmt(g, "addq", "$%llu, %%rsp", (unsigned long long)area);
    if (i->dst != 0)
        store_reg(fr, i->dst, "%eax", "%rax");
}

static void count_to_rcx(struct cg *g, int64_t n)
{
    imm64(g, n, "%rcx");
}

static void instruction(const struct frame *fr, const struct ir_ins *i,
                        const struct ir_block *next)
{
    struct cg *g = fr->g;
    char h[48];

    switch (i->op) {
    case IR_CONST:
        home(fr, i->dst, h, sizeof h);
        if (i->type == IT_I32) {
            ins_fmt(g, "movl", "$%lld, %s", (long long)(int32_t)(uint32_t)(uint64_t)i->imm, h);
        } else if (i->imm >= INT32_MIN && i->imm <= INT32_MAX) {
            ins_fmt(g, "movq", "$%lld, %s", (long long)i->imm, h);
        } else {
            imm64(g, i->imm, "%rax");
            ins_fmt(g, "movq", "%%rax, %s", h);
        }
        return;
    case IR_ADDR:
        address(fr, &i->mem, "%rax");
        store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_PARAM:
        if (i->imm < 6) {
            store_reg(fr, i->dst, arg32[i->imm], arg64[i->imm]);
        } else {
            int64_t off = 16 + 8 * (i->imm - 6);

            if (i->type == IT_I64)
                ins_fmt(g, "movq", "%lld(%%rbp), %%rax", (long long)off);
            else
                ins_fmt(g, "movl", "%lld(%%rbp), %%eax", (long long)off);
            store_reg(fr, i->dst, "%eax", "%rax");
        }
        return;
    case IR_COPY:
        load_reg(fr, i->a, "%eax", "%rax");
        store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_LOAD:
        load(fr, i);
        return;
    case IR_STORE:
        store(fr, i);
        return;
    case IR_ADD: case IR_SUB: case IR_MUL: case IR_SDIV: case IR_UDIV: case IR_SREM:
    case IR_UREM: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR:
    case IR_SHR:
        binary(fr, i);
        return;
    case IR_NEG: case IR_NOT:
        load_reg(fr, i->a, "%eax", "%rax");
        if (i->type == IT_I64)
            ins(g, i->op == IR_NEG ? "negq" : "notq", "%rax");
        else
            ins(g, i->op == IR_NEG ? "negl" : "notl", "%eax");
        store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_SETCC: {
        char mn[8];

        compare(fr, i);
        (void)snprintf(mn, sizeof mn, "set%s", cc_suffix(i->cc));
        ins(g, mn, "%al");
        ins(g, "movzbl", "%al, %eax");
        store_reg(fr, i->dst, "%eax", "%rax");
        return;
    }
    case IR_EXT:
        ext(fr, i);
        return;
    case IR_TRUNC:
        home(fr, i->a, h, sizeof h);
        ins_fmt(g, "movl", "%s, %%eax", h);
        store_reg(fr, i->dst, "%eax", "%rax");
        return;
    case IR_CALL:
        call(fr, i);
        return;
    case IR_ZERO:
        address(fr, &i->mem, "%rdi");
        count_to_rcx(g, i->imm);
        ins(g, "xorl", "%eax, %eax");
        ins(g, "rep stosb", NULL);
        return;
    case IR_COPYMEM:
        address(fr, &i->mem, "%rdi");
        home(fr, i->b, h, sizeof h);
        ins_fmt(g, "movq", "%s, %%rsi", h);
        count_to_rcx(g, i->imm);
        ins(g, "rep movsb", NULL);
        return;
    case IR_JMP:
        if (i->t != next) {
            label_ref(h, sizeof h, i->t);
            ins(g, "jmp", h);
        }
        return;
    case IR_BR:
        load_reg(fr, i->a, "%eax", "%rax");
        ins(g, i->type == IT_I64 ? "testq" : "testl", i->type == IT_I64 ? "%rax, %rax"
                                                                        : "%eax, %eax");
        branch(g, CC_NE, i->t, i->f, next);
        return;
    case IR_BRCMP:
        compare(fr, i);
        branch(g, i->cc, i->t, i->f, next);
        return;
    case IR_RET:
        if (i->a != 0)
            load_reg(fr, i->a, "%eax", "%rax");
        ins(g, "leave", NULL);
        ins(g, "ret", NULL);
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
    unsigned k;

    for (k = 1; k < f->nslots; k++) {
        struct ir_slot *s = &f->slots[k];
        uint64_t a = s->align > 16 ? 16 : s->align;

        if (s->size > IR_MAX_FRAME || off > IR_MAX_FRAME)
            return -1;
        off += s->size;
        off = (off + a - 1) & ~(a - 1);
        s->frame_off = -(int64_t)off;
    }
    off = (off + 7) & ~(uint64_t)7;
    if (off > IR_MAX_FRAME || (uint64_t)f->nvregs > (IR_MAX_FRAME - off) / 8)
        return -1;
    fr->vreg_base = -(int64_t)off;
    total = off + 8 * (uint64_t)f->nvregs;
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

    fr.g = g;
    fr.f = f;
    size = layout(&fr);
    if (size < 0) {
        /* x86_frame() accepted this frame in pass 1 */
        cg_error(g, f->file, f->line, "internal error: frame layout");
        return;
    }
    out_section(g, SEC_TEXT);
    out_symbol_head(g, f->sym, f->global, 1);
    ins(g, "pushq", "%rbp");
    ins(g, "movq", "%rsp, %rbp");
    if (size != 0)
        ins_fmt(g, "subq", "$%lld, %%rsp", (long long)size);
    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        out_fmt(g, ".LB%u:\n", b->id);
        for (i = b->head; i != NULL; i = i->next)
            instruction(&fr, i, b->next);
    }
}
