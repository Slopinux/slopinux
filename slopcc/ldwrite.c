/*
 * slopld's output file (ld.h; docs/slopcc/README.md §12, "Output file"):
 *
 *   ELF header, program headers, .rodata | .text | .tdata, .data  (at address - LD_BASE)
 *   .symtab, .strtab, .shstrtab, section headers           (after the loaded part)
 *
 * The symbol table holds, in this order: the null symbol; for each linked object in
 * link order its file symbols and its local function, object and untyped symbols
 * (section symbols are dropped, and so are symbols of dropped sections); the hidden
 * global symbols, made local; then the global symbols in the order they were first
 * seen. The value of a thread-local symbol is its offset in the PT_TLS segment (gABI,
 * "Symbol Table"). Nothing depends on time, user or host paths: the same inputs and options
 * give the same bytes.
 */

#include <string.h>

#include "elf.h"
#include "ld.h"

/* Section header indexes of the output. */
struct shtab {
    unsigned idx[OUT_COUNT];  /* 0 if the output section is not written */
    unsigned symtab, strtab, shstrtab, count;
    uint32_t name[OUT_COUNT + 3];
};

static void put_sym(struct buf *b, uint32_t name, unsigned bind, unsigned type,
                    unsigned vis, unsigned shndx, uint64_t value, uint64_t size)
{
    unsigned char p[ELF_SYM_SIZE];

    elf_wr32(p + ST_NAME, name);
    p[ST_INFO] = (unsigned char)(bind << 4 | type);
    p[ST_OTHER] = (unsigned char)vis;
    elf_wr16(p + ST_SHNDX, (uint16_t)shndx);
    elf_wr64(p + ST_VALUE, value);
    elf_wr64(p + ST_SIZE, size);
    buf_put(b, p, sizeof p);
}

static uint32_t add_str(struct buf *strtab, const char *s)
{
    uint32_t off = (uint32_t)strtab->len;

    buf_put(strtab, s, strlen(s) + 1);
    return off;
}

/* Output section and value of a symbol defined in input section `shndx` of `o`. */
static unsigned out_index(const struct shtab *sh, const struct ld_obj *o, unsigned shndx)
{
    if (shndx == SHN_ABS)
        return SHN_ABS;
    return sh->idx[o->sec[shndx].out];
}

/* 1 if local symbol i of o goes into the output's symbol table. */
static int keep_local(const struct ld_obj *o, size_t i)
{
    const struct eobj_sym *s = &o->e.sym[i];

    if (s->type == STT_SECTION)
        return 0;
    if (s->shndx == SHN_ABS)
        return 1;
    return o->sec[s->shndx].kind == SK_ALLOC;
}

/* Which output sections are written: those with contents or with a symbol in them
   (a common symbol is in .bss, also one of size 0). */
static void choose_sections(struct ld *ld, struct shtab *sh)
{
    int used[OUT_COUNT];
    unsigned k;
    size_t i, j;

    for (k = 0; k < OUT_COUNT; k++)
        used[k] = ld->out[k].size != 0;
    /* With a PT_TLS segment at least one of its sections. */
    if (ld->out[OUT_TDATA].nsec != 0)
        used[OUT_TDATA] = 1;
    if (ld->out[OUT_TBSS].nsec != 0)
        used[OUT_TBSS] = 1;
    for (i = 0; i < ld->nsyms; i++) {
        if (ld->syms[i]->state == GS_COMMON)
            used[OUT_BSS] = 1;
    }
    for (i = 0; i < ld->nobj; i++) {
        const struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.nsym; j++) {
            const struct eobj_sym *s = &o->e.sym[j];

            if (s->shndx == SHN_UNDEF || s->shndx >= SHN_LORESERVE ||
                s->type == STT_SECTION || o->sec[s->shndx].kind != SK_ALLOC)
                continue;
            if (j >= o->e.first_global && o->gsym[j]->def != o)
                continue;
            used[o->sec[s->shndx].out] = 1;
        }
    }
    sh->count = 1;
    for (k = 0; k < OUT_COUNT; k++)
        sh->idx[k] = used[k] ? sh->count++ : 0;
    sh->symtab = sh->count++;
    sh->strtab = sh->count++;
    sh->shstrtab = sh->count++;
}

static int build_symtab(struct ld *ld, const struct shtab *sh, struct buf *symtab,
                        struct buf *strtab, unsigned *nlocal)
{
    size_t i, j, count = 1;
    int pass;

    buf_put(strtab, "", 1);
    put_sym(symtab, 0, 0, 0, 0, 0, 0, 0);
    for (i = 0; i < ld->nobj; i++) {
        const struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.first_global; j++) {
            const struct eobj_sym *s = &o->e.sym[j];
            uint64_t value = s->value;

            if (!keep_local(o, j))
                continue;
            if (s->shndx != SHN_ABS)
                value += o->sec[s->shndx].addr;
            if (s->type == STT_TLS)
                value -= ld->tls_addr;
            put_sym(symtab, add_str(strtab, s->name), STB_LOCAL, s->type, s->vis,
                    out_index(sh, o, s->shndx), value, s->size);
            count++;
        }
    }
    /* Pass 0: hidden globals as locals; pass 1: the other globals. */
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1)
            *nlocal = (unsigned)count;
        for (i = 0; i < ld->nsyms; i++) {
            const struct ld_sym *g = ld->syms[i];
            const struct eobj_sym *s = &g->def->e.sym[g->def_index];
            unsigned shndx, bind;

            if ((pass == 0) != (g->hidden != 0))
                continue;
            bind = pass == 0 ? STB_LOCAL : g->weak_def ? STB_WEAK : STB_GLOBAL;
            if (g->state == GS_COMMON) {
                put_sym(symtab, add_str(strtab, g->name), bind, STT_OBJECT, s->vis,
                        sh->idx[OUT_BSS], g->addr, g->common_size);
            } else {
                shndx = s->shndx == SHN_ABS ? SHN_ABS : out_index(sh, g->def, s->shndx);
                put_sym(symtab, add_str(strtab, g->name), bind, s->type, s->vis, shndx,
                        s->type == STT_TLS ? g->addr - ld->tls_addr : g->addr, s->size);
            }
            count++;
        }
    }
    if (count > 0xffffffffu || strtab->len > 0xffffffffu) {
        tool_error(ld->t, "the output symbol table is too large");
        return 0;
    }
    return !symtab->failed && !strtab->failed;
}

static void put_phdr(unsigned char *p, uint32_t type, uint32_t flags, uint64_t addr,
                     uint64_t filesz, uint64_t memsz, uint64_t align)
{
    elf_wr32(p + PH_TYPE, type);
    elf_wr32(p + PH_FLAGS, flags);
    elf_wr64(p + PH_OFFSET, type != PT_GNU_STACK ? addr - LD_BASE : 0);
    elf_wr64(p + PH_VADDR, addr);
    elf_wr64(p + PH_PADDR, addr);
    elf_wr64(p + PH_FILESZ, filesz);
    elf_wr64(p + PH_MEMSZ, memsz);
    elf_wr64(p + PH_ALIGN, align);
}

static uint64_t seg_align(const struct ld_outsec *out)
{
    return out->align > LD_PAGE ? out->align : LD_PAGE;
}

static void write_phdrs(struct ld *ld, unsigned char *image)
{
    const struct ld_outsec *ro = &ld->out[OUT_RODATA], *tx = &ld->out[OUT_TEXT];
    const struct ld_outsec *rw[3];
    unsigned nrw = 0, k;
    unsigned char *p = image + ELF_EHDR_SIZE;
    uint64_t end = ro->size != 0 ? ro->addr + ro->size : LD_BASE + ld->headers_size;

    put_phdr(p, PT_LOAD, PF_R, LD_BASE, end - LD_BASE, end - LD_BASE, seg_align(ro));
    p += ELF_PHDR_SIZE;
    put_phdr(p, PT_LOAD, PF_R | PF_X, tx->addr, tx->size, tx->size, seg_align(tx));
    p += ELF_PHDR_SIZE;
    /* The writable segment: .tdata, .data and .bss, those that have bytes. .tbss takes no
       memory in it. */
    for (k = OUT_TDATA; k <= OUT_BSS; k++) {
        if (k != OUT_TBSS && ld->out[k].size != 0)
            rw[nrw++] = &ld->out[k];
    }
    if (nrw != 0) {
        uint64_t start = rw[0]->addr, fend = start, mend = start, align = LD_PAGE;

        for (k = 0; k < nrw; k++) {
            mend = rw[k]->addr + rw[k]->size;
            if (rw[k] != &ld->out[OUT_BSS])
                fend = mend;
            if (rw[k]->align > align)
                align = rw[k]->align;
        }
        put_phdr(p, PT_LOAD, PF_R | PF_W, start, fend - start, mend - start, align);
        p += ELF_PHDR_SIZE;
    }
    if (ld->has_tls) {
        put_phdr(p, PT_TLS, PF_R, ld->tls_addr, ld->tls_filesz, ld->tls_memsz, ld->tls_align);
        p += ELF_PHDR_SIZE;
    }
    put_phdr(p, PT_GNU_STACK, PF_R | PF_W, 0, 0, 0, 16);
}

static void put_shdr(struct buf *b, uint32_t name, uint32_t type, uint64_t flags,
                     uint64_t addr, uint64_t offset, uint64_t size, uint32_t link,
                     uint32_t info, uint64_t align, uint64_t entsize)
{
    unsigned char p[ELF_SHDR_SIZE];

    elf_wr32(p + SH_NAME, name);
    elf_wr32(p + SH_TYPE, type);
    elf_wr64(p + SH_FLAGS, flags);
    elf_wr64(p + SH_ADDR, addr);
    elf_wr64(p + SH_OFFSET, offset);
    elf_wr64(p + SH_SIZE, size);
    elf_wr32(p + SH_LINK, link);
    elf_wr32(p + SH_INFO, info);
    elf_wr64(p + SH_ADDRALIGN, align);
    elf_wr64(p + SH_ENTSIZE, entsize);
    buf_put(b, p, sizeof p);
}

int ld_write(struct ld *ld, struct buf *image)
{
    static const uint32_t out_type[OUT_COUNT] = {
        SHT_PROGBITS, SHT_PROGBITS, SHT_PROGBITS, SHT_NOBITS, SHT_PROGBITS, SHT_NOBITS
    };
    static const uint64_t out_flags[OUT_COUNT] = {
        SHF_ALLOC, SHF_ALLOC | SHF_EXECINSTR, SHF_ALLOC | SHF_WRITE | SHF_TLS,
        SHF_ALLOC | SHF_WRITE | SHF_TLS, SHF_ALLOC | SHF_WRITE, SHF_ALLOC | SHF_WRITE
    };
    struct shtab sh;
    struct buf symtab, strtab, shstr;
    unsigned nlocal = 0, k;
    uint64_t loaded;
    size_t i, j, sym_off, str_off, shstr_off, sh_off;
    unsigned char *p;

    memset(&sh, 0, sizeof sh);
    choose_sections(ld, &sh);
    buf_init(&symtab, ld->t);
    buf_init(&strtab, ld->t);
    buf_init(&shstr, ld->t);
    if (!build_symtab(ld, &sh, &symtab, &strtab, &nlocal))
        return 0;
    buf_put(&shstr, "", 1);
    for (k = 0; k < OUT_COUNT; k++)
        sh.name[k] = sh.idx[k] != 0 ? add_str(&shstr, ld->out[k].name) : 0;
    sh.name[OUT_COUNT] = add_str(&shstr, ".symtab");
    sh.name[OUT_COUNT + 1] = add_str(&shstr, ".strtab");
    sh.name[OUT_COUNT + 2] = add_str(&shstr, ".shstrtab");
    if (shstr.failed)
        return 0;

    /* The loaded part: zeroes, then every section's contents at address - LD_BASE. */
    k = ld->out[OUT_DATA].size != 0 ? OUT_DATA : ld->out[OUT_TDATA].size != 0 ? OUT_TDATA
                                                                              : OUT_TEXT;
    loaded = ld->out[k].addr + ld->out[k].size - LD_BASE;
    p = tool_zalloc(ld->t, (size_t)loaded);
    if (p == NULL)
        return 0;
    for (i = 0; i < ld->nobj; i++) {
        const struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.shnum; j++) {
            const struct eobj_sec *s = &o->e.sec[j];

            if (o->sec[j].kind != SK_ALLOC || s->type == SHT_NOBITS || s->size == 0)
                continue;
            memcpy(p + (o->sec[j].addr - LD_BASE), o->e.data + s->offset, (size_t)s->size);
        }
    }
    if (!ld_relocate(ld, p))
        return 0;

    memcpy(p, "\177ELF", 4);
    p[ELF_EI_CLASS] = ELFCLASS64;
    p[ELF_EI_DATA] = ELFDATA2LSB;
    p[ELF_EI_VERSION] = EV_CURRENT;
    elf_wr16(p + EH_TYPE, ET_EXEC);
    elf_wr16(p + EH_MACHINE, EM_X86_64);
    elf_wr32(p + EH_VERSION, EV_CURRENT);
    elf_wr64(p + EH_ENTRY, ld->entry);
    elf_wr64(p + EH_PHOFF, ELF_EHDR_SIZE);
    elf_wr16(p + EH_EHSIZE, ELF_EHDR_SIZE);
    elf_wr16(p + EH_PHENTSIZE, ELF_PHDR_SIZE);
    elf_wr16(p + EH_PHNUM, (uint16_t)ld->nphdr);
    elf_wr16(p + EH_SHENTSIZE, ELF_SHDR_SIZE);
    elf_wr16(p + EH_SHNUM, (uint16_t)sh.count);
    elf_wr16(p + EH_SHSTRNDX, (uint16_t)sh.shstrtab);
    write_phdrs(ld, p);

    buf_put(image, p, (size_t)loaded);
    buf_pad(image, 8);
    sym_off = image->len;
    buf_put(image, symtab.data, symtab.len);
    str_off = image->len;
    buf_put(image, strtab.data, strtab.len);
    shstr_off = image->len;
    buf_put(image, shstr.data, shstr.len);
    buf_pad(image, 8);
    sh_off = image->len;
    if (image->failed)
        return 0;
    elf_wr64(image->data + EH_SHOFF, sh_off);

    put_shdr(image, 0, SHT_NULL, 0, 0, 0, 0, 0, 0, 0, 0);
    for (k = 0; k < OUT_COUNT; k++) {
        const struct ld_outsec *out = &ld->out[k];

        uint64_t off = out->addr - LD_BASE;

        if (sh.idx[k] == 0)
            continue;
        /* A section without bytes that is written only for its symbols can lie past
           the loaded part (an empty .data after .text): its offset is kept inside the
           file. */
        if (out->size == 0 && out_type[k] == SHT_PROGBITS && off > loaded)
            off = loaded;
        put_shdr(image, sh.name[k], out_type[k], out_flags[k], out->addr, off, out->size,
                 0, 0, out->align, 0);
    }
    put_shdr(image, sh.name[OUT_COUNT], SHT_SYMTAB, 0, 0, sym_off, symtab.len, sh.strtab,
             nlocal, 8, ELF_SYM_SIZE);
    put_shdr(image, sh.name[OUT_COUNT + 1], SHT_STRTAB, 0, 0, str_off, strtab.len, 0, 0, 1,
             0);
    put_shdr(image, sh.name[OUT_COUNT + 2], SHT_STRTAB, 0, 0, shstr_off, shstr.len, 0, 0,
             1, 0);
    return !image->failed;
}
