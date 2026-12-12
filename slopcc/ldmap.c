/*
 * slopld's link map (-Map; docs/slopcc/README.md §10, "Link map"). The layout follows
 * the one GNU ld prints, because the ELF audit (scripts/elf-audit.py, ARCHITECTURE.md
 * §4.1) reads it: one "LOAD PATH" line per input file, the "Linker script and memory
 * map" heading, and under each output section its input sections, each followed by the
 * global symbols it defines:
 *
 *   .text           0x0000000000401000      0x60f
 *    .text          0x0000000000401000       0x8d build/obj/slophello/slophello.o
 *                   0x0000000000401000                main
 *
 * A section name of 14 characters or more stands on a line of its own and the entry
 * continues on the next line. Before the memory map come the archive members linked
 * (with the object and symbol that caused it) and the input sections dropped.
 */

#include <string.h>

#include "elf.h"
#include "ld.h"

static void section_line(struct buf *m, const char *name, uint64_t addr, uint64_t size,
                         const char *where)
{
    char num[24];

    (void)snprintf(num, sizeof num, "0x%llx", (unsigned long long)size);
    buf_puts(m, " ");
    buf_puts(m, name);
    if (strlen(name) >= 14)
        buf_printf(m, "\n%16s", "");
    else
        buf_printf(m, "%*s", (int)(15 - strlen(name)), "");
    buf_printf(m, "0x%016llx %10s", (unsigned long long)addr, num);
    if (where != NULL) {
        buf_puts(m, " ");
        buf_puts(m, where);
    }
    buf_puts(m, "\n");
}

static void symbol_line(struct buf *m, uint64_t addr, const char *name)
{
    buf_printf(m, "%16s0x%016llx%16s", "", (unsigned long long)addr, "");
    buf_puts(m, name);
    buf_puts(m, "\n");
}

/* Globals defined by `o`, sorted by section, address and order (a stable merge sort). */
struct entry {
    unsigned shndx;
    uint64_t addr;
    const struct ld_sym *g;
};

static int before(const struct entry *a, const struct entry *b)
{
    if (a->shndx != b->shndx)
        return a->shndx < b->shndx;
    if (a->addr != b->addr)
        return a->addr < b->addr;
    return a->g->order < b->g->order;
}

static void sort_entries(struct entry *e, struct entry *tmp, size_t n)
{
    size_t mid = n / 2, i = 0, j, k = 0;

    if (n < 2)
        return;
    sort_entries(e, tmp, mid);
    sort_entries(e + mid, tmp, n - mid);
    j = mid;
    while (i < mid && j < n)
        tmp[k++] = before(&e[j], &e[i]) ? e[j++] : e[i++];
    while (i < mid)
        tmp[k++] = e[i++];
    while (j < n)
        tmp[k++] = e[j++];
    memcpy(e, tmp, n * sizeof *e);
}

static void object_sections(struct ld *ld, struct buf *m, const struct ld_obj *o,
                            unsigned k, const struct entry *e, size_t ne)
{
    size_t i;
    unsigned j;

    (void)ld;
    for (j = 1; j < o->e.shnum; j++) {
        const struct ld_sec *s = &o->sec[j];

        if (s->kind != SK_ALLOC || s->out != k)
            continue;
        section_line(m, o->e.sec[j].name, s->addr, o->e.sec[j].size, ld_where(o));
        for (i = 0; i < ne; i++) {
            if (e[i].shndx == j)
                symbol_line(m, e[i].addr, e[i].g->name);
        }
    }
}

void ld_write_map(struct ld *ld, struct buf *m)
{
    struct entry *e, *tmp;
    size_t i, j, cap = 1;
    unsigned k;

    buf_puts(m, "Archive member included to satisfy reference by file (symbol)\n\n");
    for (i = 0; i < ld->npull; i++) {
        buf_puts(m, ld_where(ld->pull[i].member));
        buf_printf(m, "\n%30s", "");
        buf_puts(m, ld_where(ld->pull[i].by));
        buf_puts(m, " (");
        buf_puts(m, ld->pull[i].sym);
        buf_puts(m, ")\n");
    }
    buf_puts(m, "\nDiscarded input sections\n\n");
    for (i = 0; i < ld->nobj; i++) {
        const struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.shnum; j++) {
            if (o->sec[j].kind == SK_DISCARD)
                section_line(m, o->e.sec[j].name, 0, o->e.sec[j].size, ld_where(o));
        }
    }
    buf_puts(m, "\nLinker script and memory map\n\n");
    for (i = 0; i < ld->opt->ninputs; i++) {
        buf_puts(m, "LOAD ");
        buf_puts(m, ld->opt->inputs[i].path);
        buf_puts(m, "\n");
    }
    for (i = 0; i < ld->nobj; i++) {
        if (ld->obj[i]->e.nsym > cap)
            cap = ld->obj[i]->e.nsym;
    }
    e = tool_array(ld->t, cap, sizeof *e);
    tmp = tool_array(ld->t, cap, sizeof *tmp);
    if (e == NULL || tmp == NULL) {
        m->failed = 1;
        return;
    }
    for (k = 0; k < OUT_COUNT; k++) {
        const struct ld_outsec *out = &ld->out[k];
        char num[24];

        if (out->size == 0 && out->nsec == 0)
            continue;
        (void)snprintf(num, sizeof num, "0x%llx", (unsigned long long)out->size);
        buf_printf(m, "\n%-15s 0x%016llx %10s\n", out->name, (unsigned long long)out->addr,
                   num);
        for (i = 0; i < ld->nobj; i++) {
            const struct ld_obj *o = ld->obj[i];
            size_t ne = 0;

            for (j = o->e.first_global; j < o->e.nsym; j++) {
                const struct eobj_sym *s = &o->e.sym[j];
                const struct ld_sym *g = o->gsym[j];

                if (g->def != o || g->def_index != j || g->state != GS_DEFINED ||
                    s->shndx == SHN_ABS)
                    continue;
                e[ne].shndx = s->shndx;
                e[ne].addr = g->addr;
                e[ne].g = g;
                ne++;
            }
            sort_entries(e, tmp, ne);
            object_sections(ld, m, o, k, e, ne);
        }
        if (k == OUT_BSS) {
            for (i = 0; i < ld->nsyms; i++) {
                const struct ld_sym *g = ld->syms[i];

                if (g->state != GS_COMMON)
                    continue;
                section_line(m, "COMMON", g->addr, g->common_size, ld_where(g->def));
                symbol_line(m, g->addr, g->name);
            }
        }
    }
}
