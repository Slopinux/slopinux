/*
 * Register allocation (14l, docs/slopcc/README.md §18, D-151): linear scan over live
 * intervals (Poletto and Sarkar's algorithm, "Linear scan register allocation", 1999),
 * after the IR side of the allocation (opromote.c) has turned scalar locals into vregs.
 *
 * Every integer vreg (I32, I64) gets one location for its whole life:
 *  - RL_CONST: it has one definition, an IR_CONST; it takes no storage, and every
 *    instruction that reads it uses the constant (an immediate operand, or a scratch
 *    register loaded with it);
 *  - RL_REG + r: a register of the pool, r one of %r8 %r9 %r10 (caller-saved: only for
 *    a vreg not live across a call) and %rbx %r12 %r13 %r14 %r15 (callee-saved:
 *    saved in the prologue and restored before each return when used). %rax %rcx %rdx
 *    %rsi %rdi %r11 stay the back end's scratch registers (x86.c);
 *  - RL_HOME: its 8-byte home in the frame, as without optimisation.
 * Floating, long double and __int128 vregs always live in their homes, and so do the
 * integer vregs an instruction needs in memory (the operand of itof, the result of
 * ftoi). A function with an __asm__ statement gets no allocation at all.
 *
 * Positions: instruction n of the layout reads its operands at 2n and writes its
 * results at 2n + 1, so a register freed by an operand's last use can hold the result.
 * A vreg's interval runs from its first to its last position, extended over every
 * block it is live into or out of (liveness by the usual backward data flow, computed
 * only for the vregs that are referenced in more than one block or read in a block
 * before being written there). The interval has no holes, which is conservative.
 * The data flow visits the blocks in postorder from the entry (a block after the
 * blocks it can reach, except along back edges), so one pass carries liveness along
 * any chain of jumps, whatever their order in the layout, and the passes are bounded
 * by the loop nesting, not by the number of blocks.
 *
 * A vreg live across a call (defined before the call's position, read after it) gets
 * a callee-saved register or its home. A vreg defined before the last IR_PARAM is
 * read gets neither %r8 nor %r9 (they still hold incoming arguments), and neither
 * does a vreg a call reads (x86.c fills the argument registers in order, %r8 and %r9
 * among them, and loads an indirect target into %r11 after them). When no register
 * is free, the interval that ends last among the current one and those holding a
 * register it may use goes to its home (the classic spill choice).
 *
 * Limits: liveness takes four bit sets per block over the vregs it tracks; above
 * RA_LIVENESS_BYTES the function keeps every vreg in its home (correct, unoptimised).
 */

#include <string.h>

#include "ir.h"

#define RA_LIVENESS_BYTES ((size_t)32 * 1024 * 1024)

/* The pool in the order a free register is taken: caller-saved first (no save and
 * restore), then callee-saved. */
static const unsigned char pool[] = { X86_R8, X86_R9, X86_R10, X86_RBX, X86_R12, X86_R13,
                                      X86_R14, X86_R15 };
#define NPOOL ((unsigned)sizeof pool)
#define CALLER_SAVED ((1u << X86_R8) | (1u << X86_R9) | (1u << X86_R10))
#define CALLEE_SAVED ((1u << X86_RBX) | (1u << X86_R12) | (1u << X86_R13) | \
                      (1u << X86_R14) | (1u << X86_R15))

struct ra {
    struct cg *g;
    struct ir_func *f;
    struct vinfo vi;
    unsigned char *alloc;    /* per vreg: 1 if it competes for a register */
    unsigned char *no_arg_regs; /* per vreg: read by a call (an argument or the target),
                                   so neither %r8 nor %r9, which the call sequence fills
                                   with arguments in turn */
    unsigned *start, *end;   /* per vreg: its interval (end 0: no position yet) */
    unsigned char *seen;     /* per vreg: start is set */
    unsigned *gidx;          /* per vreg: 1 + its index among the tracked vregs */
    unsigned ng;             /* tracked vregs */
    unsigned nblocks;
    struct ir_block **blocks;/* layout order */
    unsigned *bstart, *bend; /* per block: its first and last position */
    struct ir_ins **at;      /* per instruction number: the instruction */
    unsigned nins;
    unsigned *calls;         /* positions 2n of the calls, increasing */
    unsigned ncalls;
    unsigned param_end;      /* the use position of the last IR_PARAM + 1 (0: none) */
    unsigned bi;             /* walks: the current block (1, 2, ...) */
    unsigned pos;            /* walks: the current position */
    unsigned *defblk;        /* walks: the block that last wrote each vreg */
    unsigned *firstblk;      /* walks: the first block that names each vreg */
};

static void touch(struct ra *r, unsigned v, unsigned pos)
{
    if (!r->seen[v] || pos < r->start[v])
        r->start[v] = pos;
    if (!r->seen[v] || pos > r->end[v])
        r->end[v] = pos;
    r->seen[v] = 1;
}

/* Marks v tracked (live across blocks) when it is named in more than one block or read
 * before it is written in its block. */
static void scan_use(void *ctx, struct ir_ins *i, unsigned *use)
{
    struct ra *r = ctx;
    unsigned v = *use;

    (void)i;
    if (!r->alloc[v])
        return;
    touch(r, v, r->pos);
    if (r->firstblk[v] == 0)
        r->firstblk[v] = r->bi;
    if (r->firstblk[v] != r->bi || r->defblk[v] != r->bi)
        r->gidx[v] = 1;
}

static void scan_def(void *ctx, struct ir_ins *i, unsigned *def)
{
    struct ra *r = ctx;
    unsigned v = *def;

    (void)i;
    if (!r->alloc[v])
        return;
    touch(r, v, r->pos + 1);
    if (r->firstblk[v] == 0)
        r->firstblk[v] = r->bi;
    if (r->firstblk[v] != r->bi)
        r->gidx[v] = 1;
    r->defblk[v] = r->bi;
}

/* Which vregs compete for a register: integers that are not constants and that no
 * instruction needs in memory. */
static void choose(struct ra *r)
{
    struct ir_func *f = r->f;
    unsigned v, k;

    for (v = 1; v < f->nvregs; v++) {
        int t = f->vtype[v];

        f->loc[v] = RL_HOME;
        if (t != IT_I32 && t != IT_I64)
            continue;
        if (r->vi.ndef[v] == 1 && r->vi.def[v]->op == IR_CONST) {
            f->loc[v] = RL_CONST;
            f->cval[v] = r->vi.def[v]->imm;
            continue;
        }
        r->alloc[v] = 1;
    }
    for (k = 0; k < r->nins; k++) {
        const struct ir_ins *i = r->at[k];

        if (i->op == IR_CALL) {
            unsigned j;

            for (j = 0; j < i->nargs; j++)
                r->no_arg_regs[i->args[j]] = 1;
            r->no_arg_regs[i->a] = 1;
        } else if (i->op == IR_ITOF) {
            r->alloc[i->a] = 0;
            f->loc[i->a] = RL_HOME;
        } else if (i->op == IR_FTOI) {
            r->alloc[i->dst] = 0;
            f->scratch |= f->vtype[i->a] == IT_F80; /* the x87 control word */
        }
    }
}

static int collect(struct ra *r)
{
    struct ir_func *f = r->f;
    struct ir_block *b;
    unsigned k, n;

    r->nblocks = r->nins = r->ncalls = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        r->nblocks++;
        for (i = b->head; i != NULL; i = i->next) {
            r->nins++;
            r->ncalls += i->op == IR_CALL;
        }
    }
    r->blocks = ir_alloc(r->g, (r->nblocks + 1) * sizeof *r->blocks);
    r->bstart = ir_alloc(r->g, (r->nblocks + 1) * sizeof *r->bstart);
    r->bend = ir_alloc(r->g, (r->nblocks + 1) * sizeof *r->bend);
    r->at = ir_alloc(r->g, ((size_t)r->nins + 1) * sizeof *r->at);
    r->calls = ir_alloc(r->g, ((size_t)r->ncalls + 1) * sizeof *r->calls);
    if (r->blocks == NULL || r->bstart == NULL || r->bend == NULL || r->at == NULL ||
        r->calls == NULL)
        return -1;
    k = n = 0;
    r->ncalls = 0;
    r->param_end = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        r->blocks[k] = b;
        r->bstart[k] = 2 * n;
        for (i = b->head; i != NULL; i = i->next) {
            if (i->op == IR_CALL)
                r->calls[r->ncalls++] = 2 * n;
            if (i->op == IR_PARAM)
                r->param_end = 2 * n + 1;
            r->at[n++] = i;
        }
        r->bend[k] = 2 * n - 1;
        k++;
    }
    return 0;
}

/* --------------------------------------------------------------- liveness */

struct sets {
    size_t words;            /* 64-bit words per set */
    uint64_t *use, *def, *in, *out;
};

static uint64_t *set_of(uint64_t *base, const struct sets *s, unsigned b)
{
    return base + (size_t)b * s->words;
}

struct lwalk {
    struct ra *r;
    struct sets *s;
    unsigned b;
};

static void live_use(void *ctx, struct ir_ins *i, unsigned *use)
{
    struct lwalk *w = ctx;
    unsigned v = *use, gi;

    (void)i;
    if (!w->r->alloc[v] || w->r->gidx[v] == 0)
        return;
    gi = w->r->gidx[v] - 1;
    if (!(set_of(w->s->def, w->s, w->b)[gi / 64] >> (gi % 64) & 1u))
        set_of(w->s->use, w->s, w->b)[gi / 64] |= (uint64_t)1 << (gi % 64);
}

static void live_def(void *ctx, struct ir_ins *i, unsigned *def)
{
    struct lwalk *w = ctx;
    unsigned v = *def, gi;

    (void)i;
    if (!w->r->alloc[v] || w->r->gidx[v] == 0)
        return;
    gi = w->r->gidx[v] - 1;
    set_of(w->s->def, w->s, w->b)[gi / 64] |= (uint64_t)1 << (gi % 64);
}

/* The layout indices of the blocks in postorder from the entry (block 0), then the
 * blocks it does not reach in reverse layout order: the order in which the backward
 * data flow converges quickly. An explicit stack, since jump chains can be thousands
 * of blocks deep. 0 or -1 (no memory). */
static int flow_order(struct ra *r, const unsigned *index_of_id, unsigned *order)
{
    unsigned *stack = ir_alloc(r->g, (size_t)r->nblocks * sizeof *stack);
    unsigned char *next = ir_alloc(r->g, r->nblocks);  /* successors visited, + 1 */
    unsigned depth = 0, n = 0, b;

    if (stack == NULL || next == NULL)
        return -1;
    memset(next, 0, r->nblocks);
    stack[depth++] = 0;
    next[0] = 1;
    while (depth > 0) {
        struct ir_block *succ[2];
        unsigned ns;

        b = stack[depth - 1];
        ir_successors(r->blocks[b]->tail, succ, &ns);
        if (next[b] <= ns) {
            unsigned c = index_of_id[succ[next[b] - 1]->id];

            next[b]++;
            if (next[c] == 0) {
                next[c] = 1;
                stack[depth++] = c;
            }
            continue;
        }
        order[n++] = b;
        depth--;
    }
    for (b = r->nblocks; b-- > 0;) {
        if (next[b] == 0)
            order[n++] = b;
    }
    return 0;
}

/* Block index of b (its position in the layout), by its label number. */
static int liveness(struct ra *r, unsigned *index_of_id, unsigned maxid)
{
    struct sets s;
    struct lwalk w;
    size_t total;
    unsigned b, k, v, *tracked, *order;
    int changed;

    (void)maxid;
    s.words = ((size_t)r->ng + 63) / 64;
    if (s.words == 0)
        return 0;
    total = s.words * r->nblocks;
    if (total > RA_LIVENESS_BYTES / 32)
        return 1; /* too large: no allocation */
    s.use = ir_alloc(r->g, total * sizeof *s.use);
    s.def = ir_alloc(r->g, total * sizeof *s.def);
    s.in = ir_alloc(r->g, total * sizeof *s.in);
    s.out = ir_alloc(r->g, total * sizeof *s.out);
    tracked = ir_alloc(r->g, ((size_t)r->ng + 1) * sizeof *tracked);
    order = ir_alloc(r->g, (size_t)r->nblocks * sizeof *order);
    if (s.use == NULL || s.def == NULL || s.in == NULL || s.out == NULL || tracked == NULL ||
        order == NULL || flow_order(r, index_of_id, order) < 0)
        return -1;
    w.r = r;
    w.s = &s;
    for (b = 0; b < r->nblocks; b++) {
        struct ir_ins *i;

        w.b = b;
        for (i = r->blocks[b]->head; i != NULL; i = i->next) {
            ir_for_uses(i, live_use, &w);
            ir_for_defs(i, live_def, &w);
        }
    }
    do {
        changed = 0;
        for (k = 0; k < r->nblocks; k++) {
            struct ir_block *succ[2];
            unsigned ns, m;
            size_t j;
            uint64_t *out, *in, *use, *def;

            b = order[k];
            out = set_of(s.out, &s, b);
            in = set_of(s.in, &s, b);
            use = set_of(s.use, &s, b);
            def = set_of(s.def, &s, b);

            ir_successors(r->blocks[b]->tail, succ, &ns);
            for (m = 0; m < ns; m++) {
                const uint64_t *sin = set_of(s.in, &s, index_of_id[succ[m]->id]);

                for (j = 0; j < s.words; j++)
                    out[j] |= sin[j];
            }
            for (j = 0; j < s.words; j++) {
                uint64_t n = use[j] | (out[j] & ~def[j]);

                if (n != in[j]) {
                    in[j] = n;
                    changed = 1;
                }
            }
        }
    } while (changed);
    for (v = 1; v < r->f->nvregs; v++) {
        if (r->alloc[v] && r->gidx[v] != 0)
            tracked[r->gidx[v] - 1] = v;
    }
    for (b = 0; b < r->nblocks; b++) {
        const uint64_t *in = set_of(s.in, &s, b), *out = set_of(s.out, &s, b);
        unsigned gi;

        for (gi = 0; gi < r->ng; gi++) {
            if (in[gi / 64] >> (gi % 64) & 1u)
                touch(r, tracked[gi], r->bstart[b]);
            if (out[gi / 64] >> (gi % 64) & 1u)
                touch(r, tracked[gi], r->bend[b]);
        }
    }
    return 0;
}

/* ----------------------------------------------------------- linear scan */

/* Whether v's interval covers a call: written before it and read after it. */
static int crosses_call(const struct ra *r, unsigned v)
{
    unsigned lo = 0, hi = r->ncalls;

    /* the first call at a position >= start */
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;

        if (r->calls[mid] < r->start[v])
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < r->ncalls && r->calls[lo] < r->end[v];
}

/* A register for an interval that starts with instruction i writing it: the register
 * of i's first operand when that operand's interval ends at i (so x86.c needs no move
 * for a copy or a two-operand instruction). */
static unsigned hint(const struct ra *r, unsigned v)
{
    const struct ir_ins *i;
    unsigned a;

    if (r->start[v] % 2 == 0)
        return 0;
    i = r->at[r->start[v] / 2];
    if (i->dst != v)
        return 0;
    switch (i->op) {
    case IR_COPY: case IR_ADD: case IR_SUB: case IR_MUL: case IR_AND: case IR_OR:
    case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR: case IR_NEG: case IR_NOT:
    case IR_EXT: case IR_TRUNC:
        break;
    default:
        return 0;
    }
    a = i->a;
    if (a == 0 || r->f->loc[a] < RL_REG || r->end[a] != r->start[v] - 1)
        return 0;
    return r->f->loc[a] - RL_REG;
}

static int scan(struct ra *r)
{
    struct ir_func *f = r->f;
    unsigned *order, *count, v, k, n = 0, npos = 2 * r->nins + 2;
    unsigned active[NPOOL], nactive = 0;
    unsigned holder[X86_NREGS];

    order = ir_alloc(r->g, (size_t)f->nvregs * sizeof *order);
    count = ir_alloc(r->g, ((size_t)npos + 1) * sizeof *count);
    if (order == NULL || count == NULL)
        return -1;
    /* the competing vregs by increasing start (then vreg number): a counting sort */
    for (v = 1; v < f->nvregs; v++) {
        if (r->alloc[v] && r->seen[v])
            count[r->start[v] + 1]++;
    }
    for (k = 1; k <= npos; k++)
        count[k] += count[k - 1];
    for (v = 1; v < f->nvregs; v++) {
        if (r->alloc[v] && r->seen[v]) {
            order[count[r->start[v]]++] = v;
            n++;
        }
    }
    memset(holder, 0, sizeof holder);
    for (k = 0; k < n; k++) {
        unsigned cur = order[k], allowed, j, best = 0, h;

        /* free the registers of the intervals that ended */
        for (j = 0; j < nactive;) {
            unsigned a = active[j];

            if (r->end[a] < r->start[cur]) {
                holder[f->loc[a] - RL_REG] = 0;
                active[j] = active[--nactive];
            } else {
                j++;
            }
        }
        allowed = crosses_call(r, cur) ? CALLEE_SAVED : CALLEE_SAVED | CALLER_SAVED;
        if (r->start[cur] < r->param_end || r->no_arg_regs[cur])
            allowed &= ~((1u << X86_R8) | (1u << X86_R9));
        h = hint(r, cur);
        if (h != 0 && (allowed >> h & 1u) && holder[h] == 0) {
            best = h + 1;
        } else {
            for (j = 0; j < NPOOL; j++) {
                if ((allowed >> pool[j] & 1u) && holder[pool[j]] == 0) {
                    best = pool[j] + 1u;
                    break;
                }
            }
        }
        if (best == 0) {
            /* spill the interval that ends last among cur and those holding a register
             * cur may use */
            unsigned victim = 0;

            for (j = 0; j < nactive; j++) {
                unsigned a = active[j];

                if ((allowed >> (f->loc[a] - RL_REG) & 1u) &&
                    (victim == 0 || r->end[a] > r->end[victim]))
                    victim = a;
            }
            if (victim == 0 || r->end[victim] <= r->end[cur]) {
                f->loc[cur] = RL_HOME;
                continue;
            }
            best = f->loc[victim] - RL_REG + 1u;
            f->loc[victim] = RL_HOME;
            for (j = 0; j < nactive; j++) {
                if (active[j] == victim) {
                    active[j] = active[--nactive];
                    break;
                }
            }
        }
        f->loc[cur] = (unsigned char)(RL_REG + best - 1);
        holder[best - 1] = cur;
        active[nactive++] = cur;
        if (CALLEE_SAVED >> (best - 1) & 1u)
            f->saved |= 1u << (best - 1);
    }
    return 0;
}

int ra_allocate(struct cg *g, struct ir_func *f)
{
    struct ra r;
    struct ir_block *b;
    unsigned *index_of_id, maxid = 0, k, v;
    size_t n = (size_t)f->nvregs;
    int rc;

    if (f->has_asm)
        return 0;
    memset(&r, 0, sizeof r);
    r.g = g;
    r.f = f;
    f->loc = ir_alloc(g, n);
    f->cval = ir_alloc(g, n * sizeof *f->cval);
    f->hidx = ir_alloc(g, n * sizeof *f->hidx);
    r.alloc = ir_alloc(g, n);
    r.no_arg_regs = ir_alloc(g, n);
    r.start = ir_alloc(g, n * sizeof *r.start);
    r.end = ir_alloc(g, n * sizeof *r.end);
    r.seen = ir_alloc(g, n);
    r.gidx = ir_alloc(g, n * sizeof *r.gidx);
    r.defblk = ir_alloc(g, n * sizeof *r.defblk);
    r.firstblk = ir_alloc(g, n * sizeof *r.firstblk);
    if (f->loc == NULL || f->cval == NULL || f->hidx == NULL || r.alloc == NULL || r.no_arg_regs == NULL ||
        r.start == NULL || r.end == NULL || r.seen == NULL || r.gidx == NULL ||
        r.defblk == NULL || r.firstblk == NULL || opt_count(g, f, &r.vi) < 0 ||
        collect(&r) < 0)
        goto fail;
    choose(&r);
    /* positions and the vregs liveness must track */
    r.bi = 0;
    k = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        r.bi++;
        if (b->id > maxid)
            maxid = b->id;
        for (i = b->head; i != NULL; i = i->next) {
            r.pos = 2 * k++;
            ir_for_uses(i, scan_use, &r);
            ir_for_defs(i, scan_def, &r);
        }
    }
    for (v = 1; v < f->nvregs; v++) {
        if (r.alloc[v] && r.gidx[v] != 0)
            r.gidx[v] = ++r.ng;
    }
    index_of_id = ir_alloc(g, ((size_t)maxid + 1) * sizeof *index_of_id);
    if (index_of_id == NULL)
        goto fail;
    for (k = 0; k < r.nblocks; k++)
        index_of_id[r.blocks[k]->id] = k;
    rc = liveness(&r, index_of_id, maxid);
    if (rc < 0)
        goto fail;
    if (rc > 0) {
        /* too large to track: every competing vreg stays in its home */
        for (v = 1; v < f->nvregs; v++)
            r.alloc[v] = 0;
    }
    if (scan(&r) < 0)
        goto fail;
    f->nhomes = 0;
    for (v = 1; v < f->nvregs; v++) {
        if (f->loc[v] == RL_HOME && (r.vi.ndef[v] != 0 || r.vi.nuse[v] != 0))
            f->hidx[v] = ++f->nhomes; /* a vreg no instruction names needs none */
    }
    return 0;
fail:
    /* out of memory (reported): nothing is written anyway */
    f->loc = NULL;
    return -1;
}
