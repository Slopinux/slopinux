/*
 * slopld's global symbol table and symbol resolution (ld.h).
 *
 * Rules (the gABI's "Symbol Table" section; docs/slopcc/README.md §12):
 *   - a strong definition beats a weak one and a common symbol; two strong definitions
 *     are an error;
 *   - a common symbol beats a weak definition; two common symbols of one name are one
 *     object with the larger size and the larger alignment;
 *   - between weak definitions the first one wins;
 *   - a reference that stays undefined is an error, also a weak one (the ELF audit
 *     allows no undefined symbol in a binary);
 *   - a symbol is thread-local (STT_TLS) in every object that names it or in none;
 *   - an undefined _GLOBAL_OFFSET_TABLE_ is no reference: GNU as adds one to every object
 *     with a thread-local relocation, though nothing uses it. There is no such table; a
 *     relocation against the symbol is an error (ldreloc.c);
 *   - --wrap=S: an undefined reference to S resolves to __wrap_S, one to __real_S
 *     resolves to S; definitions are not renamed.
 */

#include <string.h>

#include "elf.h"
#include "ld.h"

static size_t hash_name(const char *s)
{
    uint32_t h = 2166136261u;

    while (*s != '\0') {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h & (LD_HASH_SIZE - 1u);
}

struct ld_sym *ld_lookup(struct ld *ld, const char *name, int create)
{
    size_t h = hash_name(name);
    struct ld_sym *g;

    for (g = ld->hash[h]; g != NULL; g = g->hnext) {
        if (strcmp(g->name, name) == 0)
            return g;
    }
    if (!create)
        return NULL;
    g = tool_zalloc(ld->t, sizeof *g);
    if (g == NULL)
        return NULL;
    if (ld->nsyms == ld->symcap) {
        size_t cap = ld->symcap == 0 ? 1024 : ld->symcap * 2;
        struct ld_sym **p = tool_array(ld->t, cap, sizeof *p);

        if (p == NULL)
            return NULL;
        if (ld->nsyms != 0)
            memcpy(p, ld->syms, ld->nsyms * sizeof *p);
        ld->syms = p;
        ld->symcap = cap;
    }
    g->name = name;
    g->state = GS_UNDEF;
    g->order = ld->nsyms;
    g->hnext = ld->hash[h];
    ld->hash[h] = g;
    ld->syms[ld->nsyms++] = g;
    return g;
}

const char *ld_wrapped(struct ld *ld, const char *name)
{
    size_t i;
    const char *fallback = name;

    for (i = 0; i < ld->opt->nwrap; i++) {
        const char *w = ld->opt->wrap[i];

        if (strcmp(name, w) == 0)
            return ld->wrap_name[i];
        if (strncmp(name, "__real_", 7) == 0 && strcmp(name + 7, w) == 0)
            fallback = w; /* A later exact --wrap=__real_NAME takes precedence. */
    }
    return fallback;
}

static void set_def(struct ld_sym *g, struct ld_obj *o, size_t i, unsigned char state,
                    int weak)
{
    g->state = state;
    g->def = o;
    g->def_index = i;
    g->weak_def = (unsigned char)weak;
}

static int define(struct ld *ld, struct ld_obj *o, size_t i, struct ld_sym *g)
{
    const struct eobj_sym *s = &o->e.sym[i];
    int weak = s->bind == STB_WEAK;

    if (s->shndx == SHN_COMMON) {
        switch (g->state) {
        case GS_UNDEF:
            set_def(g, o, i, GS_COMMON, 0);
            g->common_size = s->size;
            g->common_align = s->value;
            break;
        case GS_COMMON:
            if (s->size > g->common_size)
                g->common_size = s->size;
            if (s->value > g->common_align)
                g->common_align = s->value;
            break;
        default:
            if (g->weak_def) {
                set_def(g, o, i, GS_COMMON, 0);
                g->common_size = s->size;
                g->common_align = s->value;
            }
            break;
        }
        return 1;
    }
    switch (g->state) {
    case GS_UNDEF:
        set_def(g, o, i, GS_DEFINED, weak);
        break;
    case GS_COMMON:
        if (!weak)
            set_def(g, o, i, GS_DEFINED, 0);
        break;
    default:
        if (g->weak_def && !weak) {
            set_def(g, o, i, GS_DEFINED, 0);
        } else if (!g->weak_def && !weak) {
            tool_error(ld->t, "multiple definition of %s: in %s and in %s", g->name,
                       ld_where(g->def), ld_where(o));
            return 0;
        }
        break;
    }
    return 1;
}

int ld_add_symbols(struct ld *ld, struct ld_obj *o)
{
    size_t i;

    ld->undefs_grown = 0;
    for (i = o->e.first_global; i < o->e.nsym; i++) {
        const struct eobj_sym *s = &o->e.sym[i];
        struct ld_sym *g;

        if (s->shndx == SHN_UNDEF && strcmp(s->name, "_GLOBAL_OFFSET_TABLE_") == 0) {
            o->gsym[i] = NULL;
            continue;
        }
        if (s->shndx == SHN_UNDEF) {
            const char *name = ld_wrapped(ld, s->name);

            /*
             * GNU ld starts another archive pass only when linking a member appends
             * to its undefs list (elf_link_add_archive_symbols compares undefs_tail
             * with the link actions of _bfd_generic_link_add_one_symbol): a strong
             * undefined reference appends a new name or upgrades a weak undefined
             * one, while a common definition appends only a name new to the table.
             * Weak undefined references append nothing, and a common symbol that
             * replaces an existing undefined or weak undefined name is not appended
             * again.
             */
            g = ld_lookup(ld, name, 0);
            if (s->bind == STB_GLOBAL &&
                (g == NULL || (g->state == GS_UNDEF && !g->strong_ref)))
                ld->undefs_grown = 1;
            if (g == NULL)
                g = ld_lookup(ld, name, 1);
            if (g == NULL)
                return 0;
            if (g->state == GS_UNDEF && g->ref == NULL)
                g->ref = o;
            if (s->bind == STB_GLOBAL)
                g->strong_ref = 1;
        } else {
            g = ld_lookup(ld, s->name, 0);
            if (s->shndx == SHN_COMMON && g == NULL)
                ld->undefs_grown = 1;
            if (g == NULL)
                g = ld_lookup(ld, s->name, 1);
            if (g == NULL || !define(ld, o, i, g))
                return 0;
        }
        if (s->vis == STV_HIDDEN || s->vis == STV_INTERNAL)
            g->hidden = 1;
        o->gsym[i] = g;
    }
    return 1;
}

int ld_check_undefined(struct ld *ld)
{
    size_t i;
    int ok = 1;

    for (i = 0; i < ld->nsyms && !ld->t->fatal; i++) {
        struct ld_sym *g = ld->syms[i];

        if (g->state != GS_UNDEF)
            continue;
        ok = 0;
        if (g->strong_ref)
            tool_error(ld->t, "%s: undefined symbol %s", ld_where(g->ref), g->name);
        else
            tool_error(ld->t, "%s: undefined weak symbol %s (an undefined symbol in the "
                       "output is not supported)", ld_where(g->ref), g->name);
    }
    return ok;
}

int ld_check_tls(struct ld *ld)
{
    size_t i, j;
    int ok = 1;

    for (i = 0; i < ld->nobj; i++) {
        struct ld_obj *o = ld->obj[i];

        for (j = o->e.first_global; j < o->e.nsym && !ld->t->fatal; j++) {
            const struct ld_sym *g = o->gsym[j];
            int here = o->e.sym[j].type == STT_TLS;

            if (g == NULL || here == (g->def->e.sym[g->def_index].type == STT_TLS))
                continue;
            ok = 0;
            tool_error(ld->t, "%s: symbol %s is %sthread-local here, but it is %sin %s, "
                       "which defines it", ld_where(o), g->name, here ? "" : "not ",
                       here ? "not " : "", ld_where(g->def));
        }
    }
    return ok;
}

int ld_symbol_value(struct ld *ld, struct ld_obj *o, size_t i, uint64_t *value)
{
    const struct eobj_sym *s = &o->e.sym[i];

    if (i >= o->e.first_global) {
        *value = o->gsym[i]->addr;
        return 1;
    }
    if (s->shndx == SHN_ABS) {
        *value = s->value;
        return 1;
    }
    if (o->sec[s->shndx].kind != SK_ALLOC) {
        tool_error(ld->t, "%s: symbol %s refers to section %s, which slopld does not keep",
                   ld_where(o), s->name[0] != '\0' ? s->name : eobj_secname(&o->e, s->shndx),
                   eobj_secname(&o->e, s->shndx));
        return 0;
    }
    *value = o->sec[s->shndx].addr + s->value;
    return 1;
}
