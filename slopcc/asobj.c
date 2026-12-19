/*
 * slopas: the ELF64 relocatable object (System V gABI, x86-64 psABI).
 *
 * Section headers: the null section, then every section in the order it was created
 * (.text, .data and .bss first), each followed by its .rela section if it has
 * relocations, then .note.gnu.property, .symtab, .strtab and .shstrtab -- the order
 * GNU as uses. File layout: the contents of the sections in header order (each
 * aligned to its alignment), .symtab, .strtab, the .rela sections, .shstrtab and the
 * section header table, as GNU as places them.
 *
 * Symbol table: the null symbol, the FILE symbol of .file, then the local symbols in
 * creation order (a section symbol only if a relocation uses it; .L and numeric
 * labels only if a relocation names them, after the other locals), then the global,
 * weak, common and undefined symbols in creation order.
 *
 * String tables: each distinct name once, in order of first use. GNU as also lets a
 * name that ends another name point into it; the differential test ignores string
 * table layout (README §11 "Comparison").
 *
 * .note.gnu.property: GNU as on the build hosts (Arch Linux binutils) writes the x86
 * ISA level and the features used; slopas writes the same: ISA_1_USED is the
 * baseline when the input has an instruction (else 0), FEATURE_2_USED is x86, plus
 * X87 after fcomi, fucomi or fcmov (the x87 instructions GNU as counts), plus XMM after
 * any SSE instruction, whatever its operands (the table rows with an x or xm operand
 * class, or marked XMM; checked against GNU as for every row, README §11).
 */

#include <string.h>

#include "as.h"
#include "aself.h"

struct strtab {
    const char **names; /* in order of addition */
    uint32_t *offs;
    size_t n, cap;
    uint64_t size;
};

static int st_add(struct as *as, struct strtab *t, const char *name)
{
    if (t->n == t->cap) {
        size_t cap = t->cap ? t->cap * 2u : 64u;
        const char **nn = as_alloc(as, cap * sizeof *nn);
        uint32_t *no = as_alloc(as, cap * sizeof *no);

        if (nn == NULL || no == NULL)
            return -1;
        if (t->n) {
            memcpy(nn, t->names, t->n * sizeof *nn);
            memcpy(no, t->offs, t->n * sizeof *no);
        }
        t->names = nn;
        t->offs = no;
        t->cap = cap;
    }
    t->names[t->n++] = name;
    return 0;
}

static size_t name_hash(const char *s)
{
    size_t h = 2166136261u;

    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

/* Lays the table out: each distinct name once, in order of first addition. */
static int st_finish(struct as *as, struct strtab *t)
{
    size_t i, hsize = 16;
    size_t *head, *next;

    while (hsize < 2u * t->n + 2u)
        hsize *= 2u;
    head = as_alloc(as, hsize * sizeof *head);
    next = as_alloc(as, (t->n + 1u) * sizeof *next);
    if (head == NULL || next == NULL)
        return -1;
    for (i = 0; i < hsize; i++)
        head[i] = (size_t)-1;
    t->size = 1; /* the empty name at offset 0 */
    for (i = 0; i < t->n; i++) {
        const char *s = t->names[i];
        size_t h, j, len = strlen(s);

        t->offs[i] = 0;
        if (len == 0)
            continue;
        h = name_hash(s) & (hsize - 1u);
        for (j = head[h]; j != (size_t)-1; j = next[j]) {
            if (strcmp(t->names[j], s) == 0)
                break;
        }
        if (j != (size_t)-1) {
            t->offs[i] = t->offs[j];
            continue;
        }
        t->offs[i] = (uint32_t)t->size;
        t->size += len + 1u;
        next[i] = head[h];
        head[h] = i;
        if (t->size > 0xffffffffu) {
            as_error_at(as, as->line, "string table too large");
            return -1;
        }
    }
    return 0;
}

static void st_write(const struct strtab *t, unsigned char *out)
{
    size_t i;

    out[0] = 0;
    for (i = 0; i < t->n; i++) {
        size_t len = strlen(t->names[i]);

        if (len)
            memcpy(out + t->offs[i], t->names[i], len + 1u);
    }
}

struct esym {
    struct as_sym *sym; /* NULL: the FILE symbol */
    uint32_t name;
    unsigned char info, other;
    uint16_t shndx;
    uint64_t value, size;
};

static int sym_value(struct as *as, struct as_sym *s, struct esym *e)
{
    struct as_value r;

    if (s->kind == SK_EQU) {
        if (as_resolve_sym(as, s, &r, s->line) < 0)
            return -1;
        if (r.add == NULL) {
            e->shndx = SHN_ABS;
            e->value = (uint64_t)r.c;
            return 0;
        }
        if (r.add->kind != SK_LABEL) {
            as_error_at(as, s->line, "symbol %s is equated to a symbol that is not a label "
                        "(not supported)", s->name);
            return -1;
        }
        e->shndx = (uint16_t)as_sec(as, r.add->pos.sec)->index;
        e->value = as_pos_addr(as, &r.add->pos) + (uint64_t)r.c;
        return 0;
    }
    switch (s->kind) {
    case SK_LABEL:
        e->shndx = (uint16_t)as_sec(as, s->pos.sec)->index;
        e->value = as_pos_addr(as, &s->pos);
        break;
    case SK_ABS:
        e->shndx = SHN_ABS;
        e->value = (uint64_t)s->absval;
        break;
    case SK_COMMON:
        e->shndx = SHN_COMMON;
        e->value = s->calign;
        e->size = s->csize;
        break;
    default:
        e->shndx = SHN_UNDEF;
        e->value = 0;
        break;
    }
    return 0;
}

static int sym_size(struct as *as, struct as_sym *s, uint64_t *out)
{
    struct as_value a, b;
    const struct as_value *v = &s->size;

    if (v->add == NULL && v->sub == NULL) {
        *out = (uint64_t)v->c;
        return 0;
    }
    if (v->add == NULL || v->sub == NULL || as_resolve_sym(as, v->add, &a, s->size_line) < 0 ||
        as_resolve_sym(as, v->sub, &b, s->size_line) < 0 || a.add == NULL || b.add == NULL ||
        a.add->kind != SK_LABEL || b.add->kind != SK_LABEL || a.add->pos.sec != b.add->pos.sec) {
        as_error_at(as, s->size_line, "size of %s must be a constant or a difference of "
                    "labels in one section", s->name);
        return -1;
    }
    *out = as_pos_addr(as, &a.add->pos) + (uint64_t)a.c - as_pos_addr(as, &b.add->pos) -
           (uint64_t)b.c + (uint64_t)v->c;
    return 0;
}

/* A symbol set to another one (.set, =) takes that one's type and size unless it has
 * its own, as GNU as does; `depth` bounds the chain (as_resolve_sym checked it). */
static struct as_sym *attr_source(struct as_sym *s, int want_size)
{
    int depth = 0;

    while (s->kind == SK_EQU && s->equ.add != NULL && depth++ < AS_MAX_EQU_DEPTH &&
           (want_size ? !s->has_size : s->type == 0xff))
        s = s->equ.add;
    return s;
}

/* Thread-local: a label in a SHF_TLS section (GNU as gives it STT_TLS whatever .type says;
 * .set symbols take it from their label), or an undefined symbol used with a TLS operator. */
static int is_tls(struct as *as, struct as_sym *s)
{
    struct as_value r;

    if (s->tls)
        return 1;
    return as_resolve_sym(as, s, &r, s->line) == 0 && r.add != NULL && r.add->kind == SK_LABEL &&
           (as_sec(as, r.add->pos.sec)->flags & SHF_TLS) != 0;
}

/* Builds the symbol list; returns the number of local entries (with the null one). */
static int symbols(struct as *as, struct esym **out, size_t *count, size_t *nlocal)
{
    size_t n = as->syms.count, i, k = 0, pass;
    struct as_sym **kept;
    struct esym *es = as_zalloc(as, (n + 2u) * sizeof *es);

    if (es == NULL)
        return -1;
    k = 1; /* null symbol */
    if (as->file_name != NULL) {
        es[k].sym = NULL;
        es[k].info = (unsigned char)(STB_LOCAL << 4 | STT_FILE);
        es[k].shndx = SHN_ABS;
        k++;
    }
    /* kept temporary labels, in the order they were kept */
    kept = as_zalloc(as, ((size_t)as->nkept + 1u) * sizeof *kept);
    if (kept == NULL)
        return -1;
    for (i = 0; i < n; i++) {
        struct as_sym *s = *(struct as_sym **)as_vec_at(&as->syms, i);

        if (s->kept && !s->is_section && s->kept_order <= as->nkept)
            kept[s->kept_order] = s;
    }
    /* pass 0: locals; pass 1: kept temporary labels; pass 2: globals */
    for (pass = 0; pass < 3; pass++) {
        size_t count = pass == 1 ? (size_t)as->nkept + 1u : n;

        for (i = 0; i < count; i++) {
            struct as_sym *s = pass == 1 ? kept[i] : *(struct as_sym **)as_vec_at(&as->syms, i);
            int global, which;
            unsigned bind, type;

            if (s == NULL)
                continue;
            if (s->is_section) {
                if (!s->kept || pass != 0)
                    continue;
                es[k].sym = s;
                es[k].info = (unsigned char)(STB_LOCAL << 4 | STT_SECTION);
                es[k].shndx = (uint16_t)as_sec(as, s->secidx)->index;
                s->elf_index = (uint32_t)k;
                k++;
                continue;
            }
            if (s->name[0] == '\0')
                continue;
            /* an undefined .weak symbol that nothing refers to is not written (GNU as);
               an undefined .globl one is */
            if (s->kind == SK_UNDEF && s->bind == BIND_WEAK && !s->referenced)
                continue;
            global = s->bind == BIND_GLOBAL || s->bind == BIND_WEAK ||
                     (s->bind == BIND_NONE && (s->kind == SK_UNDEF || s->kind == SK_COMMON));
            if (s->temp && !global && !s->kept)
                continue;
            which = global ? 2 : s->temp ? 1 : 0;
            if (which != (int)pass)
                continue;
            if (s->kind == SK_UNDEF && s->bind == BIND_LOCAL) {
                as_error_at(as, s->line, "symbol %s is declared .local but not defined",
                            s->name);
                return -1;
            }
            if (s->kind == SK_UNDEF && s->has_size) {
                as_error_at(as, s->size_line, "symbol %s has a .size but is not defined",
                            s->name);
                return -1;
            }
            bind = s->bind == BIND_WEAK ? STB_WEAK : global ? STB_GLOBAL : STB_LOCAL;
            type = attr_source(s, 0)->type;
            if (type == 0xff)
                type = s->kind == SK_COMMON ? STT_OBJECT : STT_NOTYPE;
            if (is_tls(as, s))
                type = STT_TLS;
            es[k].sym = s;
            es[k].info = (unsigned char)(bind << 4 | type);
            es[k].other = s->vis;
            if (sym_value(as, s, &es[k]) < 0)
                return -1;
            if (attr_source(s, 1)->has_size && sym_size(as, attr_source(s, 1), &es[k].size) < 0)
                return -1;
            s->elf_index = (uint32_t)k;
            k++;
        }
        if (pass == 1)
            *nlocal = k;
    }
    *out = es;
    *count = k;
    return 0;
}

struct shdr {
    uint32_t name, type, link, info;
    uint64_t flags, offset, size, align, entsize;
    const unsigned char *data;
    size_t sidx; /* the name's entry in the .shstrtab table */
};

/* Gives section `idx` its file offset (a slot past `nsh` is not written). */
static void place(struct shdr *sh, size_t idx, size_t nsh, uint64_t *off)
{
    uint64_t a = sh[idx].align ? sh[idx].align : 1u;

    if (idx >= nsh)
        return;
    *off = (*off + a - 1u) & ~(a - 1u);
    sh[idx].offset = *off;
    if (sh[idx].type != SHT_NOBITS)
        *off += sh[idx].size;
}

int as_write_object(struct as *as, unsigned char **outp, size_t *outlen)
{
    struct esym *es;
    size_t nsym = 0, nlocal = 0, i, nsec = as->secs.count, nsh = 0, ish;
    struct shdr *sh;
    struct strtab shstr, str;
    uint32_t symtab_idx, strtab_idx, shstrtab_idx, note_idx;
    uint64_t off;
    unsigned char *out, *note, *symdata, *strdata, *shstrdata;
    char **relnames;

    memset(&shstr, 0, sizeof shstr);
    memset(&str, 0, sizeof str);
    /* section indices */
    ish = 1;
    for (i = 0; i < nsec; i++) {
        struct as_sec *sec = as_sec(as, (uint32_t)i);

        sec->index = (uint32_t)ish++;
        sec->relindex = sec->relocs.count ? (uint32_t)ish++ : 0;
    }
    note_idx = (uint32_t)ish++;
    if (ish >= 0xff00u - 3u) {
        as_error_at(as, as->line, "too many sections for ELF");
        return -1;
    }
    if (symbols(as, &es, &nsym, &nlocal) < 0)
        return -1;
    /* GNU as writes no .symtab and .strtab when there is no symbol; they then use a
     * slot after the last header, which is not written. */
    if (nsym > 1) {
        symtab_idx = (uint32_t)ish++;
        strtab_idx = (uint32_t)ish++;
        shstrtab_idx = (uint32_t)ish++;
        nsh = ish;
    } else {
        shstrtab_idx = (uint32_t)ish++;
        nsh = ish;
        symtab_idx = strtab_idx = (uint32_t)nsh;
    }
    sh = as_zalloc(as, (nsh + 1u) * sizeof *sh);
    relnames = as_zalloc(as, (nsec + 1u) * sizeof *relnames);
    note = as_zalloc(as, 48);
    if (sh == NULL || relnames == NULL || note == NULL)
        return -1;
    /* the GNU property note */
    elf_wr32(note, 4);
    elf_wr32(note + 4, 32);
    elf_wr32(note + 8, NT_GNU_PROPERTY_TYPE_0);
    memcpy(note + 12, "GNU", 4);
    elf_wr32(note + 16, GNU_PROPERTY_X86_ISA_1_USED);
    elf_wr32(note + 20, 4);
    elf_wr32(note + 24, as->insn_count ? GNU_PROPERTY_X86_ISA_1_BASELINE : 0);
    elf_wr32(note + 32, GNU_PROPERTY_X86_FEATURE_2_USED);
    elf_wr32(note + 36, 4);
    elf_wr32(note + 40, GNU_PROPERTY_X86_FEATURE_2_X86 |
                    (as->used_x87 ? GNU_PROPERTY_X86_FEATURE_2_X87 : 0) |
                    (as->used_xmm ? GNU_PROPERTY_X86_FEATURE_2_XMM : 0));
    /* section name strings: .symtab .strtab .shstrtab first, as GNU as */
    if (st_add(as, &shstr, ".symtab") < 0 || st_add(as, &shstr, ".strtab") < 0 ||
        st_add(as, &shstr, ".shstrtab") < 0)
        return -1;
    for (i = 0; i < nsec; i++) {
        struct as_sec *sec = as_sec(as, (uint32_t)i);
        struct shdr *h = &sh[sec->index];

        h->type = sec->type;
        h->flags = sec->flags;
        h->size = sec->size;
        h->align = sec->align;
        h->entsize = sec->entsize;
        h->data = as->out[i];
        h->sidx = shstr.n;
        if (st_add(as, &shstr, sec->name) < 0)
            return -1;
        if (sec->relindex) {
            struct shdr *r = &sh[sec->relindex];
            size_t nl = strlen(sec->name);

            relnames[i] = as_alloc(as, nl + 6u);
            if (relnames[i] == NULL)
                return -1;
            memcpy(relnames[i], ".rela", 5);
            memcpy(relnames[i] + 5, sec->name, nl + 1u);
            r->type = SHT_RELA;
            r->flags = SHF_INFO_LINK;
            r->size = (uint64_t)sec->relocs.count * ELF_RELA_SIZE;
            r->link = symtab_idx;
            r->info = sec->index;
            r->align = 8;
            r->entsize = ELF_RELA_SIZE;
            r->sidx = shstr.n;
            if (st_add(as, &shstr, relnames[i]) < 0)
                return -1;
        }
    }
    sh[note_idx].type = SHT_NOTE;
    sh[note_idx].flags = SHF_ALLOC;
    sh[note_idx].size = 48;
    sh[note_idx].align = 8;
    sh[note_idx].data = note;
    sh[note_idx].sidx = shstr.n;
    if (st_add(as, &shstr, ".note.gnu.property") < 0)
        return -1;
    sh[symtab_idx].sidx = 0;
    sh[symtab_idx].type = SHT_SYMTAB;
    sh[symtab_idx].size = (uint64_t)nsym * ELF_SYM_SIZE;
    sh[symtab_idx].link = strtab_idx;
    sh[symtab_idx].info = (uint32_t)nlocal;
    sh[symtab_idx].align = 8;
    sh[symtab_idx].entsize = ELF_SYM_SIZE;
    sh[strtab_idx].sidx = 1;
    sh[strtab_idx].type = SHT_STRTAB;
    sh[strtab_idx].align = 1;
    sh[shstrtab_idx].sidx = 2;
    sh[shstrtab_idx].type = SHT_STRTAB;
    sh[shstrtab_idx].align = 1;
    /* symbol names */
    for (i = 1; i < nsym; i++) {
        const char *name = es[i].sym == NULL ? as->file_name :
                           es[i].sym->is_section ? "" : es[i].sym->name;

        if (st_add(as, &str, name) < 0)
            return -1;
    }
    if (st_finish(as, &str) < 0 || st_finish(as, &shstr) < 0)
        return -1;
    for (i = 1; i < nsym; i++)
        es[i].name = str.offs[i - 1];
    sh[strtab_idx].size = str.size;
    sh[shstrtab_idx].size = shstr.size;
    /* names of the section headers */
    for (ish = 1; ish < nsh; ish++)
        sh[ish].name = shstr.offs[sh[ish].sidx];
    /* layout */
    off = ELF_EHDR_SIZE;
    for (ish = 1; ish < nsh; ish++) {
        if (sh[ish].type == SHT_RELA || ish == symtab_idx || ish == strtab_idx ||
            ish == shstrtab_idx)
            continue;
        place(sh, ish, nsh, &off);
    }
    place(sh, symtab_idx, nsh, &off);
    place(sh, strtab_idx, nsh, &off);
    for (ish = 1; ish < nsh; ish++) {
        if (sh[ish].type == SHT_RELA)
            place(sh, ish, nsh, &off);
    }
    place(sh, shstrtab_idx, nsh, &off);
    off = (off + 7u) & ~(uint64_t)7u;
    *outlen = (size_t)(off + nsh * ELF_SHDR_SIZE);
    out = as_zalloc(as, *outlen);
    symdata = as_zalloc(as, (size_t)sh[symtab_idx].size + 1u);
    strdata = as_zalloc(as, (size_t)str.size + 1u);
    shstrdata = as_zalloc(as, (size_t)shstr.size + 1u);
    if (out == NULL || symdata == NULL || strdata == NULL || shstrdata == NULL)
        return -1;
    st_write(&str, strdata);
    st_write(&shstr, shstrdata);
    if (as->file_name != NULL)
        es[1].name = str.offs[0];
    for (i = 0; i < nsym; i++) {
        unsigned char *p = symdata + i * ELF_SYM_SIZE;

        elf_wr32(p + ST_NAME, es[i].name);
        p[ST_INFO] = es[i].info;
        p[ST_OTHER] = es[i].other;
        elf_wr16(p + ST_SHNDX, es[i].shndx);
        elf_wr64(p + ST_VALUE, es[i].value);
        elf_wr64(p + ST_SIZE, es[i].size);
    }
    sh[symtab_idx].data = symdata;
    sh[strtab_idx].data = strdata;
    sh[shstrtab_idx].data = shstrdata;
    /* relocations */
    for (i = 0; i < nsec; i++) {
        struct as_sec *sec = as_sec(as, (uint32_t)i);
        unsigned char *rd;
        size_t r;

        if (!sec->relindex)
            continue;
        rd = as_alloc(as, (size_t)sh[sec->relindex].size);
        if (rd == NULL)
            return -1;
        for (r = 0; r < sec->relocs.count; r++) {
            struct as_reloc *rel = as_vec_at(&sec->relocs, r);

            unsigned char *q = rd + r * ELF_RELA_SIZE;

            if (rel->sym->elf_index == 0) {
                as_error_at(as, as->line, "internal error: relocation in %s to the symbol %s, "
                            "which is not written", sec->name, rel->sym->name);
                return -1;
            }
            elf_wr64(q + RA_OFFSET, rel->offset);
            elf_wr64(q + RA_INFO, (uint64_t)rel->sym->elf_index << 32 | rel->type);
            elf_wr64(q + RA_ADDEND, (uint64_t)rel->addend);
        }
        sh[sec->relindex].data = rd;
    }
    /* ELF header */
    memcpy(out, "\177ELF", 4);
    out[ELF_EI_CLASS] = ELFCLASS64;
    out[ELF_EI_DATA] = ELFDATA2LSB;
    out[ELF_EI_VERSION] = EV_CURRENT;
    out[ELF_EI_OSABI] = ELFOSABI_NONE;
    elf_wr16(out + EH_TYPE, ET_REL);
    elf_wr16(out + EH_MACHINE, EM_X86_64);
    elf_wr32(out + EH_VERSION, EV_CURRENT);
    elf_wr64(out + EH_SHOFF, off);
    elf_wr16(out + EH_EHSIZE, ELF_EHDR_SIZE);
    elf_wr16(out + EH_SHENTSIZE, ELF_SHDR_SIZE);
    elf_wr16(out + EH_SHNUM, (uint16_t)nsh);
    elf_wr16(out + EH_SHSTRNDX, (uint16_t)shstrtab_idx);
    for (ish = 1; ish < nsh; ish++) {
        unsigned char *p = out + off + ish * ELF_SHDR_SIZE;

        if (sh[ish].type != SHT_NOBITS && sh[ish].size && sh[ish].data != NULL)
            memcpy(out + sh[ish].offset, sh[ish].data, (size_t)sh[ish].size);
        elf_wr32(p + SH_NAME, sh[ish].name);
        elf_wr32(p + SH_TYPE, sh[ish].type);
        elf_wr64(p + SH_FLAGS, sh[ish].flags);
        elf_wr64(p + SH_OFFSET, sh[ish].offset);
        elf_wr64(p + SH_SIZE, sh[ish].size);
        elf_wr32(p + SH_LINK, sh[ish].link);
        elf_wr32(p + SH_INFO, sh[ish].info);
        elf_wr64(p + SH_ADDRALIGN, sh[ish].align);
        elf_wr64(p + SH_ENTSIZE, sh[ish].entsize);
    }
    *outp = out;
    return 0;
}
