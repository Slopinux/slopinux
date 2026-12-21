#ifndef SLOPCC_X86_H
#define SLOPCC_X86_H

/*
 * The x86-64 back end's own interface (x86.c, x86reg.c; docs/slopcc/README.md §10,
 * §18): the frame of the function being written and the helpers both files use.
 */

#include "ir.h"

struct argloc;

struct frame {
    struct cg *g;
    struct ir_func *f;
    int64_t vreg_base;       /* home of vreg v: vreg_base - stride * (home number of v)
                                (from %rbp) */
    int stride;              /* 8, or 16 in a function with a long double or __int128
                                vreg */
    struct argloc *params;   /* where each parameter arrives */
    unsigned named_int;      /* registers and stack bytes the parameters take (va_start) */
    unsigned named_sse;
    uint64_t named_stack;
    int ra;                  /* the vregs were allocated (14l): f->loc says where each is */
    int64_t save_off[X86_NREGS]; /* a callee-saved register's save slot (from %rbp) */
};

/* Text of one instruction line. */
void x86_ins(struct cg *g, const char *mnemonic, const char *operands);
void x86_ins_fmt(struct cg *g, const char *mnemonic, const char *fmt, ...);

/* Vreg homes and locations. */
void x86_home_at(const struct frame *fr, unsigned v, int add, char *buf, size_t size);
void x86_home(const struct frame *fr, unsigned v, char *buf, size_t size);
int x86_is64(const struct frame *fr, unsigned v);
void x86_load_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64);
void x86_store_reg(const struct frame *fr, unsigned v, const char *r32, const char *r64);
#define MEM_TEXT 64
const char *x86_mem_text(const struct frame *fr, const struct ir_mem *m, const char *base,
                         char *buf);
void x86_address(const struct frame *fr, const struct ir_mem *m, const char *to);
void x86_slot_at(const struct frame *fr, unsigned slot, int64_t off, char *buf, size_t size);
void x86_imm64(struct cg *g, int64_t v, const char *reg);

/* Branches and flags. */
const char *x86_cc_suffix(int cc);
int x86_invert_cc(int cc);
void x86_label_ref(char *buf, size_t size, const struct ir_block *b);
void x86_branch(struct cg *g, int cc, const struct ir_block *t, const struct ir_block *f,
                const struct ir_block *next);
void x86_trap_on_overflow(struct cg *g, const struct ir_ins *i);
void x86_flags_to_eax(struct cg *g, int fc, int floating);
void x86_sse_fmt(struct cg *g, const char *op, int t, const char *tail, const char *fmt, ...);

/* x86reg.c: register names, and the instructions written with allocated vregs. */
const char *x86_reg_name(unsigned reg, int bytes);
int x86_in_reg(const struct frame *fr, unsigned v);
int x86_is_const(const struct frame *fr, unsigned v);
const char *x86_vreg_name(const struct frame *fr, unsigned v, int bytes);
void x86_restore_saved(const struct frame *fr);
int x86_reg_instruction(const struct frame *fr, const struct ir_ins *i,
                        const struct ir_block *next);

#endif
