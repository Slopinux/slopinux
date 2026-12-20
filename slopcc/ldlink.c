/*
 * ld_link(): one whole link (ld.h). Inputs are added in command-line order (archives
 * by the archive rule of ldinput.c), then undefined symbols are reported, the entry
 * point is found, the layout is computed, and the output and the map are built in
 * memory. Nothing is written to a file here; the caller writes the results only after
 * a link without errors.
 */

#include <string.h>

#include "elf.h"
#include "ld.h"

/* The entry point: the symbol _start, which must be defined in a section that goes
   into .text, at an address inside the executable segment. */
#define LD_ENTRY "_start"

static int prepare_wraps(struct ld *ld)
{
    size_t i, j;

    if (ld->opt->nwrap > LD_MAX_WRAPS) {
        tool_error(ld->t, "more than %u --wrap options", LD_MAX_WRAPS);
        return 0;
    }
    ld->wrap_name = tool_array(ld->t, ld->opt->nwrap == 0 ? 1 : ld->opt->nwrap,
                               sizeof *ld->wrap_name);
    if (ld->wrap_name == NULL)
        return 0;
    for (i = 0; i < ld->opt->nwrap; i++) {
        const char *w = ld->opt->wrap[i];
        size_t n = strlen(w);
        char *p;

        if (n == 0) {
            tool_error(ld->t, "--wrap needs a symbol name");
            return 0;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(ld->opt->wrap[j], w) == 0) {
                tool_error(ld->t, "--wrap=%s given twice", w);
                return 0;
            }
        }
        p = tool_alloc(ld->t, n + 8);
        if (p == NULL)
            return 0;
        memcpy(p, "__wrap_", 7);
        memcpy(p + 7, w, n + 1);
        ld->wrap_name[i] = p;
    }
    return 1;
}

static int find_entry(struct ld *ld)
{
    struct ld_sym *g = ld_lookup(ld, LD_ENTRY, 0);
    const struct ld_outsec *text = &ld->out[OUT_TEXT];
    const struct eobj_sym *s;

    if (g == NULL || g->state == GS_UNDEF) {
        tool_error(ld->t, "the entry point %s is not defined", LD_ENTRY);
        return 0;
    }
    s = g->state == GS_DEFINED ? &g->def->e.sym[g->def_index] : NULL;
    if (s == NULL || s->shndx == SHN_ABS || g->def->sec[s->shndx].out != OUT_TEXT) {
        tool_error(ld->t, "the entry point %s is not in .text", LD_ENTRY);
        return 0;
    }
    /* A label at the end of its section may be the end of the segment too. The segment is
       .text, which is not empty and all in the file: p_filesz and p_memsz are its size. */
    if (g->addr < text->addr || g->addr - text->addr >= text->size) {
        tool_error(ld->t, "the entry point %s at address 0x%llx is outside the executable "
                   "segment (0x%llx to 0x%llx)", LD_ENTRY, (unsigned long long)g->addr,
                   (unsigned long long)text->addr,
                   (unsigned long long)(text->addr + text->size - 1));
        return 0;
    }
    ld->entry = g->addr;
    return 1;
}

int ld_link(struct tool *t, const struct ld_options *opt, struct buf *image, struct buf *map)
{
    struct ld *ld;
    size_t i;

    if (opt->ninputs == 0) {
        tool_error(t, "no input files");
        return 0;
    }
    if (opt->ninputs > LD_MAX_INPUTS) {
        tool_error(t, "more than %u input files", LD_MAX_INPUTS);
        return 0;
    }
    ld = tool_zalloc(t, sizeof *ld);
    if (ld == NULL)
        return 0;
    ld->t = t;
    ld->opt = opt;
    if (!prepare_wraps(ld))
        return 0;
    for (i = 0; i < opt->ninputs && !t->fatal; i++)
        (void)ld_add_file(ld, i);
    if (t->errors != 0)
        return 0;
    if (!ld_check_undefined(ld) || !ld_check_tls(ld) || !ld_layout(ld) || !find_entry(ld) ||
        !ld_write(ld, image))
        return 0;
    if (opt->want_map) {
        ld_write_map(ld, map);
        if (map->failed)
            return 0;
    }
    return t->errors == 0;
}
