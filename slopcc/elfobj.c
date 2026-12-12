/*
 * Structural reading of ELF64 x86-64 relocatable objects (elfobj.h), from the gABI's
 * "ELF Header", "Sections", "String Table", "Symbol Table" and "Relocation" chapters.
 */

#include <string.h>

#include "elf.h"
#include "elfobj.h"

static int bad(struct tool *t, const struct eobj *o, const char *msg)
{
    tool_error(t, "%s: %s", o->where, msg);
    return 0;
}

/* 1 if [off, off + len) lies within a file of `size` bytes. */
static int in_file(uint64_t off, uint64_t len, size_t size)
{
    return off <= size && len <= size - off;
}

const char *eobj_secname(const struct eobj *o, unsigned s)
{
    if (s < o->shnum && o->sec[s].name != NULL && o->sec[s].name[0] != '\0')
        return o->sec[s].name;
    return "(unnamed)";
}

static int check_header(struct tool *t, struct eobj *o)
{
    const unsigned char *h = o->data;
    unsigned v;

    if (o->size < 4 || memcmp(h, "\177ELF", 4) != 0)
        return bad(t, o, "not an ELF file");
    if (o->size < ELF_EHDR_SIZE)
        return bad(t, o, "truncated ELF header");
    if (h[ELF_EI_CLASS] != ELFCLASS64)
        return bad(t, o, "not a 64-bit ELF file");
    if (h[ELF_EI_DATA] != ELFDATA2LSB)
        return bad(t, o, "not a little-endian ELF file");
    if (h[ELF_EI_VERSION] != EV_CURRENT || elf_rd32(h + EH_VERSION) != EV_CURRENT)
        return bad(t, o, "ELF version is not 1");
    if (h[ELF_EI_OSABI] != ELFOSABI_NONE || h[ELF_EI_ABIVERSION] != 0) {
        tool_error(t, "%s: OS/ABI %u version %u is not supported (only 0, System V)",
                   o->where, h[ELF_EI_OSABI], h[ELF_EI_ABIVERSION]);
        return 0;
    }
    v = elf_rd16(h + EH_TYPE);
    if (v != ET_REL) {
        tool_error(t, "%s: not a relocatable object (ELF type %u)", o->where, v);
        return 0;
    }
    v = elf_rd16(h + EH_MACHINE);
    if (v != EM_X86_64) {
        tool_error(t, "%s: machine %u is not x86-64", o->where, v);
        return 0;
    }
    if (elf_rd32(h + EH_FLAGS) != 0)
        return bad(t, o, "nonzero ELF header flags");
    if (elf_rd16(h + EH_EHSIZE) != ELF_EHDR_SIZE)
        return bad(t, o, "ELF header size is not 64");
    if (elf_rd16(h + EH_PHNUM) != 0)
        return bad(t, o, "a relocatable object with program headers");
    if (elf_rd16(h + EH_SHENTSIZE) != ELF_SHDR_SIZE)
        return bad(t, o, "section header size is not 64");
    return 1;
}

static int read_sections(struct tool *t, struct eobj *o)
{
    const unsigned char *h = o->data;
    uint64_t shoff = elf_rd64(h + EH_SHOFF);
    unsigned shnum = elf_rd16(h + EH_SHNUM);
    unsigned shstrndx = elf_rd16(h + EH_SHSTRNDX);
    const unsigned char *names;
    uint64_t names_size;
    unsigned i;

    if (shnum == 0)
        return bad(t, o, "no section headers (or extended section numbering, which is "
                   "not supported)");
    if (!in_file(shoff, (uint64_t)shnum * ELF_SHDR_SIZE, o->size))
        return bad(t, o, "section headers outside the file");
    if (shstrndx == 0 || shstrndx >= shnum)
        return bad(t, o, "invalid section name table index");
    o->shnum = shnum;
    o->sec = tool_array(t, shnum, sizeof *o->sec);
    if (o->sec == NULL)
        return 0;
    for (i = 0; i < shnum; i++) {
        const unsigned char *p = h + shoff + (uint64_t)i * ELF_SHDR_SIZE;
        struct eobj_sec *s = &o->sec[i];

        s->type = elf_rd32(p + SH_TYPE);
        s->flags = elf_rd64(p + SH_FLAGS);
        s->offset = elf_rd64(p + SH_OFFSET);
        s->size = elf_rd64(p + SH_SIZE);
        s->link = elf_rd32(p + SH_LINK);
        s->info = elf_rd32(p + SH_INFO);
        s->align = elf_rd64(p + SH_ADDRALIGN);
        s->entsize = elf_rd64(p + SH_ENTSIZE);
        if (i == 0) {
            unsigned k;

            for (k = 0; k < ELF_SHDR_SIZE; k++) {
                if (p[k] != 0)
                    return bad(t, o, "section header 0 is not empty");
            }
            continue;
        }
        if (s->type != SHT_NOBITS && !in_file(s->offset, s->size, o->size)) {
            tool_error(t, "%s: section %u: contents outside the file", o->where, i);
            return 0;
        }
    }
    if (o->sec[shstrndx].type != SHT_STRTAB)
        return bad(t, o, "the section name table is not a string table");
    names = h + o->sec[shstrndx].offset;
    names_size = o->sec[shstrndx].size;
    if (names_size == 0 || names[names_size - 1] != 0)
        return bad(t, o, "the section name table does not end in a NUL byte");
    for (i = 0; i < shnum; i++) {
        uint32_t n = elf_rd32(h + shoff + (uint64_t)i * ELF_SHDR_SIZE + SH_NAME);

        if (n >= names_size) {
            tool_error(t, "%s: section %u: name outside the section name table", o->where,
                       i);
            return 0;
        }
        o->sec[i].name = (const char *)names + n;
    }
    for (i = 1; i < shnum; i++) {
        const struct eobj_sec *s = &o->sec[i];

        if (s->align != 0 && !is_pow2(s->align)) {
            tool_error(t, "%s: section %s: alignment %llu is not a power of two", o->where,
                       eobj_secname(o, i), (unsigned long long)s->align);
            return 0;
        }
        if (s->align > EOBJ_MAX_ALIGN) {
            tool_error(t, "%s: section %s: alignment %llu is larger than %u", o->where,
                       eobj_secname(o, i), (unsigned long long)s->align, EOBJ_MAX_ALIGN);
            return 0;
        }
    }
    return 1;
}

static int read_symbols(struct tool *t, struct eobj *o)
{
    const struct eobj_sec *st = &o->sec[o->symtab];
    const struct eobj_sec *ss;
    const unsigned char *strs;
    size_t i;

    if (st->entsize != ELF_SYM_SIZE)
        return bad(t, o, "symbol table entry size is not 24");
    if (st->size % ELF_SYM_SIZE != 0)
        return bad(t, o, "symbol table size is not a multiple of 24");
    if (st->size / ELF_SYM_SIZE > EOBJ_MAX_SYMS) {
        tool_error(t, "%s: more than %u symbols", o->where, EOBJ_MAX_SYMS);
        return 0;
    }
    o->nsym = (size_t)(st->size / ELF_SYM_SIZE);
    o->first_global = st->info;
    if (st->link == 0 || st->link >= o->shnum || st->link == o->symtab ||
        o->sec[st->link].type != SHT_STRTAB)
        return bad(t, o, "the symbol table's string table is invalid");
    if (o->first_global > o->nsym || (o->nsym > 0 && o->first_global == 0))
        return bad(t, o, "invalid index of the first global symbol");
    ss = &o->sec[st->link];
    strs = o->data + ss->offset;
    if (ss->size == 0 || strs[ss->size - 1] != 0)
        return bad(t, o, "the symbol string table does not end in a NUL byte");
    o->sym = tool_array(t, o->nsym == 0 ? 1 : o->nsym, sizeof *o->sym);
    if (o->sym == NULL)
        return 0;
    for (i = 0; i < o->nsym; i++) {
        const unsigned char *p = o->data + st->offset + i * ELF_SYM_SIZE;
        struct eobj_sym *s = &o->sym[i];
        uint32_t name = elf_rd32(p + ST_NAME);
        unsigned other = p[ST_OTHER];

        if (i == 0) {
            unsigned k;

            for (k = 0; k < ELF_SYM_SIZE; k++) {
                if (p[k] != 0)
                    return bad(t, o, "symbol 0 is not the null symbol");
            }
            s->name = "";
            continue;
        }
        if (name >= ss->size) {
            tool_error(t, "%s: symbol %zu: name outside the string table", o->where, i);
            return 0;
        }
        s->name = (const char *)strs + name;
        s->bind = (unsigned char)(p[ST_INFO] >> 4);
        s->type = (unsigned char)(p[ST_INFO] & 0xfu);
        if ((other & ~3u) != 0) {
            tool_error(t, "%s: symbol %s: unknown st_other bits 0x%x", o->where, s->name,
                       other);
            return 0;
        }
        s->vis = (unsigned char)(other & 3u);
        s->shndx = elf_rd16(p + ST_SHNDX);
        s->value = elf_rd64(p + ST_VALUE);
        s->size = elf_rd64(p + ST_SIZE);
        if (s->shndx >= SHN_LORESERVE ? s->shndx != SHN_ABS && s->shndx != SHN_COMMON
                                      : s->shndx >= o->shnum) {
            tool_error(t, "%s: symbol %s: invalid section index %u", o->where, s->name,
                       (unsigned)s->shndx);
            return 0;
        }
        if ((i < o->first_global) != (s->bind == STB_LOCAL)) {
            tool_error(t, "%s: symbol %s: %s symbol in the %s part of the symbol table",
                       o->where, s->name, s->bind == STB_LOCAL ? "a local" : "a global",
                       i < o->first_global ? "local" : "global");
            return 0;
        }
    }
    return 1;
}

static int check_relas(struct tool *t, struct eobj *o)
{
    unsigned i;

    for (i = 1; i < o->shnum; i++) {
        const struct eobj_sec *s = &o->sec[i];

        if (s->type != SHT_RELA)
            continue;
        if (s->entsize != ELF_RELA_SIZE || s->size % ELF_RELA_SIZE != 0) {
            tool_error(t, "%s: section %s: relocation entry size is not 24", o->where,
                       eobj_secname(o, i));
            return 0;
        }
        if (o->symtab == 0 || s->link != o->symtab) {
            tool_error(t, "%s: section %s: relocations not linked to the symbol table",
                       o->where, eobj_secname(o, i));
            return 0;
        }
        if (s->info == 0 || s->info >= o->shnum || s->info == i) {
            tool_error(t, "%s: section %s: invalid target section index %u", o->where,
                       eobj_secname(o, i), (unsigned)s->info);
            return 0;
        }
    }
    return 1;
}

int eobj_parse(struct tool *t, struct eobj *o, const char *where,
               const unsigned char *data, size_t size)
{
    unsigned i;

    memset(o, 0, sizeof *o);
    o->where = where;
    o->data = data;
    o->size = size;
    if (!check_header(t, o) || !read_sections(t, o))
        return 0;
    for (i = 1; i < o->shnum; i++) {
        if (o->sec[i].type != SHT_SYMTAB)
            continue;
        if (o->symtab != 0)
            return bad(t, o, "more than one symbol table");
        o->symtab = i;
    }
    if (o->symtab != 0 && !read_symbols(t, o))
        return 0;
    if (o->sym == NULL) {
        o->sym = tool_zalloc(t, sizeof *o->sym);
        if (o->sym == NULL)
            return 0;
    }
    return check_relas(t, o);
}

void eobj_rela(const struct eobj *o, unsigned s, size_t i, struct eobj_rela *r)
{
    const unsigned char *p = o->data + o->sec[s].offset + i * ELF_RELA_SIZE;
    uint64_t info = elf_rd64(p + RA_INFO);

    r->offset = elf_rd64(p + RA_OFFSET);
    r->type = (uint32_t)(info & 0xffffffffu);
    r->sym = (uint32_t)(info >> 32);
    r->addend = (int64_t)elf_rd64(p + RA_ADDEND);
}
