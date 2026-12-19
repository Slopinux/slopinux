#ifndef SLOPCC_IR_H
#define SLOPCC_IR_H

/*
 * Code generation (Stage 8 #14d, docs/slopcc/README.md §10, D-140): the analysed tree is
 * lowered one function at a time to a small three-address IR, which the x86-64 back
 * end writes as AT&T assembly text for GNU as (and later slopas, 14g).
 *
 * ir.c      building the IR (functions, blocks, virtual registers, instructions),
 *           the IR checker
 * irdump.c  the --dump-ir text form
 * cgen.c    the driver: the translation unit in source order, functions (parameters,
 *           frame objects, `main`), the refusals of 14d, output
 * lexpr.c   expressions: values, conversions, operators, calls
 * lmem.c    lvalues: addresses, loads and stores, bit-fields, block copies
 * lstmt.c   statements, switch dispatch, block-scope declarations and initializers
 * ldata.c   objects with static storage duration: initializer images, string literals
 * x86.c     instruction selection and frame layout for x86-64 (System V ABI)
 * asmout.c  the assembly text: sections, symbols, data directives
 *
 * The IR of a function: basic blocks in layout order, each a list of instructions
 * ending in one terminator (jmp, br, brcmp, ret). Values live in virtual registers
 * (vregs, numbered from 1; 0 means none), each of one IR type for its whole life; a
 * vreg may be assigned more than once (the IR is not SSA: `&&`, `||` and `?:` assign
 * their result in two blocks). Memory is addressed through frame slots (the function's
 * automatic objects), symbols (objects and functions with static storage) or a vreg
 * holding an address, each plus a constant offset.
 *
 * Integer values are kept canonical: a value of a type narrower than 32 bits is held in
 * an I32 vreg sign- or zero-extended from its width as its type's signedness says;
 * `_Bool` is 0 or 1; int and unsigned int are I32; long, long long, their unsigned
 * forms and pointers are I64. So the conversions of C are explicit extension and
 * truncation instructions, and a value received from outside (a parameter, a call's
 * result) is made canonical again first, since the ABI leaves the upper bits of narrow
 * values unspecified.
 *
 * Floating values (14e, README §13): float is F32, double F64 (IEEE binary32 and
 * binary64, computed with SSE2), long double F80 (the x87 80-bit format, computed with
 * the x87 unit). The arithmetic is add, sub, mul, fdiv and neg on them; itof and ftoi
 * convert from and to a signed I64 (truncating; the other integer types are reached
 * through ext, trunc and branches in the lowering, lexpr.c), fconv between two
 * floating types. Comparisons of floating values (setcc, brcmp) use eq ne lt le gt ge
 * with C's meaning: a NaN operand makes every one false except ne.
 *
 * Every function's IR lives in its own arena (cc_arena, capped), released when the
 * function has been written, so memory is bounded by the largest function, not by the
 * translation unit.
 */

#include <stdarg.h>

#include "sema.h"
#include "arena.h"

/* Limits (README §10 "Limits"); each exceeded one is a FILE:LINE error. */
#define IR_MEMORY        ((size_t)256 * 1024 * 1024) /* IR of one function */
#define IR_MAX_VREGS     (1u << 24)   /* virtual registers of one function */
#define IR_MAX_FRAME     ((uint64_t)1 << 30) /* frame of one function, in bytes */
#define IR_MAX_LABELS    2000000000u  /* code labels of one translation unit */
#define IR_MAX_SYMBOLS   2000000000u  /* generated data labels of one translation unit */

/* IR types. 14f adds the 128-bit integer. */
enum ir_type { IT_NONE, IT_I32, IT_I64, IT_F32, IT_F64, IT_F80 };

#define IT_FLOATING(t) ((t) == IT_F32 || (t) == IT_F64 || (t) == IT_F80)

/* The memory order of a load or store: none for an ordinary access, sequentially
 * consistent for a read or `=` of an _Atomic object (C17 6.2.6.1p9, D-200). The access
 * is one instruction of the object's whole size; 14l must neither remove, split, merge
 * nor move it across another memory access. */
enum ir_order { MO_NONE, MO_SEQ_CST };

/* Conditions of setcc and brcmp, on two operands of one type. */
enum ir_cc { CC_EQ, CC_NE, CC_LT, CC_LE, CC_GT, CC_GE, CC_ULT, CC_ULE, CC_UGT, CC_UGE };

enum ir_op {
    IR_CONST,      /* dst = imm (floating types: the value's bits, imm_hi the high 16
                      bits of an F80) */
    IR_ADDR,       /* dst(I64) = address of mem */
    IR_PARAM,      /* dst = incoming argument number imm (as passed: not canonical) */
    IR_COPY,       /* dst = a */
    IR_LOAD,       /* dst = mem: `size` bytes (1, 2, 4, 8), extended to dst's type
                      as `sign` says; a floating value: 4, 8 or 10 bytes */
    IR_STORE,      /* mem = a, its low `size` bytes (a floating value: all of it) */
    IR_ADD, IR_SUB, IR_MUL, IR_SDIV, IR_UDIV, IR_SREM, IR_UREM,
    IR_AND, IR_OR, IR_XOR,
    IR_SHL, IR_SAR, IR_SHR, /* dst = a shifted by b (b of the same type) */
    IR_NEG, IR_NOT,
    IR_SETCC,      /* dst(I32) = a cc b ? 1 : 0 */
    IR_EXT,        /* dst = a's low `size` bytes (1, 2, 4) extended as `sign` says */
    IR_TRUNC,      /* dst(I32) = a(I64)'s low 32 bits */
    IR_CALL,       /* dst (or none) = call: `sym` directly, else through vreg a */
    IR_ZERO,       /* imm bytes at mem set to zero */
    IR_COPYMEM,    /* imm bytes copied from the address in vreg b to mem */
    IR_FDIV,       /* dst = a / b, floating */
    IR_ITOF,       /* dst (floating) = a (I64, signed) */
    IR_FTOI,       /* dst (I64) = a (floating) truncated toward zero */
    IR_FCONV,      /* dst = a, another floating type (rounded to nearest) */
    /* terminators */
    IR_JMP,        /* goto t */
    IR_BR,         /* a != 0 ? t : f */
    IR_BRCMP,      /* a cc b ? t : f */
    IR_RET,        /* return a (or nothing) */
    IR_OP_COUNT
};

/* Where a memory operand's address comes from. */
enum ir_base { MB_NOBASE, MB_FRAME, MB_SYMBOL, MB_REG };

struct ir_sym {
    const char *name;
    unsigned char is_func;
    unsigned char is_tls;    /* a thread-local object: addressed from %fs, not %rip */
};

struct ir_mem {
    unsigned char base;      /* enum ir_base */
    unsigned v;              /* MB_FRAME: slot number, MB_REG: the vreg */
    struct ir_sym *sym;      /* MB_SYMBOL */
    int64_t off;             /* constant offset; |off| < 2^24 for MB_SYMBOL (the small
                                code model's limit), < 2^31 otherwise */
};

struct ir_block;

struct ir_ins {
    struct ir_ins *next;
    unsigned short op;       /* enum ir_op */
    unsigned char type;      /* enum ir_type of the result, or of the operands of
                                setcc, brcmp, store and ret */
    unsigned char size;      /* load, store, ext: bytes */
    unsigned char sign;      /* load, ext: sign extension (else zero extension) */
    unsigned char cc;        /* setcc, brcmp: enum ir_cc */
    unsigned char is_volatile; /* load, store: a volatile access (14l keeps it) */
    unsigned short imm_hi;   /* const of an F80: sign and exponent */
    unsigned char order;     /* load, store: enum ir_order */
    unsigned dst, a, b;      /* vregs (0: none) */
    int64_t imm;
    struct ir_mem mem;
    struct ir_sym *sym;      /* call: direct target */
    unsigned *args;          /* call: argument vregs, in order */
    unsigned nargs;
    struct ir_block *t, *f;  /* branch targets */
    const char *file;        /* source location (diagnostics, 14k trap messages) */
    unsigned line;
};

struct ir_block {
    struct ir_block *next;   /* layout order */
    unsigned id;             /* label number, unique in the translation unit */
    struct ir_ins *head, *tail;
};

/* A frame object: an automatic object, a parameter's home, a temporary. */
struct ir_slot {
    uint64_t size, align;
    const char *name;        /* the declaration's name, for the dump (or NULL) */
    int64_t frame_off;       /* x86.c: offset from %rbp */
};

struct ir_func {
    struct ir_sym *sym;
    unsigned char global;    /* external linkage */
    unsigned nparams;
    unsigned char *ptype;    /* IR type of each parameter as passed (the ABI's class) */
    unsigned char *vtype;    /* type of each vreg (index 0 unused) */
    unsigned nvregs, capvregs;
    struct ir_slot *slots;
    unsigned nslots, capslots;
    struct ir_block *blocks, *last;
    struct ir_block *cur;    /* where instructions are appended (NULL: unreachable) */
    const char *file;        /* the definition */
    unsigned line;
};

/* Static data (ldata.c): an object's contents in order. */
enum ir_item_kind { DI_BYTES, DI_ZERO, DI_ADDR };

struct ir_item {
    struct ir_item *next;
    unsigned char kind;
    uint64_t size;           /* DI_BYTES, DI_ZERO: bytes; DI_ADDR: 8 */
    const unsigned char *bytes;
    struct ir_sym *sym;      /* DI_ADDR: symbol + addend */
    int64_t addend;
};

enum ir_section { SEC_TEXT, SEC_DATA, SEC_RODATA, SEC_BSS, SEC_TDATA, SEC_TBSS };

struct ir_data {
    struct ir_sym *sym;
    unsigned char global;    /* external linkage */
    unsigned char section;   /* enum ir_section */
    uint64_t size, align;
    struct ir_item *items;   /* NULL in .bss and .tbss */
};

/* The code generator's state for one translation unit (cgen.c). */
struct cg {
    struct sema *s;
    struct pp *pp;
    struct cc_arena arena;   /* the current function's IR */
    int emit;                /* pass 2: write text (pass 1 only finds the errors) */
    int dump_ir;             /* write the IR instead of assembly */
    int failed;              /* an error was reported in the current item: stop it */
    struct ir_func *fn;      /* the function being lowered */
    struct decl *fdecl;
    struct type *ret;        /* its return type */
    unsigned gen;            /* items lowered so far (decl->cg_gen, node->cg_gen) */
    unsigned pass_gen;       /* gen at the start of this pass: marks what it emitted */
    int errors;              /* an error was reported in the translation unit */
    const char *lfile;       /* the location new instructions get */
    unsigned lline;
    unsigned labels;         /* code labels used so far in the translation unit */
    unsigned symbols;        /* generated data labels so far */
    struct ir_data **pending;/* static data found in the function, written after it */
    size_t npending, cappending;
    /* statements (lstmt.c) */
    struct ir_block *brk, *cont;
    struct sw_lower *sw;
    /* output (asmout.c) */
    struct cc_buf *out;
    int (*flush)(void *ctx, const char *data, size_t len);
    void *ctx;
    int write_failed;
    int section;             /* the current section, -1 before the first */
    size_t max_name;         /* the longest symbol name (pass 1 finds it) */
    struct cc_buf scratch;   /* a memory operand too long for its caller's buffer */
};

/* ir.c */
void *ir_alloc(struct cg *g, size_t size);
struct ir_func *ir_new_func(struct cg *g, struct ir_sym *sym, const char *file, unsigned line);
unsigned ir_vreg(struct cg *g, int type);
unsigned ir_slot(struct cg *g, uint64_t size, uint64_t align, const char *name);
struct ir_block *ir_block(struct cg *g);
void ir_place(struct cg *g, struct ir_block *b);
struct ir_ins *ir_ins(struct cg *g, int op, int type);
int ir_terminated(const struct cg *g);
void ir_jmp(struct cg *g, struct ir_block *to);
unsigned ir_const(struct cg *g, int type, int64_t value);
unsigned ir_fconst(struct cg *g, int type, uint64_t lo, uint64_t hi);
unsigned ir_binop(struct cg *g, int op, int type, unsigned a, unsigned b);
unsigned ir_unop(struct cg *g, int op, int type, unsigned a);
unsigned ir_setcc(struct cg *g, int cc, unsigned a, unsigned b);
void ir_brcmp(struct cg *g, int cc, unsigned a, unsigned b, struct ir_block *t,
              struct ir_block *f);
void ir_br(struct cg *g, unsigned a, struct ir_block *t, struct ir_block *f);
unsigned ir_ext(struct cg *g, int type, unsigned a, int size, int sign);
unsigned ir_trunc(struct cg *g, unsigned a);
unsigned ir_load(struct cg *g, int type, const struct ir_mem *m, int size, int sign,
                 int vol);
void ir_store(struct cg *g, const struct ir_mem *m, unsigned v, int size, int vol);
unsigned ir_atomic_load(struct cg *g, int type, const struct ir_mem *m, int size, int sign,
                        int vol, int order);
void ir_atomic_store(struct cg *g, const struct ir_mem *m, unsigned v, int size, int vol,
                     int order);
unsigned ir_addr(struct cg *g, const struct ir_mem *m);
void ir_copy_to(struct cg *g, unsigned dst, unsigned src);
struct ir_sym *ir_sym(struct cg *g, const char *name, int is_func, int persistent);
struct ir_sym *ir_gen_sym(struct cg *g, const char *prefix, int persistent);
int ir_check(struct cg *g, struct ir_func *f);
int ir_type_of(const struct cg *g, unsigned v);
void ir_located(struct cg *g, const char *file, unsigned line);
const char *ir_op_name(int op);
const char *ir_cc_name(int cc);

/* cgen.c */
int cc_codegen(struct sema *s, int dump_ir, struct cc_buf *out,
               int (*flush)(void *ctx, const char *data, size_t len), void *ctx);
void cg_error(struct cg *g, const char *file, unsigned line, const char *fmt, ...);
void cg_unsupported(struct cg *g, const char *file, unsigned line, const char *what);
int cg_ir_type(struct cg *g, const struct type *t, const char *file, unsigned line);
uint64_t cg_size(const struct type *t);
int cg_value_size(const struct type *t);
uint64_t cg_object_align(const struct decl *d, const struct type *t);
int cg_auto_object(struct cg *g, const struct decl *d, const struct type *t,
                   const char *file, unsigned line);
struct ir_sym *cg_block_static(struct cg *g, struct decl *d);
struct ir_sym *cg_decl_sym(struct cg *g, struct decl *d);
struct ir_sym *cg_compound_sym(struct cg *g, struct decl *d);
void cg_pending(struct cg *g, struct ir_data *d);
int cg_check_func_type(struct cg *g, const struct type *ft, const char *file,
                       unsigned line, int calling);

/* lexpr.c */
unsigned lower_rvalue(struct cg *g, struct node *e);
void lower_effect(struct cg *g, struct node *e);
void lower_cond(struct cg *g, struct node *e, struct ir_block *t, struct ir_block *f);
unsigned lower_convert(struct cg *g, unsigned v, const struct type *from,
                       const struct type *to);
unsigned lower_canonical(struct cg *g, unsigned v, const struct type *t);
int64_t const_i64(const struct node *e);
int is_folded(const struct node *e);
unsigned lower_assign(struct cg *g, struct node *e);
unsigned lower_conditional(struct cg *g, struct node *e);

/* lmem.c: an lvalue's location */
struct lval {
    struct ir_mem mem;       /* the object (bit-fields: the byte holding the first bit) */
    struct type *type;       /* its type, qualified */
    struct decl *field;      /* a bit-field member, else NULL */
};

int lower_lvalue(struct cg *g, struct node *e, struct lval *lv);
unsigned lower_address(struct cg *g, struct node *e);
unsigned lower_load(struct cg *g, const struct lval *lv);
unsigned lower_store(struct cg *g, const struct lval *lv, unsigned v);
void lower_mem_offset(struct cg *g, struct ir_mem *m, int64_t off);
void lower_copy(struct cg *g, const struct ir_mem *dst, unsigned src_addr, uint64_t size);
void lower_zero(struct cg *g, const struct ir_mem *dst, uint64_t size);
unsigned lower_struct_value(struct cg *g, struct node *e);
void mem_of_vreg(struct ir_mem *m, unsigned v);
unsigned bitfield_load(struct cg *g, const struct ir_mem *m, unsigned bit, unsigned width,
                       int sign, int vol);
unsigned bitfield_store(struct cg *g, const struct ir_mem *m, unsigned bit, unsigned width,
                        int sign, unsigned v, int vol);

/* lstmt.c */
void lower_stmt(struct cg *g, struct node *n);
void lower_local_decl(struct cg *g, struct decl *d);
void lower_auto_init(struct cg *g, const struct ir_mem *obj, struct decl *d,
                     const struct type *t);

/* ldata.c */
struct ir_data *data_object(struct cg *g, struct decl *d, struct ir_sym *sym,
                            const struct type *t, int global, uint64_t min_align);
struct ir_sym *data_string(struct cg *g, const struct node *str, uint64_t size);
int string_unit_size(const struct strlit *str);

/* x86.c */
int x86_frame(struct cg *g, struct ir_func *f);
void x86_function(struct cg *g, struct ir_func *f);

/* irdump.c */
void dump_function(struct cg *g, struct ir_func *f);
void dump_data(struct cg *g, const struct ir_data *d);

/* asmout.c */
void out_put(struct cg *g, const char *s, size_t n);
void out_str(struct cg *g, const char *s);
void out_fmt(struct cg *g, const char *fmt, ...);
void out_vfmt(struct cg *g, const char *fmt, va_list ap);
int out_room(struct cg *g, struct cc_buf *b, size_t n);
int out_prepare(struct cg *g);
void out_section(struct cg *g, int section);
void out_data(struct cg *g, const struct ir_data *d);
void out_symbol_head(struct cg *g, const struct ir_sym *sym, int global, int is_func);
void out_drain(struct cg *g);

#endif
