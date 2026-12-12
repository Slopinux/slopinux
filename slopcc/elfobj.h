#ifndef SLOPCC_ELFOBJ_H
#define SLOPCC_ELFOBJ_H

/*
 * Reading an ELF64 x86-64 relocatable object (ET_REL) from bytes in memory, for slopld
 * and sloparc. eobj_parse() checks the structure, which both tools need: the header,
 * every section header, the section name table, the symbol table and its string table,
 * and the relocation sections' table entries. Every offset, size, count and index read
 * from the file is checked before it is used. Whether a valid object uses only features
 * slopld supports is slopld's decision (ldinput.c), not this file's.
 */

#include <stddef.h>
#include <stdint.h>

#include "tool.h"

/* Symbols per object; more is refused (bounds the tables built from them). The build's
   largest object has a few thousand. */
#define EOBJ_MAX_SYMS 1000000u

struct eobj_sec {
    const char *name;     /* from the section name table */
    uint32_t type;
    uint64_t flags;
    uint64_t offset;      /* checked: [offset, offset + size) is in the file unless NOBITS */
    uint64_t size;
    uint32_t link, info;
    uint64_t align;       /* 0 or a power of two (checked) */
    uint64_t entsize;
};

struct eobj_sym {
    const char *name;     /* from the symbol string table; "" for none */
    uint64_t value, size;
    unsigned char bind, type, vis;
    uint32_t shndx;       /* SHN_UNDEF, SHN_ABS, SHN_COMMON or a section index < shnum */
};

struct eobj {
    const char *where;    /* "FILE" or "ARCHIVE(MEMBER)", for diagnostics */
    const unsigned char *data;
    size_t size;
    unsigned shnum;       /* section headers, at least 1 */
    struct eobj_sec *sec; /* [shnum] */
    unsigned symtab;      /* index of the SHT_SYMTAB section, 0 if there is none */
    size_t nsym;          /* entries of the symbol table, the null symbol included */
    size_t first_global;  /* the symbol table's sh_info */
    struct eobj_sym *sym; /* [nsym] */
};

/*
 * Parses `size` bytes at `data` as a relocatable object. Gives `WHERE: MESSAGE`
 * diagnostics and returns 0 for anything malformed. Checked:
 *   - the ELF header: ELF64, little endian, version 1, OS/ABI 0 (System V), ET_REL,
 *     EM_X86_64, the record sizes, no program headers, no extended section numbering;
 *   - every section header: in the file; contents in the file (not for SHT_NOBITS);
 *     alignment 0 or a power of two of at most EOBJ_MAX_ALIGN; the name in the name table;
 *     section 0 all zero;
 *   - at most one SHT_SYMTAB: entry size 24, whole entries, a valid string table
 *     (sh_link) that ends in NUL, the null symbol first, locals before sh_info and
 *     globals after it, every name in the string table, every section index valid;
 *   - every SHT_RELA: entry size 24, whole entries, sh_link the symbol table, sh_info a
 *     section other than 0 and itself.
 * Relocation entries themselves are read by eobj_rela().
 */
int eobj_parse(struct tool *t, struct eobj *o, const char *where,
               const unsigned char *data, size_t size);

/* Largest section alignment accepted. */
#define EOBJ_MAX_ALIGN 65536u

/* Relocation entry `i` of SHT_RELA section `s` (bounds checked by eobj_parse). */
struct eobj_rela {
    uint64_t offset;
    uint32_t type;
    uint32_t sym;         /* not checked here */
    int64_t addend;
};
void eobj_rela(const struct eobj *o, unsigned s, size_t i, struct eobj_rela *r);

/* Name for a section in diagnostics. */
const char *eobj_secname(const struct eobj *o, unsigned s);

#endif
