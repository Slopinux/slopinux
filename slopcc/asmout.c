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

/*
 * Makes room for n more bytes in b. cc_codegen() makes room for the longest line
 * before the writing pass (from the longest symbol name, which is the only text of
 * unbounded length in a line), so that pass never needs more memory; this is the
 * fallback, and it fails only with a reported memory limit.
 */
int out_room(struct cg *g, struct cc_buf *b, size_t n)
{
    size_t cap;
    char *data;

    if (n <= b->cap - b->len)
        return 0;
    cap = b->cap < 256 ? 256 : b->cap;
    while (cap - b->len < n) {
        if (cap > (size_t)-1 / 2) {
            pp_fatal_here(g->pp, "output too large");
            return -1;
        }
        cap *= 2;
    }
    data = pp_alloc(g->pp, cap);
    if (data == NULL)
        return -1;
    if (b->len != 0)
        memcpy(data, b->data, b->len);
    b->data = data;
    b->cap = cap;
    return 0;
}

/*
 * Before the writing pass: room in the output buffer for a full chunk plus the longest
 * line, and in the scratch buffer for the longest memory operand; both depend only on
 * the longest symbol name, which pass 1 found. A memory limit is reported here, before
 * anything is written.
 */
int out_prepare(struct cg *g)
{
    if (g->max_name > (size_t)-1 / 4)
        return -1;
    if (out_room(g, g->out, OUT_CHUNK + g->max_name + 4096) < 0 ||
        out_room(g, &g->scratch, g->max_name + 64) < 0)
        return -1;
    return 0;
}

/* A formatted line of any length: short ones through a stack buffer, longer ones
 * formatted again directly into the output buffer. Nothing is cut. */
void out_vfmt(struct cg *g, const char *fmt, va_list ap)
{
    char text[512];
    va_list again;
    int n;

    if (g->write_failed)
        return;
    va_copy(again, ap);
    n = vsnprintf(text, sizeof text, fmt, ap);
    if (n < 0) {
        pp_fatal_here(g->pp, "internal error: output format");
        g->write_failed = 1;
    } else if ((size_t)n < sizeof text) {
        out_put(g, text, (size_t)n);
    } else if (out_room(g, g->out, (size_t)n + 1) < 0) {
        g->write_failed = 1;
    } else {
        (void)vsnprintf(g->out->data + g->out->len, (size_t)n + 1, fmt, again);
        g->out->len += (size_t)n;
        if (g->out->len >= OUT_CHUNK)
            out_drain(g);
    }
    va_end(again);
}

void out_fmt(struct cg *g, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    out_vfmt(g, fmt, ap);
    va_end(ap);
}

void out_section(struct cg *g, int section)
{
    static const char *const names[] = {
        "\t.text\n", "\t.data\n", "\t.section\t.rodata\n", "\t.bss\n",
        "\t.section\t.tdata,\"awT\",@progbits\n", "\t.section\t.tbss,\"awT\",@nobits\n"
    };

    if (g->section == section)
        return;
    g->section = section;
    out_str(g, names[section]);
}

/* The lines that start a symbol's definition (after its section): .globl for external
 * linkage, .type, and the label. A thread-local object is @object too, as GCC writes it:
 * the assembler makes every symbol of a section with the flag T an STT_TLS one. */
void out_symbol_head(struct cg *g, const struct ir_sym *sym, int global, int is_func)
{
    if (global)
        out_fmt(g, "\t.globl\t%s\n", sym->name);
    if (sym->name[0] != '.' || sym->name[1] != 'L')
        out_fmt(g, "\t.type\t%s, %s\n", sym->name, is_func ? "@function" : "@object");
    out_fmt(g, "%s:\n", sym->name);
}

/* The text of an __asm__ outside a function, as written (no % is special in GCC's
 * "Basic Asm"), on lines of its own. It starts in .text and may leave another
 * section behind: the next item names its section again. GCC does neither at -O0 and
 * collects the texts at the top of the file at -O1 and -O2 (D-144 choice 23). */
void out_file_asm(struct cg *g, const struct strlit *s)
{
    size_t k;

    if (s->count == 0)
        return;
    out_section(g, SEC_TEXT);
    for (k = 0; k < s->count; k++) {
        char c = (char)s->units[k];

        out_put(g, &c, 1);
    }
    if (s->units[s->count - 1] != '\n')
        out_put(g, "\n", 1);
    g->section = -1;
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
    if (d->items == NULL) {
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
