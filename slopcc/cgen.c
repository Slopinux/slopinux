/*
 * The code generator's driver (ir.h, docs/slopcc/README.md §10): the analysed
 * translation unit in source order, one item at a time: each function definition is
 * lowered to IR, checked, written (assembly or --dump-ir) together with the static data
 * found in it (string literals, block-scope statics), and its IR released; each
 * file-scope object with an initializer is written where it is defined; objects only
 * tentatively defined are written at the end (C17 6.9.2p2), in the order of their
 * first declarations.
 *
 * Two passes: the first lowers everything and writes nothing, so that every refusal
 * ("not supported yet"), error and limit (the frame size, x86_frame(); the memory the
 * second pass needs, cc_codegen()) is found before any text is written; the second
 * writes. Both lower the same tree in the same order, so they number labels and
 * symbols alike and the second cannot meet an error the first did not; only a failed
 * write of the output can stop it.
 *
 * What is refused (each a FILE:LINE "not supported yet" error naming the sub-item that
 * adds it; README §14 "The border after 14f"): the overflow builtins on 128 bits,
 * structures aligned to more than 16 bytes passed by value, the __asm__ forms no source
 * uses, and automatic objects aligned to more than 16 bytes.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ir.h"

void cg_error(struct cg *g, const char *file, unsigned line, const char *fmt, ...)
{
    char text[400], *msg = text;
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (n > 0 && (size_t)n >= sizeof text) {
        /* a message with a long name: formatted again at its full length */
        msg = pp_alloc(g->pp, (size_t)n + 1);
        if (msg != NULL) {
            va_start(ap, fmt);
            (void)vsnprintf(msg, (size_t)n + 1, fmt, ap);
            va_end(ap);
        } else {
            msg = text;
        }
    }
    if (!g->failed)
        pp_error_at(g->pp, file != NULL ? file : g->s->p->main_file, line, "%s", msg);
    g->failed = 1;
    g->errors = 1;
}

void cg_unsupported(struct cg *g, const char *file, unsigned line, const char *what)
{
    if (!g->failed)
        sunsupported(g->s, file, line, what);
    g->failed = 1;
    g->errors = 1;
}

/* The IR type of a scalar type. */
int cg_ir_type(struct cg *g, const struct type *t, const char *file, unsigned line)
{
    switch (t->kind) {
    case TY_BOOL: case TY_CHAR: case TY_SCHAR: case TY_UCHAR: case TY_SHORT: case TY_USHORT:
    case TY_INT: case TY_UINT: case TY_ENUM:
        return IT_I32;
    case TY_LONG: case TY_ULONG: case TY_LLONG: case TY_ULLONG: case TY_POINTER:
        return IT_I64;
    case TY_INT128: case TY_UINT128:
        return IT_I128;
    case TY_FLOAT:
        return IT_F32;
    case TY_DOUBLE:
        return IT_F64;
    case TY_LDOUBLE:
        return IT_F80;
    default:
        cg_error(g, file, line, "internal error: no value of this type");
        return IT_NONE;
    }
}

uint64_t cg_size(const struct type *t)
{
    uint64_t size;

    return t != NULL && type_size(t, &size) == 0 ? size : 0;
}

/* The bytes a scalar value of type t occupies: its size, but 10 of the 16 bytes of a
 * long double (the rest is padding, never read or written). */
int cg_value_size(const struct type *t)
{
    return t->kind == TY_LDOUBLE ? 10 : (int)cg_size(t);
}

/* An object's alignment: its type's, or the stricter one _Alignas or aligned asked;
 * at least 16 for an array of 16 bytes or more, automatic or static (System V ABI
 * 3.1.2 "Aggregates and Unions", which code compiled by GCC may rely on). */
uint64_t cg_object_align(const struct decl *d, const struct type *t)
{
    uint64_t a = type_align(t);

    if (d != NULL && d->oalign > a)
        a = d->oalign;
    if (t->kind == TY_ARRAY && cg_size(t) >= 16 && a < 16)
        a = 16;
    return a;
}

/* An automatic object (declared, or a compound literal) of type t that cannot have a
 * frame slot: one aligned to more than 16 bytes (the frame is aligned to 16, D-140).
 * 0 if it can have one, else -1 after the refusal. (Before 14f, objects holding an
 * __int128 were refused here too.) */
int cg_auto_object(struct cg *g, const struct decl *d, const struct type *t,
                   const char *file, unsigned line)
{
    if (cg_object_align(d, t) > 16) {
        cg_unsupported(g, file, line, "automatic objects aligned to more than 16 bytes");
        return -1;
    }
    return 0;
}

/* A block-scope static or thread-local object of the function being lowered: a `.Ls`
 * symbol, and its data, written after the function. */
struct ir_sym *cg_block_static(struct cg *g, struct decl *d)
{
    struct ir_sym *s = ir_gen_sym(g, "s", 0);
    struct ir_data *data;

    if (s == NULL)
        return NULL;
    s->is_tls = d->duration == SD_THREAD;
    d->cg = s;
    d->cg_gen = g->gen;
    data = data_object(g, d, s, d->type, 0, 1);
    if (data != NULL)
        cg_pending(g, data);
    return s;
}

/* The symbol of an object or function with linkage (one per entity, named as in C),
 * or of a block-scope static object (set where it is declared; __func__ where it is
 * first used, so that a function that does not use it has no such object). */
struct ir_sym *cg_decl_sym(struct cg *g, struct decl *d)
{
    if (d->kind == D_FUNC || d->linkage != L_NONE) {
        struct decl *e = d->entity != NULL ? d->entity : d;

        if (e->cg == NULL) {
            struct ir_sym *s = ir_sym(g, d->name->name, d->kind == D_FUNC, 1);

            if (s != NULL)
                s->is_tls = d->kind == D_VAR && d->duration == SD_THREAD;
            e->cg = s;
        }
        return e->cg;
    }
    if (d->cg_gen == g->gen && d->cg != NULL)
        return d->cg;
    if (d->implicit && g->fn != NULL)
        return cg_block_static(g, d);
    cg_error(g, d->file, d->line, "internal error: static object '%s' used before its "
             "declaration", d->name != NULL ? d->name->name : "?");
    return NULL;
}

/* The object of a compound literal at file scope (static), written once per pass
 * after the item that first refers to it. */
struct ir_sym *cg_compound_sym(struct cg *g, struct decl *d)
{
    struct ir_sym *sym;
    struct ir_data *data;

    if (d->cg_gen == g->pass_gen && d->cg != NULL)
        return d->cg;
    sym = ir_gen_sym(g, "cl", 1);
    if (sym == NULL)
        return NULL;
    d->cg = sym;
    d->cg_gen = g->pass_gen;
    data = data_object(g, d, sym, d->type, 0, 1);
    if (data != NULL)
        cg_pending(g, data);
    return sym;
}

void cg_pending(struct cg *g, struct ir_data *d)
{
    if (g->npending == g->cappending) {
        size_t cap = g->cappending == 0 ? 16 : g->cappending * 2;
        struct ir_data **n = ir_alloc(g, cap * sizeof *n);

        if (n == NULL)
            return;
        if (g->npending != 0)
            memcpy(n, g->pending, g->npending * sizeof *n);
        g->pending = n;
        g->cappending = cap;
    }
    g->pending[g->npending++] = d;
}

/* Whether the code generator can do a function type, for a definition or a call: its
 * result and (for a definition) its parameters; 0, or -1 after a refusal. */
int cg_check_func_type(struct cg *g, const struct type *ft, const char *file, unsigned line,
                       int calling)
{
    const struct type *r = ft->base;
    const struct decl *p;
    struct ir_agg a;

    if (is_struct_union(r)) {
        if (abi_classify(g, r, &a, file, line) < 0)
            return -1;
    } else if (!is_void(r) && cg_ir_type(g, r, file, line) == IT_NONE) {
        return -1;
    }
    if (calling)
        return 0;
    for (p = ft->params; p != NULL; p = p->next) {
        if (is_struct_union(p->type)) {
            if (abi_classify(g, p->type, &a, p->file, p->line) < 0)
                return -1;
        } else if (cg_ir_type(g, p->type, p->file, p->line) == IT_NONE) {
            return -1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- items */

static void begin_item(struct cg *g)
{
    g->gen++;
    cc_arena_init(&g->arena, IR_MEMORY);
    g->failed = 0;
    g->fn = NULL;
    g->fdecl = NULL;
    g->pending = NULL;
    g->npending = g->cappending = 0;
    g->brk = g->cont = NULL;
    g->sw = NULL;
}

static void end_item(struct cg *g)
{
    size_t i;

    if (!g->failed && g->emit) {
        for (i = 0; i < g->npending && !g->write_failed; i++) {
            if (g->dump_ir)
                dump_data(g, g->pending[i]);
            else
                out_data(g, g->pending[i]);
        }
    }
    if (g->failed)
        g->errors = 1;
    cc_arena_release(&g->arena);
    g->fn = NULL;
    g->pending = NULL;
}

/* Raises the alignment kept in the entity of each object with linkage in the list to
 * what this declaration of it asks for (C17 6.7.5p6-p7; D-140 choice 14). */
static void merge_aligns(const struct decl *d)
{
    for (; d != NULL; d = d->next)
        if (d->kind == D_VAR && d->linkage != L_NONE && d->entity != NULL &&
            d->oalign > d->entity->oalign)
            d->entity->oalign = d->oalign;
}

/* Points every named label of the function's body at its own N_LABEL node (the
 * analysis left the last function's labels in the identifiers), and merges the
 * alignments of its block-scope extern declarations. */
static void scan_body(struct node *n, struct decl *fn)
{
    struct node *i;

    for (; n != NULL; n = NULL) {
        switch (n->kind) {
        case N_BLOCK:
            for (i = n->a; i != NULL; i = i->next)
                scan_body(i, fn);
            break;
        case N_DECL:
            merge_aligns(n->decl);
            break;
        case N_IF:
            scan_body(n->b, fn);
            for (i = n->d; i != NULL; i = i->next)
                scan_body(i->b, fn);
            scan_body(n->c, fn);
            break;
        case N_SWITCH: case N_WHILE: case N_DO:
            scan_body(n->b, fn);
            break;
        case N_FOR:
            scan_body(n->d, fn);
            break;
        case N_CASE: case N_DEFAULT: case N_LABEL:
            for (i = n; i != NULL; i = i->d) {
                if (i->kind == N_LABEL) {
                    i->name->label = i;
                    i->name->label_fn = fn;
                }
            }
            scan_body(n->b, fn);
            break;
        default:
            break;
        }
    }
}

static int is_main(const struct decl *d, const struct type *ft)
{
    return d->linkage == L_EXTERNAL && d->name != NULL && strcmp(d->name->name, "main") == 0 &&
           ft->base->kind == TY_INT;
}

/* The type a parameter's argument arrives in: its own with a prototype, else the
 * default argument promotions of it (6.5.2.2p6: integer promotions, float to double). */
static struct type *passed_type(struct cg *g, const struct type *ft, struct decl *p)
{
    struct type *t;

    if (ft->proto == FN_PROTOTYPE)
        return p->type;
    t = promoted(g->s, unqual(g->s, p->type));
    return t->kind == TY_FLOAT ? g->s->basic[TY_DOUBLE] : t;
}

static void frame_mem(struct ir_mem *m, unsigned slot)
{
    m->base = MB_FRAME;
    m->v = slot;
    m->sym = NULL;
    m->off = 0;
}

/*
 * The parameters: each incoming argument is read first (IR_PARAM, before code that
 * could disturb the registers), then made canonical, converted to the parameter's type
 * (a function defined without a prototype receives promoted arguments, C17 6.9.1p10,
 * 6.5.2.2p6) and stored in the parameter's frame slot. An aggregate in registers is
 * stored by its IR_PARAM straight into its slot (padded to whole eightbytes); one in
 * memory needs no code: its slot is where the caller put it (ir_slot.incoming).
 *
 * A function returning an aggregate in memory receives the address to return it at as
 * a hidden first argument (System V ABI 3.2.3), parameter 0 of the IR function, kept in
 * g->sret_slot.
 */
static void lower_params(struct cg *g, struct type *ft)
{
    struct decl *p;
    unsigned k = 0, n = 0, first = 0, *raw;
    struct ir_mem m;

    for (p = ft->params; p != NULL; p = p->next)
        n++;
    if (is_struct_union(g->ret)) {
        if (abi_classify(g, g->ret, &g->ret_agg, g->fdecl->file, g->fdecl->line) < 0)
            return;
        first = g->ret_agg.ret_memory;
    }
    g->fn->nparams = n + first;
    g->fn->variadic = ft->variadic;
    if (ft->variadic) {
        g->fn->va_slot = ir_slot(g, 176, 16, "(register save area)");
        if (g->fn->va_slot == 0)
            return;
    }
    if (n + first == 0)
        return;
    raw = ir_alloc(g, (n + first) * sizeof *raw);
    g->fn->ptype = ir_alloc(g, n + first);
    g->fn->pagg = ir_alloc(g, (n + first) * sizeof *g->fn->pagg);
    if (raw == NULL || g->fn->ptype == NULL || g->fn->pagg == NULL)
        return;
    if (first) {
        struct ir_ins *i;

        g->fn->ptype[0] = IT_I64;
        raw[0] = ir_vreg(g, IT_I64);
        i = ir_ins(g, IR_PARAM, IT_I64);
        if (i == NULL)
            return;
        i->dst = raw[0];
        i->imm = 0;
    }
    for (p = ft->params, k = first; p != NULL && !g->failed; p = p->next, k++) {
        struct type *rt = passed_type(g, ft, p);
        struct ir_ins *i;

        if (is_struct_union(p->type)) {
            struct ir_agg *a = ir_alloc(g, sizeof *a);

            if (a == NULL || abi_classify(g, p->type, a, p->file, p->line) < 0)
                return;
            g->fn->pagg[k] = a;
            g->fn->ptype[k] = IT_NONE;
            p->cg_slot = ir_slot(g, a->memory ? a->size : abi_padded(a),
                                 a->align < 8 ? 8 : a->align,
                                 p->name != NULL ? p->name->name : NULL);
            p->cg_gen = g->gen;
            if (p->cg_slot == 0)
                return;
            if (a->memory) {
                g->fn->slots[p->cg_slot].incoming = k + 1;
                continue;
            }
            i = ir_ins(g, IR_PARAM, IT_NONE);
            if (i == NULL)
                return;
            i->imm = k;
            i->agg = a;
            frame_mem(&i->mem, p->cg_slot);
            continue;
        }
        {
            int it = cg_ir_type(g, rt, p->file, p->line);

            if (it == IT_NONE)
                return;
            g->fn->ptype[k] = (unsigned char)it;
            raw[k] = ir_vreg(g, it);
            i = ir_ins(g, IR_PARAM, it);
            if (i == NULL)
                return;
            i->dst = raw[k];
            i->imm = k;
        }
    }
    if (first && !g->failed) {
        g->sret_slot = ir_slot(g, 8, 8, "(return address)");
        frame_mem(&m, g->sret_slot);
        if (g->sret_slot != 0)
            ir_store(g, &m, raw[0], 8, 0);
    }
    for (p = ft->params, k = first; p != NULL && !g->failed; p = p->next, k++) {
        struct type *rt = passed_type(g, ft, p);
        unsigned v;

        if (is_struct_union(p->type))
            continue;
        v = lower_canonical(g, raw[k], rt);
        v = lower_convert(g, v, rt, p->type);
        p->cg_slot = ir_slot(g, cg_size(p->type), type_align(p->type),
                             p->name != NULL ? p->name->name : NULL);
        p->cg_gen = g->gen;
        frame_mem(&m, p->cg_slot);
        if (p->cg_slot != 0 && v != 0)
            ir_store(g, &m, v, cg_value_size(p->type), 0);
    }
}

static void lower_function(struct cg *g, struct node *n)
{
    struct decl *d = n->decl, *e = d->entity != NULL ? d->entity : d;
    struct type *ft = d->deftype != NULL ? d->deftype : d->type;
    struct ir_func *f;

    if (d->body == NULL || inline_definition(e->latest != NULL ? e->latest : d))
        return; /* an inline definition is no external definition (C17 6.7.4p7) */
    begin_item(g);
    f = ir_new_func(g, cg_decl_sym(g, d), d->file, d->line);
    if (f != NULL) {
        f->global = d->linkage == L_EXTERNAL;
        g->fdecl = d;
        g->ret = ft->base;
        g->sret_slot = 0;
        g->trap = NULL;
        g->addr_node = NULL;
        g->unchecked = 0;
        ir_located(g, d->file, d->line);
        if (cg_check_func_type(g, ft, d->file, d->line, 0) == 0) {
            lower_params(g, ft);
            scan_body(d->body, d);
            lower_stmt(g, d->body);
            if (!g->failed && !ir_terminated(g)) {
                /* reaching the } of main returns 0 (C17 5.1.2.2.3) */
                struct ir_ins *i;
                unsigned v = is_main(d, ft) ? ir_const(g, IT_I32, 0) : 0;

                i = ir_ins(g, IR_RET, v != 0 ? IT_I32 : IT_NONE);
                if (i != NULL)
                    i->a = v;
            }
            chk_finish(g); /* the trap block after the last block (14k) */
            if (!g->failed && ir_check(g, f) == 0 && g->opt != 0) {
                opt_function(g, f); /* 14l */
                if (!g->failed && ir_check(g, f) != 0)
                    g->failed = 1;
            }
            if (!g->failed && x86_frame(g, f) == 0 && g->emit) {
                if (g->dump_ir)
                    dump_function(g, f);
                else
                    x86_function(g, f);
            }
        }
    }
    end_item(g);
}

/* A file-scope object, written once (where it is defined with an initializer, or at
 * the end as a tentative definition with the entity's type). */
static void lower_object(struct cg *g, struct decl *d, struct decl *e)
{
    struct ir_data *data;
    struct ir_sym *sym;

    if (e->cg_gen == g->pass_gen)
        return;
    e->cg_gen = g->pass_gen;
    begin_item(g);
    if ((sym = cg_decl_sym(g, d)) != NULL) {
        data = data_object(g, d, sym, e->etype, e->linkage == L_EXTERNAL, e->oalign);
        if (data != NULL && !g->failed && g->emit) {
            if (g->dump_ir)
                dump_data(g, data);
            else
                out_data(g, data);
        }
    }
    end_item(g);
}

/* An __asm__ outside a function: its text, where it stands in the source (D-200). */
static void lower_file_asm(struct cg *g, struct node *n)
{
    const struct strlit *s = n->b->str;
    size_t k;

    begin_item(g);
    for (k = 0; k < s->count && !g->failed; k++) {
        if (s->units[k] >= 128 || s->units[k] == 0)
            refuse_asm_char(g, n, s->units[k]);
    }
    if (!g->failed && g->emit) {
        if (g->dump_ir)
            dump_file_asm(g, s);
        else
            out_file_asm(g, s);
    }
    end_item(g);
}

/* Before the first object is written: any declaration may ask for its alignment, also
 * one after its definition. */
static void collect_aligns(struct sema *s)
{
    struct node *n;

    for (n = s->p->top; n != NULL; n = n->next) {
        if (n->kind == N_DECL)
            merge_aligns(n->decl);
        else if (n->kind == N_FUNCDEF)
            scan_body(n->decl->body, n->decl);
    }
}

static void pass(struct cg *g)
{
    struct node *n;
    struct sema *s = g->s;
    size_t i;

    g->gen++;
    g->pass_gen = g->gen;
    g->labels = 0;
    g->symbols = 0;
    for (n = s->p->top; n != NULL && !s->pp->fatal; n = n->next) {
        struct decl *d;

        if (n->kind == N_FUNCDEF) {
            lower_function(g, n);
            continue;
        }
        if (n->kind == N_ASM) {
            lower_file_asm(g, n);
            continue;
        }
        if (n->kind != N_DECL)
            continue;
        for (d = n->decl; d != NULL && !s->pp->fatal; d = d->next) {
            if (d->kind == D_VAR && d->init != NULL && d->linkage != L_NONE)
                lower_object(g, d, d->entity != NULL ? d->entity : d);
        }
    }
    for (i = 0; i < s->nentities && !s->pp->fatal; i++) {
        struct decl *e = s->entities[i];

        if (e->kind == D_VAR && e->has_def)
            lower_object(g, e->latest != NULL ? e->latest : e, e);
    }
}

/*
 * Generates the translation unit analysed by cc_sema(): assembly text, or with dump_ir
 * the IR as text, handed to flush(ctx, data, len) in pieces built in `out`. 0, or -1
 * after errors (reported, nothing written) or a failed flush.
 */
int cc_codegen(struct sema *s, int dump_ir, unsigned sanitize, unsigned opt, struct cc_buf *out,
               int (*flush)(void *ctx, const char *data, size_t len), void *ctx)
{
    struct cg *g = salloc(s, sizeof *g);
    struct cc_arena *a = &s->pp->arena;
    size_t before;

    if (g == NULL || s->pp->errors != 0)
        return -1;
    before = a->used;
    g->s = s;
    g->pp = s->pp;
    g->dump_ir = dump_ir;
    g->sanitize = sanitize;
    g->opt = opt;
    g->out = out;
    g->flush = flush;
    g->ctx = ctx;
    g->section = -1;
    collect_aligns(s);
    pass(g);
    if (g->errors || s->pp->errors != 0)
        return -1;
    /* pass 2 lowers the same tree again and takes at most what pass 1 took from the
     * translation unit's arena (symbols of block-scope statics and file-scope compound
     * literals; the rest is cached or in the per-function arena), so the memory limit
     * too is found before anything is written */
    if (a->used - before > a->limit - a->used || out_prepare(g) < 0 ||
        a->used - before > a->limit - a->used) {
        if (!s->pp->fatal)
            pp_fatal_here(s->pp, "memory limit of %lu bytes exceeded",
                          (unsigned long)a->limit);
        return -1;
    }
    g->emit = 1;
    pass(g);
    if (g->errors || s->pp->errors != 0)
        return -1;
    if (!dump_ir)
        out_str(g, "\t.section\t.note.GNU-stack,\"\",@progbits\n");
    out_drain(g);
    return g->write_failed ? -1 : 0;
}
