/*
 * Building the IR (ir.h): a function's blocks, virtual registers, frame slots and
 * instructions, all allocated from the function's arena; and ir_check(), which
 * verifies the shape of a finished function (every block ends in exactly one
 * terminator, every operand is a vreg of the right type) before it is written, so a
 * lowering bug is an internal error, not wrong assembly.
 */

#include <stdio.h>
#include <string.h>

#include "ir.h"

/* Zeroed memory from the function's arena; a fatal error when its cap is reached. */
void *ir_alloc(struct cg *g, size_t size)
{
    void *p = cc_arena_alloc(&g->arena, size == 0 ? 1 : size);

    if (p == NULL) {
        if (!g->pp->fatal)
            pp_fatal_at(g->pp, g->fn != NULL ? g->fn->file : NULL,
                        g->fn != NULL ? g->fn->line : 0,
                        "function too large: its code needs more than %lu MiB",
                        (unsigned long)(IR_MEMORY >> 20));
        g->failed = 1;
        return NULL;
    }
    memset(p, 0, size == 0 ? 1 : size);
    return p;
}

/* The source location new instructions get. */
void ir_located(struct cg *g, const char *file, unsigned line)
{
    g->lfile = file;
    g->lline = line;
}

struct ir_func *ir_new_func(struct cg *g, struct ir_sym *sym, const char *file, unsigned line)
{
    struct ir_func *f = ir_alloc(g, sizeof *f);

    if (f == NULL)
        return NULL;
    f->sym = sym;
    f->file = file;
    f->line = line;
    f->capvregs = 64;
    f->vtype = ir_alloc(g, f->capvregs);
    f->nvregs = 1; /* vreg 0 is "none" */
    if (f->vtype == NULL)
        return NULL;
    g->fn = f;
    f->cur = ir_block(g);
    if (f->cur != NULL) {
        f->blocks = f->last = f->cur;
    }
    return f;
}

/* A new vreg of the given type (0 after a failure). */
unsigned ir_vreg(struct cg *g, int type)
{
    struct ir_func *f = g->fn;

    if (f == NULL || g->failed)
        return 0;
    if (f->nvregs >= IR_MAX_VREGS) {
        if (!g->pp->fatal)
            pp_fatal_at(g->pp, f->file, f->line, "function too large: more than %u "
                        "values", IR_MAX_VREGS);
        g->failed = 1;
        return 0;
    }
    if (f->nvregs == f->capvregs) {
        unsigned char *n = ir_alloc(g, (size_t)f->capvregs * 2);

        if (n == NULL)
            return 0;
        memcpy(n, f->vtype, f->capvregs);
        f->vtype = n;
        f->capvregs *= 2;
    }
    f->vtype[f->nvregs] = (unsigned char)type;
    return f->nvregs++;
}

int ir_type_of(const struct cg *g, unsigned v)
{
    return v != 0 && g->fn != NULL && v < g->fn->nvregs ? g->fn->vtype[v] : IT_NONE;
}

/* A new frame slot; its number (slots are numbered from 1; 0 after a failure). */
unsigned ir_slot(struct cg *g, uint64_t size, uint64_t align, const char *name)
{
    struct ir_func *f = g->fn;
    struct ir_slot *s;

    if (f == NULL || g->failed)
        return 0;
    if (align > 16) {
        /* every caller refuses such objects first: the frame is aligned to 16 */
        cg_error(g, g->lfile, g->lline, "internal error: frame object aligned to %llu bytes",
                 (unsigned long long)align);
        return 0;
    }
    if (f->nslots + 1 >= f->capslots) {
        unsigned cap = f->capslots == 0 ? 16 : f->capslots * 2;
        struct ir_slot *n = ir_alloc(g, (size_t)cap * sizeof *n);

        if (n == NULL)
            return 0;
        if (f->capslots != 0)
            memcpy(n, f->slots, (size_t)f->capslots * sizeof *n);
        f->slots = n;
        f->capslots = cap;
        if (f->nslots == 0)
            f->nslots = 1; /* slot 0 is "none" */
    }
    s = &f->slots[f->nslots];
    s->size = size;
    s->align = align == 0 ? 1 : align;
    s->name = name;
    return f->nslots++;
}

/* A new block, not yet placed in the layout (ir_place). */
struct ir_block *ir_block(struct cg *g)
{
    struct ir_block *b;

    if (g->labels >= IR_MAX_LABELS) {
        if (!g->pp->fatal)
            pp_fatal_at(g->pp, g->fn != NULL ? g->fn->file : NULL,
                        g->fn != NULL ? g->fn->line : 0,
                        "translation unit too large: more than %u code labels",
                        IR_MAX_LABELS);
        g->failed = 1;
        return NULL;
    }
    b = ir_alloc(g, sizeof *b);
    if (b == NULL)
        return NULL;
    b->id = g->labels++;
    return b;
}

/* Appends b to the layout; instructions go there from now on. The block left open
 * before it falls through into it. */
void ir_place(struct cg *g, struct ir_block *b)
{
    struct ir_func *f = g->fn;

    if (b == NULL || f == NULL)
        return;
    if (f->cur != NULL && !ir_terminated(g))
        ir_jmp(g, b);
    if (f->last != NULL)
        f->last->next = b;
    else
        f->blocks = b;
    f->last = b;
    f->cur = b;
}

static int is_terminator(int op)
{
    return op == IR_JMP || op == IR_BR || op == IR_BRCMP || op == IR_RET;
}

/* Whether the current block has ended (or there is none: unreachable code). */
int ir_terminated(const struct cg *g)
{
    const struct ir_block *b = g->fn != NULL ? g->fn->cur : NULL;

    return b == NULL || (b->tail != NULL && is_terminator(b->tail->op));
}

/*
 * A new instruction at the end of the current block. Code after a terminator is
 * unreachable (after `return`, `break`, `goto`): it goes into a fresh block that
 * nothing jumps to, so it is still lowered and checked.
 */
struct ir_ins *ir_ins(struct cg *g, int op, int type)
{
    struct ir_ins *i;
    struct ir_func *f = g->fn;

    if (f == NULL || g->failed)
        return NULL;
    if (ir_terminated(g)) {
        struct ir_block *b = ir_block(g);

        if (b == NULL)
            return NULL;
        f->last->next = b;
        f->last = b;
        f->cur = b;
    }
    i = ir_alloc(g, sizeof *i);
    if (i == NULL)
        return NULL;
    i->op = (unsigned short)op;
    i->type = (unsigned char)type;
    i->file = g->lfile;
    i->line = g->lline;
    if (f->cur->tail != NULL)
        f->cur->tail->next = i;
    else
        f->cur->head = i;
    f->cur->tail = i;
    return i;
}

void ir_jmp(struct cg *g, struct ir_block *to)
{
    struct ir_ins *i;

    if (ir_terminated(g) && g->fn != NULL && g->fn->cur != NULL)
        return;
    i = ir_ins(g, IR_JMP, IT_NONE);
    if (i != NULL)
        i->t = to;
}

unsigned ir_const(struct cg *g, int type, int64_t value)
{
    unsigned d;
    struct ir_ins *i;

    if (type == IT_I128)
        return l128_const(g, (uint64_t)value, value < 0 ? ~(uint64_t)0 : 0);
    d = ir_vreg(g, type);
    i = ir_ins(g, IR_CONST, type);

    if (i == NULL)
        return 0;
    i->dst = d;
    i->imm = type == IT_I32 ? (int64_t)(int32_t)(uint32_t)(uint64_t)value : value;
    return d;
}

/* A floating constant of IR type `type`: its bits (fv_encode). */
unsigned ir_fconst(struct cg *g, int type, uint64_t lo, uint64_t hi)
{
    unsigned d = ir_vreg(g, type);
    struct ir_ins *i = ir_ins(g, IR_CONST, type);

    if (i == NULL)
        return 0;
    i->dst = d;
    i->imm = (int64_t)lo;
    i->imm_hi = (unsigned short)hi;
    return d;
}

unsigned ir_binop(struct cg *g, int op, int type, unsigned a, unsigned b)
{
    unsigned d;
    struct ir_ins *i;

    if (type == IT_I128 && op >= IR_ADD && op <= IR_NOT)
        return op == IR_NEG || op == IR_NOT ? l128_unop(g, op, a) : l128_binop(g, op, a, b);
    d = ir_vreg(g, type);
    i = ir_ins(g, op, type);

    if (i == NULL)
        return 0;
    i->dst = d;
    i->a = a;
    i->b = b;
    return d;
}

unsigned ir_unop(struct cg *g, int op, int type, unsigned a)
{
    return ir_binop(g, op, type, a, 0);
}

unsigned ir_setcc(struct cg *g, int cc, unsigned a, unsigned b)
{
    unsigned d;
    struct ir_ins *i;

    if (ir_type_of(g, a) == IT_I128)
        return l128_setcc(g, cc, a, b);
    d = ir_vreg(g, IT_I32);
    i = ir_ins(g, IR_SETCC, ir_type_of(g, a));

    if (i == NULL)
        return 0;
    i->dst = d;
    i->a = a;
    i->b = b;
    i->cc = (unsigned char)cc;
    return d;
}

void ir_brcmp(struct cg *g, int cc, unsigned a, unsigned b, struct ir_block *t,
              struct ir_block *f)
{
    struct ir_ins *i;

    if (ir_type_of(g, a) == IT_I128) {
        l128_brcmp(g, cc, a, b, t, f);
        return;
    }
    i = ir_ins(g, IR_BRCMP, ir_type_of(g, a));
    if (i == NULL)
        return;
    i->a = a;
    i->b = b;
    i->cc = (unsigned char)cc;
    i->t = t;
    i->f = f;
}

void ir_br(struct cg *g, unsigned a, struct ir_block *t, struct ir_block *f)
{
    struct ir_ins *i;

    if (ir_type_of(g, a) == IT_I128) {
        l128_brcmp(g, CC_NE, a, l128_const(g, 0, 0), t, f);
        return;
    }
    i = ir_ins(g, IR_BR, ir_type_of(g, a));
    if (i == NULL)
        return;
    i->a = a;
    i->t = t;
    i->f = f;
}

unsigned ir_ext(struct cg *g, int type, unsigned a, int size, int sign)
{
    unsigned d;
    struct ir_ins *i;

    if (type == IT_I128)
        return l128_from(g, a, sign);
    d = ir_vreg(g, type);
    i = ir_ins(g, IR_EXT, type);

    if (i == NULL)
        return 0;
    i->dst = d;
    i->a = a;
    i->size = (unsigned char)size;
    i->sign = (unsigned char)sign;
    return d;
}

unsigned ir_trunc(struct cg *g, unsigned a)
{
    if (ir_type_of(g, a) == IT_I128)
        a = l128_lo(g, a);
    return ir_unop(g, IR_TRUNC, IT_I32, a);
}

unsigned ir_load(struct cg *g, int type, const struct ir_mem *m, int size, int sign, int vol)
{
    unsigned d = ir_vreg(g, type);
    struct ir_ins *i = ir_ins(g, IR_LOAD, type);

    if (i == NULL)
        return 0;
    i->dst = d;
    i->mem = *m;
    i->size = (unsigned char)size;
    i->sign = (unsigned char)(type == IT_I128 ? 0 : sign); /* a whole __int128: no extension */
    i->is_volatile = (unsigned char)vol;
    return d;
}

void ir_store(struct cg *g, const struct ir_mem *m, unsigned v, int size, int vol)
{
    struct ir_ins *i = ir_ins(g, IR_STORE, ir_type_of(g, v));

    if (i == NULL)
        return;
    i->a = v;
    i->mem = *m;
    i->size = (unsigned char)size;
    i->is_volatile = (unsigned char)vol;
}

/* A load or store with a memory order (enum ir_order): the same instruction, marked. */
unsigned ir_atomic_load(struct cg *g, int type, const struct ir_mem *m, int size, int sign,
                        int vol, int order)
{
    unsigned d = ir_load(g, type, m, size, sign, vol);

    if (d != 0)
        g->fn->cur->tail->order = (unsigned char)order;
    return d;
}

void ir_atomic_store(struct cg *g, const struct ir_mem *m, unsigned v, int size, int vol,
                     int order)
{
    ir_store(g, m, v, size, vol);
    if (!g->failed)
        g->fn->cur->tail->order = (unsigned char)order;
}

unsigned ir_addr(struct cg *g, const struct ir_mem *m)
{
    unsigned d;
    struct ir_ins *i;

    if (m->base == MB_REG && m->off == 0)
        return m->v;
    d = ir_vreg(g, IT_I64);
    i = ir_ins(g, IR_ADDR, IT_I64);
    if (i == NULL)
        return 0;
    i->dst = d;
    i->mem = *m;
    return d;
}

void ir_copy_to(struct cg *g, unsigned dst, unsigned src)
{
    struct ir_ins *i = ir_ins(g, IR_COPY, ir_type_of(g, dst));

    if (i == NULL)
        return;
    i->dst = dst;
    i->a = src;
}

/* A symbol: `persistent` ones (objects and functions with linkage, file-scope compound
 * literals) live in the translation unit's arena, the others in the function's. */
struct ir_sym *ir_sym(struct cg *g, const char *name, int is_func, int persistent)
{
    struct ir_sym *s = persistent ? salloc(g->s, sizeof *s) : ir_alloc(g, sizeof *s);

    if (s == NULL) {
        g->failed = 1;
        return NULL;
    }
    s->name = name;
    s->is_func = (unsigned char)is_func;
    if (strlen(name) > g->max_name)
        g->max_name = strlen(name);
    return s;
}

/* A generated local data label: `.L<prefix><n>`, numbered in the translation unit. */
struct ir_sym *ir_gen_sym(struct cg *g, const char *prefix, int persistent)
{
    char text[48];
    size_t n;
    char *name;

    if (g->symbols >= IR_MAX_SYMBOLS) {
        if (!g->pp->fatal)
            pp_fatal_at(g->pp, g->fn != NULL ? g->fn->file : NULL,
                        g->fn != NULL ? g->fn->line : 0,
                        "translation unit too large: more than %u data labels",
                        IR_MAX_SYMBOLS);
        g->failed = 1;
        return NULL;
    }
    (void)snprintf(text, sizeof text, ".L%s%u", prefix, g->symbols++);
    n = strlen(text);
    name = persistent ? salloc(g->s, n + 1) : ir_alloc(g, n + 1);
    if (name == NULL) {
        g->failed = 1;
        return NULL;
    }
    memcpy(name, text, n + 1);
    return ir_sym(g, name, 0, persistent);
}

const char *ir_op_name(int op)
{
    static const char *const names[IR_OP_COUNT] = {
        "const", "addr", "param", "copy", "load", "store",
        "add", "sub", "mul", "sdiv", "udiv", "srem", "urem", "and", "or", "xor",
        "shl", "sar", "shr", "neg", "not", "setcc", "ext", "trunc", "call", "zero",
        "copymem", "fdiv", "itof", "ftoi", "fconv", "pair", "hi", "umulw", "clz", "ctz",
        "bswap", "copyn", "vastart", "asm", "xchg", "xadd", "cmpxchg", "threadptr",
        "trap", "jmp", "br", "brcmp", "ret"
    };

    return op >= 0 && op < IR_OP_COUNT ? names[op] : "?";
}

const char *ir_cc_name(int cc)
{
    static const char *const names[] = { "eq", "ne", "lt", "le", "gt", "ge", "ult", "ule",
                                         "ugt", "uge" };

    return cc >= 0 && cc <= CC_UGE ? names[cc] : "?";
}

/* ----------------------------------------------------------------- checker */

static int vreg_ok(const struct ir_func *f, unsigned v, int type)
{
    return v != 0 && v < f->nvregs && (type == IT_NONE || f->vtype[v] == type);
}

static int mem_ok(const struct ir_func *f, const struct ir_mem *m)
{
    switch (m->base) {
    case MB_FRAME:
        return m->v != 0 && m->v < f->nslots && m->off > -((int64_t)1 << 31) &&
               m->off < ((int64_t)1 << 31);
    case MB_SYMBOL:
        return m->sym != NULL && m->off > -((int64_t)1 << 24) && m->off < ((int64_t)1 << 24);
    case MB_REG:
        return vreg_ok(f, m->v, IT_I64) && m->off > -((int64_t)1 << 31) &&
               m->off < ((int64_t)1 << 31);
    default:
        return 0;
    }
}

static int size_ok(int size)
{
    return size == 1 || size == 2 || size == 4 || size == 8;
}

/* The bytes a floating value of IR type t occupies in memory. */
static int float_size(int t)
{
    return t == IT_F32 ? 4 : t == IT_F64 ? 8 : 10;
}

/* Whether a comparison cc applies to operands of type t (unsigned ones not to floats). */
static int cc_ok(int cc, int t)
{
    return t != IT_NONE && t != IT_I128 && (IT_FLOATING(t) ? cc <= CC_GE : cc <= CC_UGE);
}

static int is_int_type(int t)
{
    return t == IT_I32 || t == IT_I64;
}

/* Why instruction i is malformed, or NULL. */
static const char *ins_problem(const struct ir_func *f, const struct ir_ins *i)
{
    int t = i->type;

    if (i->trapv && !((i->op == IR_ADD || i->op == IR_SUB || i->op == IR_MUL ||
                       i->op == IR_NEG) && is_int_type(t) && i->t != NULL &&
                      i->t->head != NULL && i->t->head->op == IR_TRAP))
        return "trapv";
    switch (i->op) {
    case IR_CONST:
        return vreg_ok(f, i->dst, t) ? NULL : "const";
    case IR_ADDR:
        return vreg_ok(f, i->dst, IT_I64) && mem_ok(f, &i->mem) ? NULL : "addr";
    case IR_PARAM:
        if (i->imm < 0 || (uint64_t)i->imm >= f->nparams || f->ptype == NULL)
            return "param";
        if (i->agg != NULL)
            return t == IT_NONE && i->dst == 0 && f->pagg != NULL &&
                   f->pagg[i->imm] == i->agg && i->mem.base == MB_FRAME &&
                   mem_ok(f, &i->mem) && !i->agg->memory ? NULL : "aggregate param";
        return vreg_ok(f, i->dst, t) && f->ptype[i->imm] == t ? NULL : "param";
    case IR_COPY:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) ? NULL : "copy";
    case IR_LOAD: case IR_STORE:
        if (!vreg_ok(f, i->op == IR_LOAD ? i->dst : i->a, t) || !mem_ok(f, &i->mem))
            return i->op == IR_LOAD ? "load" : "store";
        if (IT_FLOATING(t))
            return i->size == float_size(t) && !i->sign ? NULL : "floating size";
        if (t == IT_I128)
            return i->size == 16 && !i->sign ? NULL : "size of the type";
        if (!size_ok(i->size))
            return "size";
        return (t == IT_I32 && i->size <= 4) || (t == IT_I64 && i->size == 8) ? NULL
               : "size of the type";
    case IR_ADD: case IR_SUB: case IR_MUL:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && vreg_ok(f, i->b, t) &&
               t != IT_NONE ? NULL : "binary";
    case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM: case IR_AND: case IR_OR:
    case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && vreg_ok(f, i->b, t) &&
               is_int_type(t) ? NULL : "integer binary";
    case IR_FDIV:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && vreg_ok(f, i->b, t) &&
               IT_FLOATING(t) ? NULL : "fdiv";
    case IR_NEG:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && t != IT_NONE ? NULL : "neg";
    case IR_NOT:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && is_int_type(t) ? NULL : "not";
    case IR_ITOF:
        return vreg_ok(f, i->dst, t) && IT_FLOATING(t) && vreg_ok(f, i->a, IT_I64) ? NULL
               : "itof";
    case IR_FTOI:
        return vreg_ok(f, i->dst, IT_I64) && t == IT_I64 && vreg_ok(f, i->a, IT_NONE) &&
               IT_FLOATING(f->vtype[i->a]) ? NULL : "ftoi";
    case IR_FCONV:
        return vreg_ok(f, i->dst, t) && IT_FLOATING(t) && vreg_ok(f, i->a, IT_NONE) &&
               IT_FLOATING(f->vtype[i->a]) && f->vtype[i->a] != t ? NULL : "fconv";
    case IR_SETCC:
        return vreg_ok(f, i->dst, IT_I32) && vreg_ok(f, i->a, t) && vreg_ok(f, i->b, t) &&
               cc_ok(i->cc, t) ? NULL : "setcc";
    case IR_EXT:
        if (!vreg_ok(f, i->dst, t) || !vreg_ok(f, i->a, IT_NONE) ||
            !is_int_type(f->vtype[i->a]))
            return "ext";
        if (i->size == 4)
            return t == IT_I64 && f->vtype[i->a] == IT_I32 ? NULL : "ext 4";
        return (i->size == 1 || i->size == 2) && t == IT_I32 ? NULL : "ext size";
    case IR_TRUNC:
        if (t == IT_I64)
            return vreg_ok(f, i->dst, IT_I64) && vreg_ok(f, i->a, IT_I128) ? NULL : "trunc";
        return vreg_ok(f, i->dst, IT_I32) && vreg_ok(f, i->a, IT_I64) ? NULL : "trunc";
    case IR_PAIR:
        return vreg_ok(f, i->dst, IT_I128) && t == IT_I128 && vreg_ok(f, i->a, IT_I64) &&
               vreg_ok(f, i->b, IT_I64) ? NULL : "pair";
    case IR_HI:
        return vreg_ok(f, i->dst, IT_I64) && t == IT_I64 && vreg_ok(f, i->a, IT_I128) ? NULL
               : "hi";
    case IR_UMULW:
        return vreg_ok(f, i->dst, IT_I128) && t == IT_I128 && vreg_ok(f, i->a, IT_I64) &&
               vreg_ok(f, i->b, IT_I64) ? NULL : "umulw";
    case IR_CLZ: case IR_CTZ:
        return vreg_ok(f, i->dst, IT_I32) && t == IT_I32 && vreg_ok(f, i->a, IT_NONE) &&
               is_int_type(f->vtype[i->a]) ? NULL : "clz/ctz";
    case IR_BSWAP:
        return vreg_ok(f, i->dst, t) && vreg_ok(f, i->a, t) && is_int_type(t) ? NULL : "bswap";
    case IR_COPYN:
        return mem_ok(f, &i->mem) && vreg_ok(f, i->b, IT_I64) && vreg_ok(f, i->c, IT_I64) ? NULL
               : "copyn";
    case IR_VASTART:
        return f->variadic && f->va_slot != 0 && vreg_ok(f, i->a, IT_I64) ? NULL : "vastart";
    case IR_ASM: {
        unsigned k;

        if (i->asm_ == NULL)
            return "asm";
        for (k = 0; k < i->asm_->nops; k++) {
            const struct ir_asmop *o = &i->asm_->ops[k];

            if ((o->in && o->kind != AO_MEM && !vreg_ok(f, o->v, IT_NONE)) ||
                (o->out && o->kind != AO_MEM && !vreg_ok(f, o->dst, IT_NONE)) ||
                (o->kind == AO_MEM && !mem_ok(f, &o->mem)))
                return "asm operand";
        }
        return NULL;
    }
    case IR_XCHG: case IR_XADD: case IR_CMPXCHG:
        return vreg_ok(f, i->dst, t) && mem_ok(f, &i->mem) && vreg_ok(f, i->a, t) &&
               (i->op != IR_CMPXCHG || (vreg_ok(f, i->b, t) && i->fail_order != MO_NONE)) &&
               i->order != MO_NONE && size_ok(i->size) &&
               ((t == IT_I32 && i->size <= 4) || (t == IT_I64 && i->size == 8)) ? NULL
               : "read-modify-write";
    case IR_THREADPTR:
        return t == IT_I64 && vreg_ok(f, i->dst, IT_I64) ? NULL : "threadptr";
    case IR_TRAP:
        return t == IT_NONE ? NULL : "trap";
    case IR_CALL: {
        unsigned k;

        if (i->dst != 0 && !vreg_ok(f, i->dst, t))
            return "call result";
        if (i->sym == NULL && !vreg_ok(f, i->a, IT_I64))
            return "call target";
        if (i->agg != NULL && (i->dst != 0 || t != IT_NONE || i->mem.base != MB_FRAME ||
                               !mem_ok(f, &i->mem) || i->agg->ret_memory))
            return "call aggregate result";
        for (k = 0; k < i->nargs; k++) {
            const struct ir_callagg *a = i->aggs != NULL ? &i->aggs[k] : NULL;

            if (a != NULL && a->cls != NULL) {
                if (a->cls->memory ? !vreg_ok(f, i->args[k], IT_I64)
                                   : (i->args[k] != 0 || a->slot == 0 || a->slot >= f->nslots))
                    return "call aggregate argument";
            } else if (!vreg_ok(f, i->args[k], IT_NONE)) {
                return "call argument";
            }
        }
        return NULL;
    }
    case IR_ZERO:
        return mem_ok(f, &i->mem) && i->imm > 0 ? NULL : "zero";
    case IR_COPYMEM:
        return mem_ok(f, &i->mem) && vreg_ok(f, i->b, IT_I64) && i->imm > 0 ? NULL
               : "copymem";
    case IR_JMP:
        return i->t != NULL ? NULL : "jmp";
    case IR_BR:
        return vreg_ok(f, i->a, t) && is_int_type(t) && i->t != NULL && i->f != NULL ? NULL
               : "br";
    case IR_BRCMP:
        return vreg_ok(f, i->a, t) && vreg_ok(f, i->b, t) && cc_ok(i->cc, t) &&
               i->t != NULL && i->f != NULL ? NULL : "brcmp";
    case IR_RET:
        if (i->agg != NULL)
            return i->a == 0 && i->mem.base == MB_FRAME && mem_ok(f, &i->mem) &&
                   !i->agg->ret_memory ? NULL : "aggregate ret";
        return i->a == 0 || vreg_ok(f, i->a, t) ? NULL : "ret";
    default:
        return "unknown operation";
    }
}

/* 0 if f is well formed, else an internal error (a bug in the lowering) and -1. */
int ir_check(struct cg *g, struct ir_func *f)
{
    const struct ir_block *b;

    for (b = f->blocks; b != NULL; b = b->next) {
        const struct ir_ins *i;

        if (b->tail == NULL || (!is_terminator(b->tail->op) && b->tail->op != IR_TRAP)) {
            cg_error(g, f->file, f->line, "internal error: IR block %u does not end in "
                     "a jump, return or trap", b->id);
            return -1;
        }
        for (i = b->head; i != NULL; i = i->next) {
            const char *why = ins_problem(f, i);

            if (why == NULL && is_terminator(i->op) && i != b->tail)
                why = "terminator inside a block";
            if (why != NULL) {
                cg_error(g, i->file != NULL ? i->file : f->file,
                         i->file != NULL ? i->line : f->line,
                         "internal error: malformed IR instruction (%s, %s)",
                         ir_op_name(i->op), why);
                return -1;
            }
        }
    }
    return 0;
}
