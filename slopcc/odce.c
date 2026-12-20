/*
 * Dead-code elimination (14l, docs/slopcc/README.md §18, D-151).
 *
 * 1. Blocks that no path from the entry reaches (code after a return, the other arm of
 *    a folded branch, a trap block whose every check folded away) are removed from the
 *    layout; the order of the others is kept, so the trap block stays the last block.
 * 2. An instruction whose results nobody reads is removed if removing it changes
 *    nothing but the time it takes: constants, addresses, copies, parameters read into
 *    a vreg, integer arithmetic, comparisons and conversions, loads that are neither
 *    volatile nor have a memory order, and floating negation and copies. Removing one
 *    can make its operands dead in turn, so this runs to a fixed point.
 *
 * Never removed: stores, calls, block operations (zero, copymem, copyn), va_start,
 * __asm__ statements, volatile loads, atomic accesses (a load with a memory order,
 * relaxed ones too, xchg, xadd, cmpxchg: README §14 "Atomic builtins"), reads of the
 * thread pointer, traps and the code after one, terminators, an operation marked trapv
 * (14k: its trap must still happen), a division or remainder whose divisor is not a
 * known constant other than 0 (and -1, for signed ones: INT_MIN / -1) since it can
 * raise SIGFPE, and floating arithmetic and conversions, which can raise exception
 * flags.
 */

#include "ir.h"

static int known_divisor(const struct vinfo *vi, const struct ir_ins *i)
{
    const struct ir_ins *d;

    if (vi->ndef[i->b] != 1)
        return 0;
    d = vi->def[i->b];
    if (d->op != IR_CONST || d->imm == 0)
        return 0;
    return !(d->imm == -1 && (i->op == IR_SDIV || i->op == IR_SREM));
}

/* Whether instruction i may be removed when its result is unused. */
static int removable(const struct vinfo *vi, const struct ir_ins *i)
{
    if (i->trapv)
        return 0;
    switch (i->op) {
    case IR_CONST: case IR_ADDR: case IR_COPY:
        return 1;
    case IR_PARAM:
        return i->agg == NULL && i->dst != 0;
    case IR_LOAD:
        return !i->is_volatile && i->order == MO_NONE;
    case IR_NEG:
        return 1; /* integer negation, or a floating sign flip (x86.c), raises nothing */
    case IR_ADD: case IR_SUB: case IR_MUL:
        return !IT_FLOATING(i->type);
    case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
    case IR_NOT: case IR_EXT: case IR_TRUNC: case IR_PAIR: case IR_HI: case IR_UMULW:
    case IR_CLZ: case IR_CTZ: case IR_BSWAP:
        return 1;
    case IR_SETCC:
        return !IT_FLOATING(i->type);
    case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
        return known_divisor(vi, i);
    default:
        return 0;
    }
}

static void drop_use(void *ctx, struct ir_ins *i, unsigned *use)
{
    struct vinfo *vi = ctx;

    (void)i;
    vi->nuse[*use]--;
}

/* Marks the blocks reachable from the entry; unlinks the others. 1 if any was. */
static int remove_unreachable(struct cg *g, struct ir_func *f)
{
    unsigned char *seen;
    struct ir_block **stack, *b, *prev;
    size_t n = 0, nblocks = 0;
    unsigned maxid = 0;
    int removed = 0;

    for (b = f->blocks; b != NULL; b = b->next) {
        nblocks++;
        if (b->id > maxid)
            maxid = b->id;
    }
    seen = ir_alloc(g, (size_t)maxid + 1);
    stack = ir_alloc(g, (nblocks + 1) * sizeof *stack);
    if (seen == NULL || stack == NULL)
        return -1;
    seen[f->blocks->id] = 1;
    stack[n++] = f->blocks;
    while (n > 0) {
        struct ir_block *s[2];
        struct ir_ins *i;
        unsigned k, ns;

        b = stack[--n];
        for (i = b->head; i != NULL; i = i->next) {
            if (i->trapv && !seen[i->t->id]) {
                seen[i->t->id] = 1;
                stack[n++] = i->t;
            }
        }
        ir_successors(b->tail, s, &ns);
        for (k = 0; k < ns; k++) {
            if (!seen[s[k]->id]) {
                seen[s[k]->id] = 1;
                stack[n++] = s[k];
            }
        }
    }
    /* the entry block is always reached */
    prev = f->blocks;
    for (b = prev->next; b != NULL; b = b->next) {
        if (seen[b->id]) {
            prev = b;
            continue;
        }
        removed = 1;
        prev->next = b->next;
        if (f->last == b)
            f->last = prev;
    }
    return removed;
}

/* 1 if anything was removed, 0 if not, -1 when out of memory. */
int opt_dce(struct cg *g, struct ir_func *f)
{
    struct vinfo vi;
    struct ir_block *b;
    struct ir_ins **all;
    size_t count = 0, k;
    int changed, again;

    changed = remove_unreachable(g, f);
    if (changed < 0 || opt_count(g, f, &vi) < 0)
        return -1;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next)
            count++;
    }
    all = ir_alloc(g, (count + 1) * sizeof *all);
    if (all == NULL)
        return -1;
    count = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next)
            all[count++] = i;
    }
    /* backwards, so that a chain of dead values goes in one sweep; again until a sweep
     * removes nothing (a value used only by a dead instruction later in the layout) */
    do {
        again = 0;
        for (k = count; k-- > 0;) {
            struct ir_ins *i = all[k];

            if (i->op == IR_DEAD || i->dst == 0 || vi.nuse[i->dst] != 0 || !removable(&vi, i))
                continue;
            ir_for_uses(i, drop_use, &vi);
            vi.ndef[i->dst]--;
            i->op = IR_DEAD;
            changed = again = 1;
        }
    } while (again);
    opt_sweep(f);
    return changed;
}
