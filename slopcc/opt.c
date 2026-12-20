/*
 * The optimiser (Stage 8 #14l, docs/slopcc/README.md §18, D-151): the driver that runs
 * the transformations the owners fixed (D-095 item 8) on one checked IR function, and
 * the walks over an instruction's operands that they and the register allocator share.
 *
 * With -O1 (cg->opt, a subset with --opt-passes=), in this order:
 *
 *   1. opt_promote (part of register allocation, opromote.c): a scalar automatic object
 *      whose every access is a whole load or store, never volatile, never atomic, never
 *      address-taken and never a block operand, becomes a vreg, so that the allocator
 *      can give it a register;
 *   2. opt_fold (ofold.c): constant folding and propagation;
 *   3. opt_coalesce (part of register allocation, opromote.c): copies removed by
 *      reading the source directly or by computing the value into the destination;
 *   4. opt_dce (odce.c): unreachable blocks and instructions whose result is unused;
 *   5. folding and dead-code elimination once more when the first round changed the
 *      control flow;
 *   6. ra_allocate (ra.c): every vreg gets a register, a frame home or, for a constant,
 *      no storage at all.
 *
 * Each pass keeps the IR well formed: the function is checked again (ir_check) after
 * them, and a failure is an internal error, never wrong code. The passes never remove,
 * merge or reorder a volatile access, an access with a memory order (README §14 "Atomic
 * builtins"), a trap, a call, a store or an __asm__ statement, and never remove a check
 * of the trap instrumentation (14k) that may still fail: such a check is a branch to the
 * trap block, which only folds when its operands are known and the branch never goes
 * there.
 */

#include <string.h>

#include "ir.h"

int ir_is_terminator(int op)
{
    return op == IR_JMP || op == IR_BR || op == IR_BRCMP || op == IR_RET || op == IR_TRAP;
}

/* The blocks a block ending in terminator t can continue in; *n of them in s[0..1].
 * The trap edge of an instruction with trapv is not among them (odce.c follows it; no
 * vreg is live into the trap block). */
void ir_successors(const struct ir_ins *t, struct ir_block **s, unsigned *n)
{
    *n = 0;
    if (t == NULL)
        return;
    switch (t->op) {
    case IR_JMP:
        s[(*n)++] = t->t;
        return;
    case IR_BR: case IR_BRCMP:
        s[(*n)++] = t->t;
        if (t->f != t->t)
            s[(*n)++] = t->f;
        return;
    default:
        return;
    }
}

static void mem_use(struct ir_ins *i, struct ir_mem *m, ir_use_fn fn, void *ctx)
{
    if (m->base == MB_REG)
        fn(ctx, i, &m->v);
}

/* Calls fn for every vreg operand instruction i reads (the field holding it, so a pass
 * can rewrite it). The switch has no default and names every operation, so that the
 * compiler (-Wswitch) refuses a new one that is not listed: an operand missed here is
 * computed by an instruction that dead-code elimination takes for unused. */
void ir_for_uses(struct ir_ins *i, ir_use_fn fn, void *ctx)
{
    unsigned k;

    switch ((enum ir_op)i->op) {
    case IR_CONST: case IR_PARAM: case IR_JMP: case IR_TRAP: case IR_THREADPTR:
    case IR_OP_COUNT: /* IR_DEAD: removed, reads nothing */
        return;
    case IR_ADDR: case IR_LOAD: case IR_ZERO:
        mem_use(i, &i->mem, fn, ctx);
        return;
    case IR_STORE: case IR_XCHG: case IR_XADD: case IR_CMPXCHG:
        fn(ctx, i, &i->a);
        if (i->op == IR_CMPXCHG)
            fn(ctx, i, &i->b);
        mem_use(i, &i->mem, fn, ctx);
        return;
    case IR_COPYMEM:
        fn(ctx, i, &i->b);
        mem_use(i, &i->mem, fn, ctx);
        return;
    case IR_COPYN:
        fn(ctx, i, &i->b);
        fn(ctx, i, &i->c);
        mem_use(i, &i->mem, fn, ctx);
        return;
    case IR_ADD: case IR_SUB: case IR_MUL: case IR_SDIV: case IR_UDIV: case IR_SREM:
    case IR_UREM: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR:
    case IR_SHR: case IR_SETCC: case IR_FDIV: case IR_PAIR: case IR_UMULW: case IR_BRCMP:
        fn(ctx, i, &i->a);
        fn(ctx, i, &i->b);
        return;
    case IR_COPY: case IR_NEG: case IR_NOT: case IR_EXT: case IR_TRUNC: case IR_ITOF:
    case IR_FTOI: case IR_FCONV: case IR_HI: case IR_CLZ: case IR_CTZ: case IR_BSWAP:
    case IR_VASTART: case IR_BR:
        fn(ctx, i, &i->a);
        return;
    case IR_RET:
        if (i->a != 0)
            fn(ctx, i, &i->a);
        return;
    case IR_CALL:
        if (i->sym == NULL)
            fn(ctx, i, &i->a);
        for (k = 0; k < i->nargs; k++) {
            if (i->args[k] != 0)
                fn(ctx, i, &i->args[k]);
        }
        return;
    case IR_ASM:
        for (k = 0; k < i->asm_->nops; k++) {
            struct ir_asmop *o = &i->asm_->ops[k];

            if (o->kind == AO_MEM)
                mem_use(i, &o->mem, fn, ctx);
            else if (o->in)
                fn(ctx, i, &o->v);
        }
        return;
    }
}

/* Calls fn for every vreg instruction i writes. */
void ir_for_defs(struct ir_ins *i, ir_use_fn fn, void *ctx)
{
    unsigned k;

    if (i->op == IR_ASM) {
        for (k = 0; k < i->asm_->nops; k++) {
            struct ir_asmop *o = &i->asm_->ops[k];

            if (o->out && o->kind != AO_MEM)
                fn(ctx, i, &o->dst);
        }
        return;
    }
    if (i->dst != 0)
        fn(ctx, i, &i->dst);
}

static void count_use(void *ctx, struct ir_ins *i, unsigned *use)
{
    struct vinfo *vi = ctx;

    (void)i;
    vi->nuse[*use]++;
}

static void count_def(void *ctx, struct ir_ins *i, unsigned *def)
{
    struct vinfo *vi = ctx;

    vi->ndef[*def]++;
    vi->def[*def] = i;
}

/* Counts the definitions and uses of every vreg of f; 0, or -1 when out of memory. */
int opt_count(struct cg *g, struct ir_func *f, struct vinfo *vi)
{
    struct ir_block *b;

    vi->ndef = ir_alloc(g, (size_t)f->nvregs * sizeof *vi->ndef);
    vi->nuse = ir_alloc(g, (size_t)f->nvregs * sizeof *vi->nuse);
    vi->def = ir_alloc(g, (size_t)f->nvregs * sizeof *vi->def);
    if (vi->ndef == NULL || vi->nuse == NULL || vi->def == NULL)
        return -1;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next) {
            ir_for_uses(i, count_use, vi);
            ir_for_defs(i, count_def, vi);
        }
    }
    return 0;
}

/* Unlinks every instruction a pass marked IR_DEAD. */
void opt_sweep(struct ir_func *f)
{
    struct ir_block *b;

    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i, *prev = NULL, *next;

        for (i = b->head; i != NULL; i = next) {
            next = i->next;
            if (i->op == IR_DEAD) {
                if (prev != NULL)
                    prev->next = next;
                else
                    b->head = next;
                continue;
            }
            prev = i;
        }
        b->tail = prev;
    }
}

void opt_function(struct cg *g, struct ir_func *f)
{
    unsigned opt = g->opt;
    struct ir_block *b;
    int changed = 0;

    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next)
            f->has_asm |= i->op == IR_ASM;
    }
    if ((opt & OPT_REGALLOC) && !f->has_asm && opt_promote(g, f) < 0)
        return;
    if (opt & OPT_FOLD) {
        int r = opt_fold(g, f);

        if (r < 0)
            return;
        changed |= r;
    }
    if ((opt & OPT_REGALLOC) && !f->has_asm && opt_coalesce(g, f) < 0)
        return;
    if (opt & OPT_DCE) {
        if (opt_dce(g, f) < 0)
            return;
        if (changed && (opt & OPT_FOLD)) {
            /* a folded branch can leave a vreg with one definition (a value of && or
             * ?: assigned in two blocks), which folding can then propagate */
            if (opt_fold(g, f) < 0 || opt_dce(g, f) < 0)
                return;
        }
    }
    if (opt & OPT_REGALLOC)
        (void)ra_allocate(g, f);
}
