#ifndef SLOPCC_ASELF_H
#define SLOPCC_ASELF_H

/*
 * The ELF64 and x86-64 values slopas writes, from the System V gABI (ELF-64 object
 * file format), the x86-64 psABI and the GNU property note of the Linux gABI
 * extension. Only what the assembler uses. Records are written byte by byte, little
 * endian (asobj.c); no structure is overlaid on file bytes.
 *
 * The linker (14h, slopld) has its own header with these definitions on its branch;
 * when both are merged one header must remain (docs/slopcc/README.md §10, handoff).
 */

#define ELF_EHDR_SIZE 64u
#define ELF_SHDR_SIZE 64u
#define ELF_SYM_SIZE 24u
#define ELF_RELA_SIZE 24u

#define ELF_ET_REL 1u
#define ELF_EM_X86_64 62u

#define ELF_SHT_NULL 0u
#define ELF_SHT_PROGBITS 1u
#define ELF_SHT_SYMTAB 2u
#define ELF_SHT_STRTAB 3u
#define ELF_SHT_RELA 4u
#define ELF_SHT_NOTE 7u
#define ELF_SHT_NOBITS 8u

#define ELF_SHF_WRITE 0x1u
#define ELF_SHF_ALLOC 0x2u
#define ELF_SHF_EXECINSTR 0x4u
#define ELF_SHF_MERGE 0x10u
#define ELF_SHF_STRINGS 0x20u
#define ELF_SHF_INFO_LINK 0x40u

#define ELF_SHN_UNDEF 0u
#define ELF_SHN_ABS 0xfff1u
#define ELF_SHN_COMMON 0xfff2u

#define ELF_STB_LOCAL 0u
#define ELF_STB_GLOBAL 1u
#define ELF_STB_WEAK 2u

#define ELF_STT_NOTYPE 0u
#define ELF_STT_OBJECT 1u
#define ELF_STT_FUNC 2u
#define ELF_STT_SECTION 3u
#define ELF_STT_FILE 4u

#define ELF_STV_DEFAULT 0u
#define ELF_STV_INTERNAL 1u
#define ELF_STV_HIDDEN 2u
#define ELF_STV_PROTECTED 3u

#define R_X86_64_64 1u
#define R_X86_64_PC32 2u
#define R_X86_64_PLT32 4u
#define R_X86_64_32 10u
#define R_X86_64_32S 11u
#define R_X86_64_16 12u
#define R_X86_64_8 14u

/* .note.gnu.property (NT_GNU_PROPERTY_TYPE_0) and the two x86 properties GNU as
 * writes: the ISA level and the features the code uses. */
#define ELF_NT_GNU_PROPERTY_TYPE_0 5u
#define GNU_PROPERTY_X86_ISA_1_USED 0xc0010002u
#define GNU_PROPERTY_X86_FEATURE_2_USED 0xc0010001u
#define GNU_PROPERTY_X86_ISA_1_BASELINE 0x1u
#define GNU_PROPERTY_X86_FEATURE_2_X86 0x1u
#define GNU_PROPERTY_X86_FEATURE_2_X87 2u
#define GNU_PROPERTY_X86_FEATURE_2_XMM 0x8u

#endif
