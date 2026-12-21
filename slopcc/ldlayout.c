/*
 * slopld's layout (ld.h; docs/slopcc/README.md §12, "Output file"):
 *
 *   address LD_BASE, file offset 0   ELF header, program headers  \ LOAD  R
 *                                    .rodata                      /
 *   next page                        .text                          LOAD  R X
 *   next page                        .tdata, .data, then .bss       LOAD  RW
 *
 * Every input section goes into its output section in link order (objects in the
 * order they were linked, each object's sections in its section-header order), at its
 * alignment; the common symbols follow the input .bss sections. Each segment starts on
 * a page of its own, in memory and in the file (file offset = address - LD_BASE), so no
 * page is mapped with two sets of permissions and none is writable and executable.
 * .tdata and .tbss are the initial image of the thread-local storage, the PT_TLS segment:
 * .tbss lies right after .tdata there, but it takes no memory in the program (each thread
 * gets its own zeroes), so its addresses overlap those of .data and .bss. The segment
 * starts at its alignment, the larger of the two sections', as the thread pointer's place
 * (set_tls) and the run-time library need.
 * Every address stays below LD_ADDR_LIMIT, as the small code model of the input
 * requires.
 */

#include "elf.h"
#include "ld.h"

static const char *const out_name[OUT_COUNT] = {
    ".rodata", ".text", ".tdata", ".tbss", ".data", ".bss"
};

static int too_large(struct ld *ld)
{
    tool_error(ld->t, "the output does not fit below address 0x%x", LD_ADDR_LIMIT);
    return 0;
}

/* Places the input sections of output section k; returns 0 if it gets too large. */
static int place(struct ld *ld, unsigned k)
{
    struct ld_outsec *out = &ld->out[k];
    uint64_t off = 0, align = 1;
    size_t i, j;

    out->name = out_name[k];
    for (i = 0; i < ld->nobj; i++) {
        struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.shnum; j++) {
            struct ld_sec *s = &o->sec[j];
            uint64_t a = o->e.sec[j].align;

            if (s->kind != SK_ALLOC || s->out != k)
                continue;
            if (a < 1)
                a = 1;
            if (!u64_align(off, a, &off))
                return too_large(ld);
            s->off = off;
            if (!u64_add(off, o->e.sec[j].size, &off) || off > LD_ADDR_LIMIT)
                return too_large(ld);
            if (a > align)
                align = a;
            out->nsec++;
        }
    }
    if (k == OUT_BSS) {
        /* The common symbols, in the order they were first seen. */
        ld->common_off = off;
        for (i = 0; i < ld->nsyms; i++) {
            struct ld_sym *g = ld->syms[i];

            if (g->state != GS_COMMON)
                continue;
            if (!u64_align(off, g->common_align, &off))
                return too_large(ld);
            g->common_off = off;
            if (!u64_add(off, g->common_size, &off) || off > LD_ADDR_LIMIT)
                return too_large(ld);
            if (g->common_align > align)
                align = g->common_align;
        }
        ld->common_size = off - ld->common_off;
    }
    out->size = off;
    out->align = align;
    return 1;
}

/* Address of output section k placed at or after `at` with alignment `min`. */
static int put(struct ld *ld, unsigned k, uint64_t at, uint64_t min, uint64_t *end)
{
    struct ld_outsec *out = &ld->out[k];
    uint64_t a = out->align > min ? out->align : min;

    if (!u64_align(at, a, &out->addr) || !u64_add(out->addr, out->size, end) ||
        *end > LD_ADDR_LIMIT)
        return too_large(ld);
    return 1;
}

/* Places the thread-local storage's image at or after `at` (the start of the writable
   segment) and the thread pointer; *end is where the data that follows may start. */
static int put_tls(struct ld *ld, uint64_t at, uint64_t *end)
{
    struct ld_outsec *td = &ld->out[OUT_TDATA], *tb = &ld->out[OUT_TBSS];
    uint64_t tend;

    ld->has_tls = 1;
    ld->tls_align = td->align > tb->align ? td->align : tb->align;
    td->align = ld->tls_align;
    if (!put(ld, OUT_TDATA, at, LD_PAGE, end) || !put(ld, OUT_TBSS, *end, 1, &tend))
        return 0;
    ld->tls_addr = td->addr;
    ld->tls_filesz = td->size;
    ld->tls_memsz = tend - td->addr;
    if (!u64_align(tend, ld->tls_align, &ld->tp))
        return too_large(ld);
    return 1;
}

int ld_layout(struct ld *ld)
{
    uint64_t end, min;
    unsigned k;
    size_t i, j;

    for (k = 0; k < OUT_COUNT; k++) {
        if (!place(ld, k))
            return 0;
    }
    if (ld->out[OUT_TEXT].size == 0) {
        tool_error(ld->t, "no code: the output's .text section would be empty");
        return 0;
    }
    /* LOAD R, LOAD RX, LOAD RW if there is data, PT_TLS if an input has a thread-local
       section, and PT_GNU_STACK. */
    ld->nphdr = 3;
    if (ld->out[OUT_TDATA].size != 0 || ld->out[OUT_DATA].size != 0 ||
        ld->out[OUT_BSS].size != 0)
        ld->nphdr++;
    if (ld->out[OUT_TDATA].nsec != 0 || ld->out[OUT_TBSS].nsec != 0)
        ld->nphdr++;
    ld->headers_size = ELF_EHDR_SIZE + (uint64_t)ld->nphdr * ELF_PHDR_SIZE;

    if (!put(ld, OUT_RODATA, LD_BASE + ld->headers_size, 1, &end) ||
        !put(ld, OUT_TEXT, end, LD_PAGE, &end))
        return 0;
    if ((ld->out[OUT_TDATA].nsec != 0 || ld->out[OUT_TBSS].nsec != 0) &&
        !put_tls(ld, end, &end))
        return 0;
    /* The first section with bytes in the writable segment starts a page. */
    min = ld->out[OUT_TDATA].size != 0 ? 1 : LD_PAGE;
    if (ld->out[OUT_DATA].size != 0) {
        if (!put(ld, OUT_DATA, end, min, &end) || !put(ld, OUT_BSS, end, 1, &end))
            return 0;
    } else {
        /* Empty .data may still define symbols at the shared .bss start. */
        if (ld->out[OUT_DATA].align > min)
            min = ld->out[OUT_DATA].align;
        if (!put(ld, OUT_BSS, end, min, &end))
            return 0;
        ld->out[OUT_DATA].addr = ld->out[OUT_BSS].addr;
    }

    for (i = 0; i < ld->nobj; i++) {
        struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.shnum; j++) {
            struct ld_sec *s = &o->sec[j];

            if (s->kind == SK_ALLOC)
                s->addr = ld->out[s->out].addr + s->off;
        }
    }
    for (i = 0; i < ld->nsyms; i++) {
        struct ld_sym *g = ld->syms[i];
        const struct eobj_sym *s;

        if (g->state == GS_COMMON) {
            g->addr = ld->out[OUT_BSS].addr + g->common_off;
            continue;
        }
        s = &g->def->e.sym[g->def_index];
        if (s->shndx == SHN_ABS)
            g->addr = s->value;
        else
            g->addr = g->def->sec[s->shndx].addr + s->value;
    }
    return 1;
}
