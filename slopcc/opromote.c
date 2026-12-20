/*
 * The IR side of register allocation (14l, docs/slopcc/README.md §18, D-151): scalar
 * automatic objects promoted to vregs, so that the allocator (ra.c) can keep C
 * variables in registers, and copies coalesced, so that a value is computed into the
 * vreg that keeps it instead of being copied there.
 *
 * Promotion. The lowering (14d) gives every automatic object and parameter a frame
 * slot and reads and writes it with loads and stores. A slot becomes a vreg when every
 * instruction that names it is a load or store of the whole slot (offset 0, the slot's
 * size of 1, 2, 4 or 8 bytes, one IR type: an integer, a pointer, float or double),
 * none of them volatile or with a memory order (an _Atomic object: each access stays one
 * access in memory), every load of a narrow slot extending the same way (the object's
 * type), and nothing else names it: no address taken (IR_ADDR, so no pointer can reach
 * it), no block operation, no aggregate argument, parameter or result, not
 * the register save area of va_start, not an aggregate passed in memory. A store
 * becomes a copy into the vreg (an extension for a narrow slot, as the loads would
 * read it), a load a copy out of it. long double and __int128 objects (16-byte slots)
 * are never promoted. Functions with __asm__ are left alone (opt.c).
 *
 * Coalescing. Within a block, a use of a vreg that is a copy of another, both unchanged
 * since the copy, reads the other directly (the copy then has no use and dead-code
 * elimination removes it); and `t = OP ...; ...; d = copy t`, where t has no other
 * definition or use and d is not named in between, becomes `d = OP ...`.
 */

#include "ir.h"

struct slotinfo {
    unsigned char bad;       /* something other than a whole load or store names it */
    unsigned char type;      /* the IR type of its accesses (IT_NONE: none yet) */
    unsigned char sign_set, sign; /* a narrow slot: how its loads extend */
    unsigned v;              /* the vreg it becomes */
};

static void mark_bad(struct slotinfo *si, const struct ir_mem *m)
{
    if (m->base == MB_FRAME)
        si[m->v].bad = 1;
}

static int scalar_size_ok(int type, int size)
{
    switch (type) {
    case IT_I32: return size == 1 || size == 2 || size == 4;
    case IT_I64: return size == 8;
    case IT_F32: return size == 4;
    case IT_F64: return size == 8;
    default: return 0;
    }
}

static void look_at(const struct ir_func *f, struct slotinfo *si, const struct ir_ins *i)
{
    unsigned k;

    switch (i->op) {
    case IR_LOAD: case IR_STORE: {
        struct slotinfo *s;

        if (i->mem.base != MB_FRAME)
            return;
        s = &si[i->mem.v];
        if (i->is_volatile || i->order != MO_NONE || i->mem.off != 0 ||
            f->slots[i->mem.v].size != i->size ||
            !scalar_size_ok(i->type, i->size) || (s->type != IT_NONE && s->type != i->type)) {
            s->bad = 1;
            return;
        }
        s->type = i->type;
        if (i->op == IR_LOAD && i->size < 4) {
            if (s->sign_set && s->sign != i->sign)
                s->bad = 1;
            s->sign_set = 1;
            s->sign = i->sign;
        }
        return;
    }
    case IR_CALL:
        mark_bad(si, &i->mem);
        for (k = 0; k < i->nargs; k++) {
            if (i->aggs != NULL && i->aggs[k].cls != NULL && i->aggs[k].slot != 0)
                si[i->aggs[k].slot].bad = 1;
        }
        return;
    case IR_ASM:
        for (k = 0; k < i->asm_->nops; k++)
            mark_bad(si, &i->asm_->ops[k].mem);
        return;
    default:
        mark_bad(si, &i->mem);
        return;
    }
}

/* Whether v already holds the value a narrow load of `size` bytes extending as `sign`
 * would give (so storing and reloading it is the identity). */
static int canonical(const struct vinfo *vi, unsigned v, int size, int sign)
{
    const struct ir_ins *d;

    if (vi->ndef[v] != 1)
        return 0;
    d = vi->def[v];
    switch (d->op) {
    case IR_EXT: case IR_LOAD:
        return d->size == size && d->sign == sign;
    case IR_CONST:
        if (size == 1)
            return sign ? d->imm >= -128 && d->imm <= 127 : d->imm >= 0 && d->imm <= 255;
        return sign ? d->imm >= -32768 && d->imm <= 32767 : d->imm >= 0 && d->imm <= 65535;
    default:
        return 0;
    }
}

int opt_promote(struct cg *g, struct ir_func *f)
{
    struct slotinfo *si;
    struct vinfo vi;
    struct ir_block *b;
    unsigned k;

    if (f->nslots <= 1)
        return 0;
    si = ir_alloc(g, (size_t)f->nslots * sizeof *si);
    if (si == NULL || opt_count(g, f, &vi) < 0)
        return -1;
    for (k = 1; k < f->nslots; k++) {
        const struct ir_slot *s = &f->slots[k];

        if (s->incoming != 0 || (f->variadic && k == f->va_slot) ||
            !(s->size == 1 || s->size == 2 || s->size == 4 || s->size == 8))
            si[k].bad = 1;
    }
    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next)
            look_at(f, si, i);
    }
    for (k = 1; k < f->nslots; k++) {
        if (!si[k].bad && si[k].type != IT_NONE) {
            si[k].v = ir_vreg(g, si[k].type);
            if (si[k].v == 0)
                return -1;
            f->slots[k].promoted = si[k].v;
        }
    }
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next) {
            const struct slotinfo *s;

            if ((i->op != IR_LOAD && i->op != IR_STORE) || i->mem.base != MB_FRAME)
                continue;
            s = &si[i->mem.v];
            if (s->v == 0)
                continue;
            if (i->op == IR_LOAD) {
                i->op = IR_COPY;
                i->a = s->v;
            } else {
                i->dst = s->v;
                i->op = IR_COPY;
                if (i->size < 4 && !canonical(&vi, i->a, i->size, s->sign)) {
                    i->op = IR_EXT;
                    i->sign = s->sign;
                    continue; /* keeps size */
                }
            }
            i->size = 0;
            i->sign = 0;
            i->mem.base = MB_NOBASE;
            i->mem.v = 0;
            i->mem.off = 0;
        }
    }
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        for (i = b->head; i != NULL; i = i->next) {
            if (i->op == IR_EXT && i->mem.base == MB_FRAME) {
                i->mem.base = MB_NOBASE;
                i->mem.v = 0;
                i->mem.off = 0;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ coalescing */

struct coal {
    unsigned *ver;           /* definitions of each vreg seen so far */
    unsigned *src, *xver, *sver, *blk; /* x is a copy of src[x] made in block blk[x] */
    unsigned *lastref, *refblk, *defpos, *defblk;
    unsigned bi, pos;
};

static void prop_use(void *ctx, struct ir_ins *i, unsigned *use)
{
    struct coal *c = ctx;
    unsigned x = *use;

    (void)i;
    if (c->blk[x] == c->bi && c->ver[x] == c->xver[x] && c->ver[c->src[x]] == c->sver[x])
        *use = c->src[x];
}

static void prop_def(void *ctx, struct ir_ins *i, unsigned *def)
{
    struct coal *c = ctx;

    (void)i;
    c->ver[*def]++;
}

static void note_ref(void *ctx, struct ir_ins *i, unsigned *v)
{
    struct coal *c = ctx;

    (void)i;
    c->lastref[*v] = c->pos;
    c->refblk[*v] = c->bi;
}

static void note_def(void *ctx, struct ir_ins *i, unsigned *v)
{
    struct coal *c = ctx;

    note_ref(ctx, i, v);
    c->defpos[*v] = c->pos;
    c->defblk[*v] = c->bi;
}

int opt_coalesce(struct cg *g, struct ir_func *f)
{
    struct coal c;
    struct vinfo vi;
    struct ir_block *b;
    size_t n = (size_t)f->nvregs;

    c.ver = ir_alloc(g, n * sizeof *c.ver);
    c.src = ir_alloc(g, n * sizeof *c.src);
    c.xver = ir_alloc(g, n * sizeof *c.xver);
    c.sver = ir_alloc(g, n * sizeof *c.sver);
    c.blk = ir_alloc(g, n * sizeof *c.blk);
    if (c.ver == NULL || c.src == NULL || c.xver == NULL || c.sver == NULL || c.blk == NULL)
        return -1;
    /* copy propagation inside each block (block numbers from 1: 0 means none) */
    c.bi = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        c.bi++;
        for (i = b->head; i != NULL; i = i->next) {
            ir_for_uses(i, prop_use, &c);
            ir_for_defs(i, prop_def, &c);
            if (i->op == IR_COPY && i->dst != i->a) {
                c.src[i->dst] = i->a;
                c.xver[i->dst] = c.ver[i->dst];
                c.sver[i->dst] = c.ver[i->a];
                c.blk[i->dst] = c.bi;
            }
        }
    }
    /* computing a value into the vreg it is copied to */
    if (opt_count(g, f, &vi) < 0)
        return -1;
    c.lastref = ir_alloc(g, n * sizeof *c.lastref);
    c.refblk = ir_alloc(g, n * sizeof *c.refblk);
    c.defpos = ir_alloc(g, n * sizeof *c.defpos);
    c.defblk = ir_alloc(g, n * sizeof *c.defblk);
    if (c.lastref == NULL || c.refblk == NULL || c.defpos == NULL || c.defblk == NULL)
        return -1;
    c.bi = 0;
    for (b = f->blocks; b != NULL; b = b->next) {
        struct ir_ins *i;

        c.bi++;
        c.pos = 0;
        for (i = b->head; i != NULL; i = i->next) {
            unsigned t = i->a, d = i->dst;

            c.pos++;
            if (i->op == IR_COPY && t != d && vi.ndef[t] == 1 && vi.nuse[t] == 1 &&
                c.defblk[t] == c.bi && vi.def[t]->op != IR_ASM && vi.def[t]->dst == t &&
                (c.refblk[d] != c.bi || c.lastref[d] <= c.defpos[t])) {
                vi.def[t]->dst = d;
                i->op = IR_DEAD;
                c.lastref[d] = c.pos;
                c.refblk[d] = c.bi;
                continue;
            }
            ir_for_uses(i, note_ref, &c);
            ir_for_defs(i, note_def, &c);
        }
    }
    opt_sweep(f);
    return 0;
}
