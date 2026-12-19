#ifndef SLOPCC_ELF_H
#define SLOPCC_ELF_H

/*
 * ELF64 and x86-64 definitions for slopld and sloparc (docs/slopcc/README.md §12),
 * written from the System V gABI (ELF-64 object file format) and the System V
 * x86-64 psABI. Only what the two tools use is defined.
 *
 * No structure is overlaid on file bytes: every field is read and written byte by
 * byte, little endian, with elf_rd* and elf_wr*, so an input is never accessed through
 * a misaligned or type-punned pointer and every access can be bounds-checked first.
 */

#include <stddef.h>
#include <stdint.h>

/* Sizes of the fixed-size ELF64 records. */
#define ELF_EHDR_SIZE 64u
#define ELF_PHDR_SIZE 56u
#define ELF_SHDR_SIZE 64u
#define ELF_SYM_SIZE 24u
#define ELF_RELA_SIZE 24u

/* e_ident */
#define ELF_EI_CLASS 4
#define ELF_EI_DATA 5
#define ELF_EI_VERSION 6
#define ELF_EI_OSABI 7
#define ELF_EI_ABIVERSION 8
#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define EV_CURRENT 1
#define ELFOSABI_NONE 0

/* ELF header field offsets */
#define EH_TYPE 16
#define EH_MACHINE 18
#define EH_VERSION 20
#define EH_ENTRY 24
#define EH_PHOFF 32
#define EH_SHOFF 40
#define EH_FLAGS 48
#define EH_EHSIZE 52
#define EH_PHENTSIZE 54
#define EH_PHNUM 56
#define EH_SHENTSIZE 58
#define EH_SHNUM 60
#define EH_SHSTRNDX 62

#define ET_REL 1
#define ET_EXEC 2
#define EM_X86_64 62

/* Section header field offsets */
#define SH_NAME 0
#define SH_TYPE 4
#define SH_FLAGS 8
#define SH_ADDR 16
#define SH_OFFSET 24
#define SH_SIZE 32
#define SH_LINK 40
#define SH_INFO 44
#define SH_ADDRALIGN 48
#define SH_ENTSIZE 56

#define SHT_NULL 0u
#define SHT_PROGBITS 1u
#define SHT_SYMTAB 2u
#define SHT_STRTAB 3u
#define SHT_RELA 4u
#define SHT_HASH 5u
#define SHT_DYNAMIC 6u
#define SHT_NOTE 7u
#define SHT_NOBITS 8u
#define SHT_REL 9u
#define SHT_SHLIB 10u
#define SHT_DYNSYM 11u
#define SHT_INIT_ARRAY 14u
#define SHT_FINI_ARRAY 15u
#define SHT_PREINIT_ARRAY 16u
#define SHT_GROUP 17u
#define SHT_SYMTAB_SHNDX 18u
#define SHT_X86_64_UNWIND 0x70000001u

#define SHF_WRITE 0x1u
#define SHF_ALLOC 0x2u
#define SHF_EXECINSTR 0x4u
#define SHF_MERGE 0x10u
#define SHF_STRINGS 0x20u
#define SHF_INFO_LINK 0x40u
#define SHF_LINK_ORDER 0x80u
#define SHF_OS_NONCONFORMING 0x100u
#define SHF_GROUP 0x200u
#define SHF_TLS 0x400u
#define SHF_COMPRESSED 0x800u

#define SHN_UNDEF 0u
#define SHN_LORESERVE 0xff00u
#define SHN_ABS 0xfff1u
#define SHN_COMMON 0xfff2u
#define SHN_XINDEX 0xffffu

/* Symbol field offsets */
#define ST_NAME 0
#define ST_INFO 4
#define ST_OTHER 5
#define ST_SHNDX 6
#define ST_VALUE 8
#define ST_SIZE 16

#define STB_LOCAL 0
#define STB_GLOBAL 1
#define STB_WEAK 2
#define STT_NOTYPE 0
#define STT_OBJECT 1
#define STT_FUNC 2
#define STT_SECTION 3
#define STT_FILE 4
#define STT_COMMON 5
#define STT_TLS 6
#define STT_GNU_IFUNC 10
#define STV_DEFAULT 0
#define STV_INTERNAL 1
#define STV_HIDDEN 2
#define STV_PROTECTED 3

/* Program header field offsets */
#define PH_TYPE 0
#define PH_FLAGS 4
#define PH_OFFSET 8
#define PH_VADDR 16
#define PH_PADDR 24
#define PH_FILESZ 32
#define PH_MEMSZ 40
#define PH_ALIGN 48

#define PT_LOAD 1u
#define PT_TLS 7u
#define PT_GNU_STACK 0x6474e551u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u

/* Relocation field offsets and the x86-64 types slopld implements (psABI table
   "Relocation Types"). Every other type is refused. */
#define RA_OFFSET 0
#define RA_INFO 8
#define RA_ADDEND 16

#define R_X86_64_64 1u
#define R_X86_64_PC32 2u
#define R_X86_64_PLT32 4u
#define R_X86_64_32 10u
#define R_X86_64_32S 11u
#define R_X86_64_GOTTPOFF 22u
#define R_X86_64_TPOFF32 23u

static inline uint16_t elf_rd16(const unsigned char *p)
{
    return (uint16_t)(p[0] | (unsigned)p[1] << 8);
}

static inline uint32_t elf_rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t elf_rd64(const unsigned char *p)
{
    return (uint64_t)elf_rd32(p) | (uint64_t)elf_rd32(p + 4) << 32;
}

static inline void elf_wr16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)(v >> 8);
}

static inline void elf_wr32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)(v >> 8 & 0xffu);
    p[2] = (unsigned char)(v >> 16 & 0xffu);
    p[3] = (unsigned char)(v >> 24);
}

static inline void elf_wr64(unsigned char *p, uint64_t v)
{
    elf_wr32(p, (uint32_t)(v & 0xffffffffu));
    elf_wr32(p + 4, (uint32_t)(v >> 32));
}

#endif
