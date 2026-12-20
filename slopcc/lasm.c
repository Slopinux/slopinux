/*
 * __asm__ statements (14f, docs/slopcc/README.md §14): the subset Slopinux's sources
 * use, built as GCC documents "Extended Asm" for x86-64.
 *
 * Constraints (a constraint may combine several letters; the first supported class in
 * the order below is taken):
 *   a c d S D     the register %rax, %rcx, %rdx, %rsi or %rdi;
 *   r             a general register chosen among %rax %rcx %rdx %rsi %rdi %r8 %r9;
 *   x             an SSE register chosen among %xmm0-%xmm7 (float or double);
 *   t             the top of the x87 stack, %st (float, double or long double);
 *   m             the object itself in memory (an lvalue);
 *   0-9           an input in the same place as that output.
 * Modifiers: `=` (output), `+` (output that is also read), `&` (early clobber: every
 * operand gets its own register anyway). Anything else ("b" and the other callee-saved
 * registers, "i", "g", "q", "f", "u", several alternatives, operand modifiers such as
 * %k0) is refused as not supported yet: no source uses it.
 *
 * A register operand written inside parentheses in the template (a base or index
 * register of a memory reference) must be 64-bit: a narrower one is refused with an
 * error (the owners' decision of 2026-12-13, D-144).
 *
 * Clobbers: "memory" and "cc" need nothing (no value is kept in a register or in the
 * flags between IR instructions); %rax %rcx %rdx %rsi %rdi %r8-%r11 and %xmm0-%xmm15
 * are caller-saved and hold nothing either, but an operand is never placed in a
 * clobbered register. Callee-saved registers are refused (slopcc never saves them).
 *
 * The template's %N, %[name] and %% are resolved here (to operand markers); the back
 * end loads the inputs into their registers, writes the template with each operand's
 * name (a register named by the operand's size: %eax for an int, %rax for a long; a
 * memory operand as an address), and stores the outputs; the lowering then assigns
 * each output to its lvalue. GCC wraps the text in #APP/#NO_APP comments; slopcc
 * writes it alone, one line per template line.
 */

#include <string.h>

#include "ir.h"

#define NGP 9 /* rax rcx rdx rsi rdi r8 r9 r10 r11: x86.c's numbering */

static const char *const gp_names[NGP] = { "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9",
                                          "r10", "r11" };

struct opinfo {
    struct node *n;            /* the N_ASM_OPERAND */
    struct lval lv;            /* an output's or a memory input's lvalue */
    int match;                 /* an input tied to output N, else -1 */
    int fixed;                 /* a register letter's register, else -1 */
    unsigned char early;
    unsigned char pick;        /* 'r' or 'x': chosen below */
};

static int is_digit(uint32_t c)
{
    return c >= '0' && c <= '9';
}

/* The class of a constraint string; 0, or -1 after a refusal. */
static int constraint(struct cg *g, const struct node *op, struct ir_asmop *o,
                      struct opinfo *in, int is_out)
{
    const struct strlit *s = op->b->str;
    int have[128];
    size_t k;
    static const char fixed_letters[] = "acdSD";

    memset(have, 0, sizeof have);
    in->match = -1;
    in->fixed = -1;
    for (k = 0; k < s->count; k++) {
        uint32_t c = s->units[k];

        if (c == '=' || c == '+') {
            if (c == '+')
                o->in = 1;
            continue;
        }
        if (c == '&') {
            in->early = 1;
            continue;
        }
        if (!is_out && is_digit(c) && in->match < 0) {
            in->match = (int)(c - '0');
            continue;
        }
        if (c < 128 && strchr("acdSDrxtm", (int)c) != NULL) {
            have[c] = 1;
            continue;
        }
        cg_unsupported(g, op->file, op->line, "this __asm__ operand constraint (the "
                       "sources use only a, c, d, S, D, r, x, t, m and a matching digit)");
        return -1;
    }
    if (in->match >= 0)
        return 0;
    for (k = 0; k < 5; k++) {
        if (have[(int)fixed_letters[k]]) {
            static const int regs[5] = { 0, 1, 2, 3, 4 };

            if (in->fixed >= 0) {
                cg_unsupported(g, op->file, op->line, "__asm__ operand constraints naming "
                               "two registers");
                return -1;
            }
            in->fixed = regs[k];
        }
    }
    if (in->fixed >= 0) {
        o->kind = AO_REG;
        o->reg = (unsigned char)in->fixed;
    } else if (have['r']) {
        o->kind = AO_REG;
        in->pick = 'r';
    } else if (have['x']) {
        o->kind = AO_XMM;
        in->pick = 'x';
    } else if (have['t']) {
        o->kind = AO_X87;
    } else if (have['m']) {
        o->kind = AO_MEM;
    } else {
        cg_error(g, op->file, op->line, "asm operand constraint without a class");
        return -1;
    }
    return 0;
}

/* The operand's value size and IR type for its class; 0, or -1 after a refusal. */
static int operand_type(struct cg *g, const struct node *op, struct ir_asmop *o,
                        const struct type *t)
{
    if (o->kind == AO_MEM)
        return 0;
    if (o->kind == AO_REG) {
        if (!is_integer(t) && !is_pointer(t)) {
            cg_unsupported(g, op->file, op->line, "a non-integer __asm__ operand in a "
                           "general register");
            return -1;
        }
        if (cg_size(t) > 8) {
            cg_unsupported(g, op->file, op->line, "an __int128 __asm__ operand");
            return -1;
        }
        o->size = (unsigned char)cg_size(t);
        o->ftype = (unsigned char)cg_ir_type(g, t, op->file, op->line);
        return 0;
    }
    if (!is_floating(t) || (o->kind == AO_XMM && t->kind == TY_LDOUBLE)) {
        cg_unsupported(g, op->file, op->line, o->kind == AO_XMM ?
                       "an __asm__ operand in an SSE register that is not float or double" :
                       "an __asm__ operand on the x87 stack that is not floating");
        return -1;
    }
    o->ftype = (unsigned char)cg_ir_type(g, t, op->file, op->line);
    o->size = (unsigned char)cg_value_size(t);
    return 0;
}

/* The register a clobber names: 0-8 (general), 100 + N (%xmmN), 200 (no register:
 * memory, cc); -1 for a callee-saved register, -2 for an unknown name, -3 for the x87
 * stack ("st", "st(N)": refused, D-144; with "st" GCC takes a "t" input as popped by
 * the template, which slopcc does not model). */
static int clobber_reg(const struct strlit *s)
{
    static const char *const callee[] = { "rbx", "ebx", "bx", "bl", "rbp", "ebp", "rsp",
                                          "esp", "r12", "r13", "r14", "r15" };
    static const char *const free_names[] = { "memory", "cc" };
    static const char *const x87_names[] = { "st", "st(1)", "st(2)", "st(3)", "st(4)",
                                             "st(5)", "st(6)", "st(7)" };
    static const char *const alias[][4] = {
        { "rax", "eax", "ax", "al" }, { "rcx", "ecx", "cx", "cl" },
        { "rdx", "edx", "dx", "dl" }, { "rsi", "esi", "si", "sil" },
        { "rdi", "edi", "di", "dil" }, { "r8", "r8d", "r8w", "r8b" },
        { "r9", "r9d", "r9w", "r9b" }, { "r10", "r10d", "r10w", "r10b" },
        { "r11", "r11d", "r11w", "r11b" }
    };
    char name[16];
    size_t k, n = 0, start = 0;
    unsigned j;

    if (s->count > 0 && s->units[0] == '%')
        start = 1;
    for (k = start; k < s->count && n + 1 < sizeof name; k++) {
        if (s->units[k] >= 128)
            return -2;
        name[n++] = (char)s->units[k];
    }
    if (k < s->count)
        return -2;
    name[n] = '\0';
    for (j = 0; j < sizeof callee / sizeof callee[0]; j++)
        if (strcmp(name, callee[j]) == 0)
            return -1;
    for (j = 0; j < sizeof free_names / sizeof free_names[0]; j++)
        if (strcmp(name, free_names[j]) == 0)
            return 200;
    for (j = 0; j < sizeof x87_names / sizeof x87_names[0]; j++)
        if (strcmp(name, x87_names[j]) == 0)
            return -3;
    for (j = 0; j < NGP; j++) {
        unsigned w;

        for (w = 0; w < 4; w++)
            if (strcmp(name, alias[j][w]) == 0)
                return (int)j;
    }
    if (strncmp(name, "xmm", 3) == 0 && name[3] >= '0' && name[3] <= '9') {
        unsigned v = (unsigned)(name[3] - '0');

        if (name[4] >= '0' && name[4] <= '9' && name[5] == '\0')
            v = v * 10 + (unsigned)(name[4] - '0');
        else if (name[4] != '\0')
            return -2;
        return v < 16 ? 100 + (int)v : -2;
    }
    return -2;
}

/* Refuses the template of n for its character c: a NUL, "\1" (the operand mark of
 * template_text()) or one outside ASCII. */
void refuse_asm_char(struct cg *g, struct node *n, uint32_t c)
{
    cg_unsupported(g, n->file, n->line,
                   c == 0 ? "an __asm__ template with a NUL character" :
                   c == 1 ? "an __asm__ template with a \\1 character" :
                   "an __asm__ template with characters outside ASCII");
}

/* The template with %N, %[name] and %% resolved: "\1" and the operand's index (as
 * one byte, plus one) for an operand, "%" for "%%". addr[N] is set for an operand
 * written inside parentheses (a base or index register of a memory reference): the
 * parentheses of the template's own text are counted on each line (a newline or `;`
 * ends one); nothing else in the text is parsed. 0, or -1 after a refusal. */
static int template_text(struct cg *g, struct node *n, struct opinfo *info, unsigned nops,
                         struct ir_asm *a, unsigned char *addr)
{
    const struct strlit *s = n->b->str;
    char *out = ir_alloc(g, s->count * 2 + 1);
    size_t k, len = 0;
    unsigned depth = 0;

    if (out == NULL)
        return -1;
    for (k = 0; k < s->count; k++) {
        uint32_t c = s->units[k];
        unsigned idx;

        if (c >= 128 || c == 0 || c == 1) {
            refuse_asm_char(g, n, c);
            return -1;
        }
        if (c != '%') {
            if (c == '(')
                depth++;
            else if (c == ')' && depth > 0)
                depth--;
            else if (c == '\n' || c == ';')
                depth = 0;
            out[len++] = (char)c;
            continue;
        }
        if (k + 1 < s->count && s->units[k + 1] == '%') {
            out[len++] = '%';
            k++;
            continue;
        }
        if (k + 1 < s->count && is_digit(s->units[k + 1])) {
            idx = s->units[++k] - '0';
            if (k + 1 < s->count && is_digit(s->units[k + 1]))
                idx = idx * 10 + (s->units[++k] - '0');
        } else if (k + 1 < s->count && s->units[k + 1] == '[') {
            size_t e = k + 2;
            unsigned j;

            while (e < s->count && s->units[e] != ']')
                e++;
            idx = nops;
            for (j = 0; j < nops && e < s->count; j++) {
                const struct ident *id = info[j].n->name;
                size_t l = e - (k + 2), q;

                if (id == NULL || strlen(id->name) != l)
                    continue;
                for (q = 0; q < l && (uint32_t)(unsigned char)id->name[q] == s->units[k + 2 + q];
                     q++)
                    ;
                if (q == l)
                    idx = j;
            }
            if (idx == nops) {
                cg_error(g, n->file, n->line, "undefined named operand in an asm template");
                return -1;
            }
            k = e;
        } else {
            cg_unsupported(g, n->file, n->line, "this __asm__ template operand form (the "
                           "sources use only %N and %%)");
            return -1;
        }
        if (idx >= nops) {
            cg_error(g, n->file, n->line, "operand number out of range in an asm template");
            return -1;
        }
        if (depth > 0)
            addr[idx] = 1;
        out[len++] = '\1';
        out[len++] = (char)(idx + 1);
    }
    out[len] = '\0';
    a->text = out;
    a->len = len;
    return 0;
}

void lower_asm(struct cg *g, struct node *n)
{
    struct node *op, *c;
    unsigned nout = 0, nin = 0, nops, k, j, used_gp = 0, used_xmm = 0, x87_in = 0, x87_out = 0;
    struct ir_asm *a;
    struct opinfo *info;
    struct ir_ins *i;
    unsigned char *addr;

    for (op = n->a; op != NULL; op = op->next)
        nout++;
    for (op = n->c; op != NULL; op = op->next)
        nin++;
    nops = nout + nin;
    if (nops > 30) {
        cg_unsupported(g, n->file, n->line, "more than 30 __asm__ operands");
        return;
    }
    a = ir_alloc(g, sizeof *a);
    info = ir_alloc(g, (nops + 1) * sizeof *info);
    if (a == NULL || info == NULL)
        return;
    a->ops = ir_alloc(g, (nops + 1) * sizeof *a->ops);
    a->nops = nops;
    if (a->ops == NULL)
        return;
    /* clobbers */
    for (c = n->d; c != NULL; c = c->next) {
        int r = clobber_reg(c->str);

        if (r == -1) {
            cg_unsupported(g, c->file, c->line, "an __asm__ clobber of a callee-saved "
                           "register (no Slopinux source has one)");
            return;
        }
        if (r == -2) {
            cg_error(g, c->file, c->line, "unknown register name in an asm clobber");
            return;
        }
        if (r == -3) {
            cg_unsupported(g, c->file, c->line, "an __asm__ clobber of the x87 stack (\"st\" "
                           "or \"st(N)\"; no Slopinux source has one)");
            return;
        }
        if (r < NGP)
            used_gp |= 1u << r;
        else if (r >= 100 && r < 116)
            used_xmm |= 1u << (r - 100);
    }
    /* classes */
    for (op = n->a, k = 0; op != NULL; op = op->next, k++) {
        struct ir_asmop *o = &a->ops[k];

        info[k].n = op;
        o->out = 1;
        if (constraint(g, op, o, &info[k], 1) < 0)
            return;
    }
    for (op = n->c; op != NULL; op = op->next, k++) {
        struct ir_asmop *o = &a->ops[k];

        info[k].n = op;
        o->in = 1;
        if (constraint(g, op, o, &info[k], 0) < 0)
            return;
        if (info[k].match >= 0) {
            if ((unsigned)info[k].match >= nout || a->ops[info[k].match].kind == AO_MEM) {
                cg_error(g, op->file, op->line, "matching constraint does not refer to a "
                         "register output operand");
                return;
            }
            o->kind = a->ops[info[k].match].kind;
            info[k].fixed = info[info[k].match].fixed;
            info[k].pick = 0;
        }
    }
    /* fixed registers: not clobbered, not two inputs or two outputs in one */
    for (k = 0; k < nops; k++) {
        struct ir_asmop *o = &a->ops[k];

        if (o->kind == AO_X87) {
            if (o->in && !o->out)
                x87_in++;
            if (o->out)
                x87_out++;
            if (o->out && o->in)
                x87_in++;
        }
        if (info[k].fixed < 0 || info[k].match >= 0)
            continue;
        for (j = 0; j < k; j++) {
            if (info[j].fixed == info[k].fixed && info[j].match < 0 &&
                (a->ops[j].out == o->out || info[j].early || info[k].early ||
                 (a->ops[j].in && o->in))) {
                cg_error(g, info[k].n->file, info[k].n->line, "two asm operands in the same "
                         "register");
                return;
            }
        }
        if (used_gp & (1u << info[k].fixed)) {
            cg_error(g, info[k].n->file, info[k].n->line, "asm operand register conflicts "
                     "with the clobber list");
            return;
        }
    }
    if (x87_in > 1 || x87_out > 1) {
        cg_unsupported(g, n->file, n->line, "more than one __asm__ operand on the x87 stack");
        return;
    }
    for (k = 0; k < nops; k++)
        if (info[k].fixed >= 0)
            used_gp |= 1u << info[k].fixed;
    /* chosen registers, in operand order; a matching input takes its output's */
    for (k = 0; k < nops; k++) {
        struct ir_asmop *o = &a->ops[k];

        if (info[k].match >= 0) {
            o->reg = a->ops[info[k].match].reg;
            continue;
        }
        if (info[k].pick == 'r') {
            for (j = 0; j < 7 && (used_gp & (1u << j)); j++)
                ;
            if (j == 7) {
                cg_unsupported(g, info[k].n->file, info[k].n->line, "more __asm__ operands "
                               "in registers than slopcc has free");
                return;
            }
            used_gp |= 1u << j;
            o->reg = (unsigned char)j;
        } else if (info[k].pick == 'x') {
            for (j = 0; j < 8 && (used_xmm & (1u << j)); j++)
                ;
            if (j == 8) {
                cg_unsupported(g, info[k].n->file, info[k].n->line, "more __asm__ operands "
                               "in SSE registers than slopcc has free");
                return;
            }
            used_xmm |= 1u << j;
            o->reg = (unsigned char)j;
        }
    }
    /* a memory operand reached through a register needs %rcx or %rdi for its base */
    addr = ir_alloc(g, nops + 1);
    if (addr == NULL)
        return;
    memset(addr, 0, nops + 1);
    if (template_text(g, n, info, nops, a, addr) < 0)
        return;
    /* the operands' lvalues and values, outputs first, in order */
    for (k = 0; k < nops && !g->failed; k++) {
        struct ir_asmop *o = &a->ops[k];
        struct node *e = info[k].n->a;

        ir_located(g, info[k].n->file, info[k].n->line);
        if (o->out || o->kind == AO_MEM) {
            if (lower_lvalue(g, e, &info[k].lv) < 0)
                return;
            if (info[k].lv.field != NULL) {
                cg_unsupported(g, info[k].n->file, info[k].n->line, "a bit-field as an "
                               "__asm__ operand");
                return;
            }
            if (operand_type(g, info[k].n, o, info[k].lv.type) < 0)
                return;
            if (o->kind == AO_MEM) {
                o->mem = info[k].lv.mem;
                if (o->mem.base == MB_REG) {
                    unsigned base = (used_gp & (1u << 1)) == 0 ? 1 : (used_gp & (1u << 4)) == 0
                                    ? 4 : NGP;

                    if (base == NGP) {
                        cg_unsupported(g, info[k].n->file, info[k].n->line, "an __asm__ "
                                       "memory operand when %rcx and %rdi are both taken");
                        return;
                    }
                    used_gp |= 1u << base;
                    o->reg = (unsigned char)base;
                }
                continue;
            }
            o->dst = ir_vreg(g, o->ftype);
            if (o->in)
                o->v = lower_load(g, &info[k].lv);
            continue;
        }
        o->v = lower_rvalue(g, e);
        if (o->v == 0 || operand_type(g, info[k].n, o, e->ety) < 0)
            return;
    }
    if (g->failed)
        return;
    /* a register operand written as a base or index register must be a 64-bit one: the
     * owners' decision of 2026-12-13 (D-144); a narrow one would need 32-bit addressing,
     * which the assembler is not taught. Text the template writes itself is not checked
     * (it is the assembler's to refuse). */
    for (k = 0; k < nops; k++) {
        if (addr[k] && a->ops[k].kind == AO_REG && a->ops[k].size < 8) {
            cg_error(g, info[k].n->file, info[k].n->line, "__asm__ operand %u, a register "
                     "of %u bits, is a base or index register of a memory reference in the "
                     "template (decided: only 64-bit address registers, D-144); use a 64-bit "
                     "operand (long, unsigned long or a pointer)", k,
                     (unsigned)a->ops[k].size * 8);
            return;
        }
    }
    ir_located(g, n->file, n->line);
    i = ir_ins(g, IR_ASM, IT_NONE);
    if (i == NULL)
        return;
    i->asm_ = a;
    for (k = 0; k < nout && !g->failed; k++) {
        if (a->ops[k].kind != AO_MEM)
            (void)lower_store(g, &info[k].lv, a->ops[k].dst);
    }
}

const char *asm_reg_name(unsigned reg, unsigned size)
{
    static const char *const n32[NGP] = { "eax", "ecx", "edx", "esi", "edi", "r8d", "r9d",
                                          "r10d", "r11d" };
    static const char *const n16[NGP] = { "ax", "cx", "dx", "si", "di", "r8w", "r9w",
                                          "r10w", "r11w" };
    static const char *const n8[NGP] = { "al", "cl", "dl", "sil", "dil", "r8b", "r9b",
                                         "r10b", "r11b" };

    if (reg >= NGP)
        return "?";
    switch (size) {
    case 1: return n8[reg];
    case 2: return n16[reg];
    case 4: return n32[reg];
    default: return gp_names[reg];
    }
}
