#ifndef SLOPCC_ASELF_H
#define SLOPCC_ASELF_H

/*
 * ELF definitions slopas needs beyond slopcc/elf.h (the header slopld and sloparc
 * share, 14h): the two relocation types of 1- and 2-byte data fields and those of
 * thread-local storage (psABI table "Relocation Types"), and the GNU property
 * note GNU as writes into every object (the
 * x86-64 psABI section "Program Property", the "GNU Property" note of the Linux
 * extensions to gABI).
 */

#include "elf.h"

#define R_X86_64_16 12u
#define R_X86_64_8 14u
#define R_X86_64_DTPOFF64 17u
#define R_X86_64_GOTTPOFF 22u
#define R_X86_64_TPOFF32 23u

#define NT_GNU_PROPERTY_TYPE_0 5u
#define GNU_PROPERTY_X86_FEATURE_2_USED 0xc0010001u
#define GNU_PROPERTY_X86_ISA_1_USED 0xc0010002u
#define GNU_PROPERTY_X86_ISA_1_BASELINE 0x1u
#define GNU_PROPERTY_X86_FEATURE_2_X86 0x1u
#define GNU_PROPERTY_X86_FEATURE_2_X87 0x2u
#define GNU_PROPERTY_X86_FEATURE_2_XMM 0x8u

#endif
