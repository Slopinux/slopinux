/*
 * slopas: the operands of an instruction (asopnd.c), as asinsn.c matches and encodes
 * them.
 */

#ifndef SLOPCC_ASOPND_H
#define SLOPCC_ASOPND_H

#include <string.h>

#include "as.h"

/* Registers. */
enum { RC_GPR, RC_XMM, RC_ST, RC_RIP };
#define RF_REX 1u  /* %spl %bpl %sil %dil: only with REX */
#define RF_HIGH 2u /* %ah %ch %dh %bh: never with REX */

struct reg {
    unsigned char cls, size, num, flags;
};

enum { O_REG, O_IMM, O_MEM, O_EXPR };

struct opnd {
    unsigned char kind, star;
    struct reg reg;
    int has_base, has_index;
    struct reg base, index;
    unsigned scale; /* 1 2 4 8 */
    int has_disp;
    int fs; /* a memory operand with the %fs segment override */
    struct as_value v; /* immediate, displacement or branch target */
};

/* Is [s, s+len) the string `what`? */
static inline int as_name_eq(const char *s, size_t len, const char *what)
{
    return strlen(what) == len && memcmp(s, what, len) == 0;
}

/* Parses the operand text [s, e): a register, an $immediate, a memory reference
 * `disp(base,index,scale)` (maybe after `%fs:`) or an expression (a branch target), each
 * maybe after `*`. */
int as_parse_operand(struct as *as, const char *s, const char *e, struct opnd *op);

#endif
