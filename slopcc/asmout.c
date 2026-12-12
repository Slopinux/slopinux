/*
 * The assembly text (ir.h, docs/slopcc/README.md §10 "What slopcc emits"): the output
 * buffer, sections, symbol definitions and static data. The text goes out in pieces
 * of about 1 MiB (as --dump-types does), so its size is not limited by the arena.
 *
 * Data is written as `.byte` lists of decimal values (16 per line), `.zero N` for zero
 * fill and `.quad SYMBOL+N` for address constants; no other data directive, no string
 * directive, so the assembler needs no escape rules.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ir.h"

#define OUT_CHUNK ((size_t)1 << 20)

void out_drain(struct cg *g)
{
    if (!g->write_failed && g->out->len != 0) {
        if (g->flush(g->ctx, g->out->data, g->out->len) < 0)
            g->write_failed = 1;
    }
    g->out->len = 0;
}

void out_put(struct cg *g, const char *s, size_t n)
{
    if (g->write_failed)
        return;
    if (buf_append(g->pp, g->out, s, n) < 0) {
        g->write_failed = 1;
        return;
    }
    if (g->out->len >= OUT_CHUNK)
        out_drain(g);
}

void out_str(struct cg *g, const char *s)
{
    out_put(g, s, strlen(s));
}

void out_fmt(struct cg *g, const char *fmt, ...)
{
    char text[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof text) {
        g->write_failed = 1;
        return;
    }
    out_put(g, text, (size_t)n);
}

void out_section(struct cg *g, int section)
{
    static const char *const names[] = { "\t.text\n", "\t.data\n", "\t.section\t.rodata\n",
                                         "\t.bss\n" };

    if (g->section == section)
        return;
    g->section = section;
    out_str(g, names[section]);
}

/* The lines that start a symbol's definition (after its section): .globl for external
 * linkage, .type, and the label. */
void out_symbol_head(struct cg *g, const struct ir_sym *sym, int global, int is_func)
{
    if (global)
        out_fmt(g, "\t.globl\t%s\n", sym->name);
    if (sym->name[0] != '.' || sym->name[1] != 'L')
        out_fmt(g, "\t.type\t%s, %s\n", sym->name, is_func ? "@function" : "@object");
    out_fmt(g, "%s:\n", sym->name);
}

static void bytes(struct cg *g, const unsigned char *b, uint64_t n)
{
    uint64_t i;

    for (i = 0; i < n; i++) {
        char num[8];

        if (i % 16 == 0)
            out_str(g, "\t.byte\t");
        (void)snprintf(num, sizeof num, "%u", (unsigned)b[i]);
        out_str(g, num);
        out_str(g, i % 16 == 15 || i + 1 == n ? "\n" : ",");
    }
}

/* A data object: section, alignment, symbol, size, contents. */
void out_data(struct cg *g, const struct ir_data *d)
{
    const struct ir_item *it;

    out_section(g, d->section);
    if (d->align > 1)
        out_fmt(g, "\t.balign\t%llu\n", (unsigned long long)d->align);
    out_symbol_head(g, d->sym, d->global, 0);
    if (d->sym->name[0] != '.' || d->sym->name[1] != 'L')
        out_fmt(g, "\t.size\t%s, %llu\n", d->sym->name, (unsigned long long)d->size);
    if (d->section == SEC_BSS || d->items == NULL) {
        if (d->size != 0)
            out_fmt(g, "\t.zero\t%llu\n", (unsigned long long)d->size);
        return;
    }
    for (it = d->items; it != NULL && !g->write_failed; it = it->next) {
        switch (it->kind) {
        case DI_BYTES:
            bytes(g, it->bytes, it->size);
            break;
        case DI_ZERO:
            out_fmt(g, "\t.zero\t%llu\n", (unsigned long long)it->size);
            break;
        default:
            if (it->addend == 0)
                out_fmt(g, "\t.quad\t%s\n", it->sym->name);
            else
                out_fmt(g, "\t.quad\t%s%+lld\n", it->sym->name, (long long)it->addend);
            break;
        }
    }
}
