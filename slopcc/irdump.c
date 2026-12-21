/*
 * slopcc --dump-ir: the IR of every function and static object as text (ir.h,
 * docs/slopcc/README.md §10 "IR and its dump"), the oracle of the hand-checked cases
 * tests/slopcc/codegen/NAME.ir and the form in which 14l shows its transformations.
 * One line per instruction:
 *
 *   function f [global] params 2 vregs 7
 *     slot 1 x: size 4, align 4
 *     B3:
 *       v1:i32 = param 0
 *       store.4 [slot1+0], v1
 *       v3:i32 = load.4s [slot1+0]
 *       v4:i32 = add v2, v3
 *       brcmp lt.i32 v4, v5 ? B4 : B5
 *       v6:i64 = call f(v1, v2)  (%al set)
 *       ret.i32 v6
 *   data x [global] .data size 16 align 8
 *     bytes 1 0 0 0
 *     zero 4
 *     addr .Lstr0+0
 *
 * Block numbers are the labels the assembly uses (.LB3). Memory operands are
 * [slotN+OFF], [SYMBOL+OFF], [SYMBOL@tpoff+OFF] (a thread-local object) or [vN+OFF],
 * OFF signed. A read or `=` of an atomic object is `load.4s seq_cst`, `store.4 seq_cst`;
 * the __atomic_* builtins name their order: `load.4s acquire`, `v5:i32 = xadd.4s acq_rel
 * [v1+0], v4`, `v6:i32 = cmpxchg.4s acquire relaxed [v1+0], v4, v5` (the value expected,
 * then the new one). An __asm__ outside a function is `asm "TEXT"`.
 */

#include <stdio.h>

#include "ir.h"

static const char *type_name(int t)
{
    static const char *const names[] = { "none", "i32", "i64", "f32", "f64", "f80", "i128" };

    return t >= IT_NONE && t <= IT_I128 ? names[t] : "?";
}

/* An aggregate's class: "agg N int,sse", "agg N memory" or "agg N x87". */
static void agg(struct cg *g, const struct ir_agg *a)
{
    static const char *const k[] = { "none", "int", "sse" };

    out_fmt(g, "agg %llu ", (unsigned long long)a->size);
    if (a->ret_x87)
        out_str(g, "x87");
    else if (a->memory)
        out_str(g, "memory");
    else if (a->n == 2)
        out_fmt(g, "%s,%s", k[a->cls[0]], k[a->cls[1]]);
    else
        out_str(g, k[a->cls[0]]);
}

/* A floating constant as an exact hexadecimal floating value (sfval.c). */
static void float_const(struct cg *g, const struct ir_ins *i)
{
    char text[64];
    int kind = i->type == IT_F32 ? TY_FLOAT : i->type == IT_F64 ? TY_DOUBLE : TY_LDOUBLE;

    fv_text(fv_decode(kind, (uint64_t)i->imm, i->imm_hi), text, sizeof text);
    out_fmt(g, "const %s\n", text);
}

static void mem(struct cg *g, const struct ir_mem *m)
{
    switch (m->base) {
    case MB_FRAME: out_fmt(g, "[slot%u%+lld]", m->v, (long long)m->off); break;
    case MB_SYMBOL:
        out_fmt(g, "[%s%s%+lld]", m->sym->name, m->sym->is_tls ? "@tpoff" : "",
                (long long)m->off);
        break;
    default: out_fmt(g, "[v%u%+lld]", m->v, (long long)m->off); break;
    }
}

static const char *order_name(int order)
{
    static const char *const names[] = { "", " relaxed", " acquire", " release", " acq_rel",
                                         " seq_cst" };

    return order >= MO_NONE && order <= MO_SEQ_CST ? names[order] : " ?";
}

static void dst(struct cg *g, const struct ir_func *f, unsigned v)
{
    out_fmt(g, "v%u:%s = ", v, type_name(f->vtype[v]));
}

static void instruction(struct cg *g, const struct ir_func *f, const struct ir_ins *i)
{
    unsigned k;

    out_str(g, "    ");
    switch (i->op) {
    case IR_CONST:
        dst(g, f, i->dst);
        if (IT_FLOATING(i->type))
            float_const(g, i);
        else
            out_fmt(g, "const %lld\n", (long long)i->imm);
        return;
    case IR_ADDR:
        dst(g, f, i->dst);
        out_str(g, "addr ");
        mem(g, &i->mem);
        out_str(g, "\n");
        return;
    case IR_PARAM:
        if (i->agg != NULL) {
            out_str(g, "param ");
            mem(g, &i->mem);
            out_fmt(g, ", %lld ", (long long)i->imm);
            agg(g, i->agg);
            out_str(g, "\n");
            return;
        }
        dst(g, f, i->dst);
        out_fmt(g, "param %lld\n", (long long)i->imm);
        return;
    case IR_LOAD:
        dst(g, f, i->dst);
        out_fmt(g, "load.%u%s%s%s ", (unsigned)i->size,
                i->size < 8 && !IT_FLOATING(i->type) ? (i->sign ? "s" : "z") : "",
                i->is_volatile ? " volatile" : "", order_name(i->order));
        mem(g, &i->mem);
        out_str(g, "\n");
        return;
    case IR_XCHG: case IR_XADD: case IR_CMPXCHG:
        dst(g, f, i->dst);
        out_fmt(g, "%s.%u%s%s%s%s ", ir_op_name(i->op), (unsigned)i->size,
                i->size < 8 ? (i->sign ? "s" : "z") : "", i->is_volatile ? " volatile" : "",
                order_name(i->order),
                i->op == IR_CMPXCHG ? order_name(i->fail_order) : "");
        mem(g, &i->mem);
        out_fmt(g, ", v%u", i->a);
        if (i->op == IR_CMPXCHG)
            out_fmt(g, ", v%u", i->b);
        out_str(g, "\n");
        return;
    case IR_THREADPTR:
        dst(g, f, i->dst);
        out_str(g, "threadptr\n");
        return;
    case IR_STORE:
        out_fmt(g, "store.%u%s%s ", (unsigned)i->size, i->is_volatile ? " volatile" : "",
                order_name(i->order));
        mem(g, &i->mem);
        out_fmt(g, ", v%u\n", i->a);
        return;
    case IR_SETCC:
        dst(g, f, i->dst);
        out_fmt(g, "set %s.%s v%u, v%u\n", ir_cc_name(i->cc), type_name(i->type), i->a, i->b);
        return;
    case IR_EXT:
        dst(g, f, i->dst);
        out_fmt(g, "ext.%u%s v%u\n", (unsigned)i->size, i->sign ? "s" : "z", i->a);
        return;
    case IR_CALL:
        if (i->dst != 0)
            dst(g, f, i->dst);
        out_str(g, "call ");
        if (i->sym != NULL)
            out_str(g, i->sym->name);
        else
            out_fmt(g, "*v%u", i->a);
        out_str(g, "(");
        for (k = 0; k < i->nargs; k++) {
            if (i->aggs != NULL && i->aggs[k].cls != NULL) {
                out_str(g, k == 0 ? "" : ", ");
                if (i->aggs[k].cls->memory)
                    out_fmt(g, "[v%u] ", i->args[k]);
                else
                    out_fmt(g, "[slot%u] ", i->aggs[k].slot);
                agg(g, i->aggs[k].cls);
            } else {
                out_fmt(g, "%sv%u", k == 0 ? "" : ", ", i->args[k]);
            }
        }
        out_str(g, ")");
        if (i->agg != NULL) {
            out_str(g, " -> ");
            mem(g, &i->mem);
            out_str(g, " ");
            agg(g, i->agg);
        }
        out_str(g, i->sign ? "  (%al set)\n" : "\n");
        return;
    case IR_ZERO:
        out_str(g, "zero ");
        mem(g, &i->mem);
        out_fmt(g, ", %lld\n", (long long)i->imm);
        return;
    case IR_COPYMEM:
        out_str(g, i->is_volatile ? "copymem volatile " : "copymem ");
        mem(g, &i->mem);
        out_fmt(g, ", [v%u], %lld\n", i->b, (long long)i->imm);
        return;
    case IR_JMP:
        out_fmt(g, "jmp B%u\n", i->t->id);
        return;
    case IR_BR:
        out_fmt(g, "br v%u ? B%u : B%u\n", i->a, i->t->id, i->f->id);
        return;
    case IR_BRCMP:
        out_fmt(g, "brcmp %s.%s v%u, v%u ? B%u : B%u\n", ir_cc_name(i->cc), type_name(i->type),
                i->a, i->b, i->t->id, i->f->id);
        return;
    case IR_COPYN:
        out_str(g, "copyn ");
        mem(g, &i->mem);
        out_fmt(g, ", [v%u], v%u\n", i->b, i->c);
        return;
    case IR_VASTART:
        out_fmt(g, "vastart [v%u]\n", i->a);
        return;
    case IR_ASM: {
        size_t p;

        out_str(g, "asm \"");
        for (p = 0; p < i->asm_->len; p++) {
            char c = i->asm_->text[p];

            if (c == '\1' && p + 1 < i->asm_->len)
                out_fmt(g, "%%%u", (unsigned)(unsigned char)i->asm_->text[++p] - 1u);
            else if (c == '\n')
                out_str(g, "\\n");
            else
                out_put(g, &c, 1);
        }
        out_str(g, "\"");
        for (k = 0; k < i->asm_->nops; k++) {
            const struct ir_asmop *o = &i->asm_->ops[k];
            static const char *const kinds[] = { "reg", "xmm", "x87", "mem" };

            out_fmt(g, " %s%u", kinds[o->kind], (unsigned)o->reg);
            if (o->kind == AO_MEM) {
                out_str(g, " ");
                mem(g, &o->mem);
            }
            if (o->in && o->kind != AO_MEM)
                out_fmt(g, " <- v%u", o->v);
            if (o->out && o->kind != AO_MEM)
                out_fmt(g, " -> v%u", o->dst);
        }
        out_str(g, "\n");
        return;
    }
    case IR_RET:
        if (i->agg != NULL) {
            out_str(g, "ret ");
            mem(g, &i->mem);
            out_str(g, " ");
            agg(g, i->agg);
            out_str(g, "\n");
            return;
        }
        if (i->a != 0)
            out_fmt(g, "ret.%s v%u\n", type_name(i->type), i->a);
        else
            out_str(g, "ret\n");
        return;
    case IR_TRAP:
        out_str(g, "trap\n");
        return;
    default:
        dst(g, f, i->dst);
        if (i->trapv) {
            /* 14k: the trap block when the signed result overflows */
            if (i->b != 0)
                out_fmt(g, "%s.trapv v%u, v%u -> B%u\n", ir_op_name(i->op), i->a, i->b,
                        i->t->id);
            else
                out_fmt(g, "%s.trapv v%u -> B%u\n", ir_op_name(i->op), i->a, i->t->id);
            return;
        }
        if (i->b != 0)
            out_fmt(g, "%s v%u, v%u\n", ir_op_name(i->op), i->a, i->b);
        else
            out_fmt(g, "%s v%u\n", ir_op_name(i->op), i->a);
        return;
    }
}

/* After register allocation (-O1, 14l): where each vreg an instruction names lives,
 * and the callee-saved registers the function saves. */
static void locations(struct cg *g, const struct ir_func *f)
{
    static const char *const regs[X86_NREGS] = { "%rax", "%rcx", "%rdx", "%rsi", "%rdi",
                                                 "%r8", "%r9", "%r10", "%r11", "%rbx",
                                                 "%r12", "%r13", "%r14", "%r15" };
    unsigned v, k;

    out_str(g, "  locations:");
    for (v = 1; v < f->nvregs; v++) {
        if (f->loc[v] >= RL_REG)
            out_fmt(g, " v%u=%s", v, regs[f->loc[v] - RL_REG]);
        else if (f->loc[v] == RL_CONST)
            out_fmt(g, " v%u=const", v);
        else if (f->hidx[v] != 0)
            out_fmt(g, " v%u=home", v);
    }
    out_str(g, "\n  saved:");
    for (k = 0; k < X86_NREGS; k++) {
        if (f->saved >> k & 1u)
            out_fmt(g, " %s", regs[k]);
    }
    out_str(g, "\n");
}

void dump_function(struct cg *g, struct ir_func *f)
{
    const struct ir_block *b;
    unsigned k;

    out_fmt(g, "function %s%s params %u vregs %u%s\n", f->sym->name,
            f->global ? " [global]" : "", f->nparams, f->nvregs - 1,
            f->variadic ? " variadic" : "");
    for (k = 1; k < f->nslots; k++) {
        out_fmt(g, "  slot %u %s: size %llu, align %llu", k,
                f->slots[k].name != NULL ? f->slots[k].name : "(temporary)",
                (unsigned long long)f->slots[k].size, (unsigned long long)f->slots[k].align);
        if (f->slots[k].incoming != 0)
            out_fmt(g, ", incoming parameter %u", f->slots[k].incoming - 1);
        if (f->slots[k].promoted != 0)
            out_fmt(g, ", promoted to v%u", f->slots[k].promoted);
        out_str(g, "\n");
    }
    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        out_fmt(g, "  B%u:\n", b->id);
        for (i = b->head; i != NULL; i = i->next)
            instruction(g, f, i);
    }
    if (f->loc != NULL)
        locations(g, f);
}

void dump_file_asm(struct cg *g, const struct strlit *s)
{
    size_t k;

    out_str(g, "asm \"");
    for (k = 0; k < s->count; k++) {
        char c = (char)s->units[k];

        if (c == '\n')
            out_str(g, "\\n");
        else
            out_put(g, &c, 1);
    }
    out_str(g, "\"\n");
}

void dump_data(struct cg *g, const struct ir_data *d)
{
    static const char *const sec[] = { ".text", ".data", ".rodata", ".bss", ".tdata",
                                       ".tbss" };
    const struct ir_item *it;

    out_fmt(g, "data %s%s %s size %llu align %llu\n", d->sym->name, d->global ? " [global]" : "",
            sec[d->section], (unsigned long long)d->size, (unsigned long long)d->align);
    for (it = d->items; it != NULL; it = it->next) {
        uint64_t j;

        switch (it->kind) {
        case DI_BYTES:
            out_str(g, "  bytes");
            for (j = 0; j < it->size; j++)
                out_fmt(g, " %u", (unsigned)it->bytes[j]);
            out_str(g, "\n");
            break;
        case DI_ZERO:
            out_fmt(g, "  zero %llu\n", (unsigned long long)it->size);
            break;
        default:
            out_fmt(g, "  addr %s%+lld\n", it->sym->name, (long long)it->addend);
            break;
        }
    }
}
