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
 * l128.c    __int128 operations lowered to operations on 64-bit halves (14f)
 * abi.c     the System V classification of aggregates passed by value (14f)
 * lbuiltin.c the __builtin_* calls other than the floating ones, va_arg (14f)
 * lasm.c    __asm__ statements (14f)
 * lcheck.c  the checks that trap on undefined behaviour (14k, README §16)
 * opt.c     the optimiser's driver and the IR walks it shares with ra.c (14l, README §18)
 * ofold.c   constant folding and propagation (14l)
 * odce.c    dead-code elimination (14l)
 * opromote.c scalar frame slots promoted to vregs, copy coalescing (14l, part of
 *           register allocation)
 * ra.c      register allocation: liveness, linear scan (14l)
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

/* Copies of a constant size up to this many bytes (structure copies and
 * __builtin_memcpy) are written as loads and stores of 8, 4, 2 and 1 bytes, larger
 * ones as rep movsb (D-144 choice 15, the agent's choice awaiting the owners). */
#define IR_SMALL_COPY    16

/* IR types. I128 (14f, README §14) is __int128 and unsigned __int128: it is only
 * loaded, stored, copied, passed and returned as a whole; every operation on it is
 * lowered to I64 operations on its halves (l128.c), joined by pair, hi and trunc. */
enum ir_type { IT_NONE, IT_I32, IT_I64, IT_F32, IT_F64, IT_F80, IT_I128 };

#define IT_FLOATING(t) ((t) == IT_F32 || (t) == IT_F64 || (t) == IT_F80)

/* The memory order of a load, store, xchg, xadd or cmpxchg: none for an ordinary
 * access, sequentially consistent for a read or `=` of an _Atomic object (C17
 * 6.2.6.1p9, D-200), the order the source names for an __atomic_* builtin. The access
 * is one instruction of the object's whole size; 14l must neither remove, split nor
 * merge it, and may move no other memory access across it that its order keeps in
 * place (README §14 "Atomic builtins"). */
enum ir_order { MO_NONE, MO_RELAXED, MO_ACQUIRE, MO_RELEASE, MO_ACQ_REL, MO_SEQ_CST };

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
    IR_COPYMEM,    /* imm bytes copied from the address in vreg b to mem; up to
                    * IR_SMALL_COPY bytes as loads and stores, more with rep movsb */
    IR_FDIV,       /* dst = a / b, floating */
    IR_ITOF,       /* dst (floating) = a (I64, signed) */
    IR_FTOI,       /* dst (I64) = a (floating) truncated toward zero */
    IR_FCONV,      /* dst = a, another floating type (rounded to nearest) */
    /* 14f (README §14) */
    IR_PAIR,       /* dst(I128) = a(I64) as the low half, b(I64) as the high half */
    IR_HI,         /* dst(I64) = the high half of a(I128) (trunc gives the low one) */
    IR_UMULW,      /* dst(I128) = a(I64) * b(I64), the full unsigned product */
    IR_CLZ,        /* dst(I32) = leading zero bits of a (I32 or I64, not 0) */
    IR_CTZ,        /* dst(I32) = trailing zero bits of a (I32 or I64, not 0) */
    IR_BSWAP,      /* dst = a with its 4 or 8 bytes reversed (I32 or I64) */
    IR_COPYN,      /* c (I64) bytes copied from the address in b to mem (c may be 0) */
    IR_VASTART,    /* the va_list at the address in a set up for this function's
                      variable arguments (System V ABI 3.5.7) */
    IR_ASM,        /* an __asm__ statement (asm: its operands, already in vregs) */
    /* the thread features (D-200, README §14): each of the three read-modify-write
     * operations is one locked instruction on `size` bytes of mem; dst is the old
     * value, extended to dst's type as `sign` says (as for a load) */
    IR_XCHG,       /* dst = mem, mem = a */
    IR_XADD,       /* dst = mem, mem = mem + a */
    IR_CMPXCHG,    /* dst = mem; if it was a, mem = b */
    IR_THREADPTR,  /* dst(I64) = the thread pointer */
    IR_TRAP,       /* stops the program (ud2): __builtin_trap, or undefined behaviour was
                      about to happen (14k, as GCC's -fsanitize-trap). Not a terminator
                      (D-144 choice 26), but a block may end in it: a function's trap
                      block holds nothing else */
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

/*
 * The System V classification of a structure or union passed or returned by value
 * (ABI 3.2.3; abi.c). An aggregate of more than 16 bytes, with an unaligned member or
 * with a MEMORY eightbyte is passed and returned in memory; one of class X87/X87UP (a
 * long double alone) is passed in memory and returned in %st0; any other has one or
 * two eightbytes, each INTEGER (the next integer register), SSE (the next %xmm
 * register) or NONE (only padding: no register).
 */
enum { AC_NONE, AC_INT, AC_SSE };

struct ir_agg {
    uint64_t size, align;
    unsigned char memory;      /* passed in memory */
    unsigned char ret_memory;  /* returned in memory: the caller passes the address in
                                  %rdi (the hidden first argument), %rax returns it */
    unsigned char ret_x87;     /* returned in %st0 */
    unsigned char n;           /* eightbytes when in registers: 1 or 2 */
    unsigned char cls[2];      /* AC_NONE, AC_INT, AC_SSE */
};

/* An argument of a call that is an aggregate (NULL cls: a scalar in args[k]). */
struct ir_callagg {
    const struct ir_agg *cls;
    unsigned slot;             /* in registers: a frame slot holding the value, padded
                                  to whole eightbytes (args[k] is 0); in memory: 0, and
                                  args[k] holds its address */
};

/* One operand of an __asm__ statement (IR_ASM; lstmt.c, x86.c). */
enum { AO_REG, AO_XMM, AO_X87, AO_MEM };

struct ir_asmop {
    unsigned char kind;        /* AO_* */
    unsigned char reg;         /* AO_REG: the register (x86.c's numbering), AO_XMM: N */
    unsigned char out;         /* an output (its value in dst after the statement) */
    unsigned char in;          /* an input (its value in v before the statement) */
    unsigned char size;        /* bytes of the value (1, 2, 4, 8; a floating type's) */
    unsigned char ftype;       /* AO_XMM, AO_X87: the IR type of the value */
    unsigned v, dst;           /* input and output vregs */
    struct ir_mem mem;         /* AO_MEM: the object */
};

struct ir_asm {
    const char *text;          /* the template with each %N, %[name] and %% already
                                  resolved into operand indexes: '\1' N marks one */
    size_t len;
    struct ir_asmop *ops;
    unsigned nops;
};

struct ir_ins {
    struct ir_ins *next;
    unsigned short op;       /* enum ir_op */
    unsigned char type;      /* enum ir_type of the result, or of the operands of
                                setcc, brcmp, store and ret */
    unsigned char size;      /* load, store, ext: bytes */
    unsigned char sign;      /* load, ext: sign extension (else zero extension) */
    unsigned char cc;        /* setcc, brcmp: enum ir_cc */
    unsigned char is_volatile; /* load, store, copymem, xchg, xadd, cmpxchg: a volatile
                                access (14l keeps it) */
    unsigned char trapv;     /* add, sub, mul, neg of I32 or I64 (14k): jump to t, the
                                function's trap block, when the signed result overflows */
    unsigned short imm_hi;   /* const of an F80: sign and exponent */
    unsigned char order;     /* load, store, xchg, xadd, cmpxchg: enum ir_order */
    unsigned char fail_order; /* cmpxchg: the order when mem was not a */
    unsigned dst, a, b, c;   /* vregs (0: none) */
    int64_t imm;
    struct ir_mem mem;
    struct ir_sym *sym;      /* call: direct target */
    unsigned *args;          /* call: argument vregs, in order */
    unsigned nargs;
    struct ir_callagg *aggs; /* call: per argument, NULL if none is an aggregate */
    const struct ir_agg *agg;/* param, ret, call result: an aggregate in registers or
                                %st0, at mem (a frame slot padded to eightbytes) */
    struct ir_asm *asm_;     /* asm */
    struct ir_block *t, *f;  /* branch targets; trapv: the trap block */
    const char *file;        /* source location (diagnostics) */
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
    unsigned incoming;       /* 1 + N: parameter N, an aggregate passed in memory,
                                which lives where the caller put it (x86.c) */
    unsigned promoted;       /* the vreg it became (opromote.c, 14l): no frame space */
};

/* Where register allocation (ra.c, 14l) put a vreg: in its frame home, nowhere (a
 * constant, written into each instruction that uses it), or in a register (RL_REG + the
 * register's number, x86.c's numbering: X86_* below). */
enum { RL_HOME, RL_CONST, RL_REG };

/* x86.c's register numbers: the scratch registers first (as lasm.c numbers them), then
 * the callee-saved ones. */
enum { X86_RAX, X86_RCX, X86_RDX, X86_RSI, X86_RDI, X86_R8, X86_R9, X86_R10, X86_R11,
       X86_RBX, X86_R12, X86_R13, X86_R14, X86_R15, X86_NREGS };

struct ir_func {
    struct ir_sym *sym;
    unsigned char global;    /* external linkage */
    unsigned nparams;
    unsigned char *ptype;    /* IR type of each parameter as passed (the ABI's class);
                                IT_NONE for an aggregate */
    const struct ir_agg **pagg; /* each parameter's aggregate class, or NULL */
    unsigned char variadic;  /* has `...`: the register save area is written */
    unsigned va_slot;        /* variadic: the register save area (176 bytes) */
    unsigned char *vtype;    /* type of each vreg (index 0 unused) */
    unsigned nvregs, capvregs;
    struct ir_slot *slots;
    unsigned nslots, capslots;
    struct ir_block *blocks, *last;
    struct ir_block *cur;    /* where instructions are appended (NULL: unreachable) */
    const char *file;        /* the definition */
    unsigned line;
    /* register allocation (ra.c, 14l); NULL loc: none, every vreg in its home */
    unsigned char *loc;      /* per vreg: RL_HOME, RL_CONST or RL_REG + register */
    int64_t *cval;           /* per vreg: an RL_CONST vreg's value */
    unsigned *hidx;          /* per vreg: an RL_HOME vreg's home number (1, 2, ...) */
    unsigned nhomes;         /* homes used; home nhomes + 1 is the scratch home */
    unsigned saved;          /* bit r set: callee-saved register r is used (saved and
                                restored) */
    unsigned char has_asm;   /* an __asm__ statement: no register allocation */
    unsigned char scratch;   /* after allocation: the scratch home is needed (an ftoi of a
                                long double) */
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
    unsigned sanitize;       /* SAN_UNDEFINED, SAN_FLOAT_CAST: the checks that trap (14k) */
    unsigned opt;            /* OPT_*: the transformations of -O1 (14l) */
    int failed;              /* an error was reported in the current item: stop it */
    struct ir_func *fn;      /* the function being lowered */
    struct decl *fdecl;
    struct type *ret;        /* its return type */
    struct ir_agg ret_agg;   /* a structure or union returned by value: its class */
    unsigned sret_slot;      /* returned in memory: the slot holding the address */
    unsigned gen;            /* items lowered so far (decl->cg_gen, node->cg_gen) */
    unsigned pass_gen;       /* gen at the start of this pass: marks what it emitted */
    int errors;              /* an error was reported in the translation unit */
    const char *lfile;       /* the location new instructions get */
    unsigned lline;
    unsigned labels;         /* code labels used so far in the translation unit */
    unsigned symbols;        /* generated data labels so far */
    struct ir_data **pending;/* static data found in the function, written after it */
    size_t npending, cappending;
    /* the checks (14k, lcheck.c) */
    struct ir_block *trap;   /* the current function's trap block (NULL: none yet) */
    struct node *addr_node;  /* the lvalue being lowered for its address only (the
                                operand of unary &, an array that decays): no access */
    unsigned char unchecked; /* lowering an address constant from a constant pointer
                                (lmem.c address_constant): no check */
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

/* opt.c: the driver, and the walks over an instruction's operands */
void opt_function(struct cg *g, struct ir_func *f);
typedef void (*ir_use_fn)(void *ctx, struct ir_ins *i, unsigned *use);
void ir_for_uses(struct ir_ins *i, ir_use_fn fn, void *ctx);
void ir_for_defs(struct ir_ins *i, ir_use_fn fn, void *ctx);
void ir_successors(const struct ir_ins *t, struct ir_block **s, unsigned *n);

/* the per-function counts the passes share (opt.c) */
struct vinfo {
    unsigned *ndef;          /* definitions of each vreg */
    unsigned *nuse;          /* uses of each vreg */
    struct ir_ins **def;     /* the definition of a vreg with exactly one */
};
int opt_count(struct cg *g, struct ir_func *f, struct vinfo *vi);
#define IR_DEAD IR_OP_COUNT  /* a removed instruction until opt_sweep() unlinks it */
void opt_sweep(struct ir_func *f);

/* ofold.c, odce.c, opromote.c, ra.c */
int opt_fold(struct cg *g, struct ir_func *f);
int opt_dce(struct cg *g, struct ir_func *f);
int opt_promote(struct cg *g, struct ir_func *f);
int opt_coalesce(struct cg *g, struct ir_func *f);
int ra_allocate(struct cg *g, struct ir_func *f);

/* cgen.c (cc_codegen() is declared in cc.h) */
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
unsigned lower_convert_tested(struct cg *g, unsigned v, const struct type *from,
                              const struct type *to);
unsigned lower_canonical(struct cg *g, unsigned v, const struct type *t);
int64_t const_i64(const struct node *e);
int is_folded(const struct node *e);
unsigned lower_assign(struct cg *g, struct node *e);
unsigned lower_conditional(struct cg *g, struct node *e);
unsigned lower_struct_call(struct cg *g, struct node *e);

/* lmem.c: an lvalue's location */
struct lval {
    struct ir_mem mem;       /* the object (bit-fields: the byte holding the first bit) */
    struct type *type;       /* its type, qualified */
    struct decl *field;      /* a bit-field member, else NULL */
    unsigned char in_object; /* 14k: mem is a register address inside a declared object
                                (an element of a declared array): its members need no
                                wrap-around test */
};

int lower_lvalue(struct cg *g, struct node *e, struct lval *lv);
unsigned lower_address(struct cg *g, struct node *e);
unsigned lower_load(struct cg *g, const struct lval *lv);
unsigned lower_store(struct cg *g, const struct lval *lv, unsigned v);
void lower_mem_offset(struct cg *g, struct ir_mem *m, int64_t off);
void lower_copy(struct cg *g, const struct ir_mem *dst, unsigned src_addr, uint64_t size);
void lower_copy_vol(struct cg *g, const struct ir_mem *dst, unsigned src_addr, uint64_t size,
                    int vol);
int lower_is_volatile(const struct type *t);
void lower_zero(struct cg *g, const struct ir_mem *dst, uint64_t size);
unsigned lower_struct_value(struct cg *g, struct node *e);
unsigned lower_snapshot(struct cg *g, unsigned src, const struct type *t);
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

/* abi.c */
int abi_classify(struct cg *g, const struct type *t, struct ir_agg *out, const char *file,
                 unsigned line);
uint64_t abi_padded(const struct ir_agg *a);

/* l128.c (ir.c calls these for every operation on an I128 value) */
unsigned l128_const(struct cg *g, uint64_t lo, uint64_t hi);
unsigned l128_lo(struct cg *g, unsigned v);
unsigned l128_hi(struct cg *g, unsigned v);
unsigned l128_pair(struct cg *g, unsigned lo, unsigned hi);
unsigned l128_from(struct cg *g, unsigned v, int sign);
unsigned l128_binop(struct cg *g, int op, unsigned a, unsigned b);
unsigned l128_unop(struct cg *g, int op, unsigned a);
unsigned l128_setcc(struct cg *g, int cc, unsigned a, unsigned b);
void l128_brcmp(struct cg *g, int cc, unsigned a, unsigned b, struct ir_block *t,
                struct ir_block *f);
unsigned l128_to_float(struct cg *g, unsigned v, int sign, int tt);
unsigned l128_from_float(struct cg *g, unsigned v, int sign);

/* lasm.c */
void lower_asm(struct cg *g, struct node *n);
void refuse_asm_char(struct cg *g, struct node *n, uint32_t c);
const char *asm_reg_name(unsigned reg, unsigned size);

/* lbuiltin.c */
unsigned lower_builtin(struct cg *g, struct node *e);
unsigned lower_va_arg(struct cg *g, struct node *e);

/* lcheck.c (14k): each check continues where the operation is defined and branches to
 * the function's trap block where it is not */
int chk_on(const struct cg *g, unsigned what);
void chk_require(struct cg *g, int cc, unsigned a, unsigned b);
void chk_trap_here(struct cg *g);
void chk_finish(struct cg *g);
unsigned chk_signed_op(struct cg *g, int op, int it, unsigned a, unsigned b);
void chk_divide(struct cg *g, int op, unsigned a, unsigned b);
void chk_shift(struct cg *g, int op, int it, unsigned a, unsigned count,
               const struct type *ct, const struct node *cn, int left_signed);
void chk_float_range(struct cg *g, unsigned v, unsigned bits, int is_signed);
void chk_float_to_int(struct cg *g, unsigned v, const struct type *to);
unsigned chk_field_value(struct cg *g, struct node *x, const struct type *ft, unsigned width);
void chk_deref(struct cg *g, unsigned p, const struct type *t);
void chk_bool(struct cg *g, unsigned v);
unsigned chk_ptr_add(struct cg *g, unsigned p, unsigned off, int sign);
void chk_index(struct cg *g, unsigned i, const struct type *it, uint64_t n, int lenient);
int chk_flexible(const struct node *a);

/* x86.c */
int x86_frame(struct cg *g, struct ir_func *f);
void x86_function(struct cg *g, struct ir_func *f);

/* irdump.c */
void dump_function(struct cg *g, struct ir_func *f);
void dump_data(struct cg *g, const struct ir_data *d);
void dump_file_asm(struct cg *g, const struct strlit *s);

/* asmout.c */
void out_put(struct cg *g, const char *s, size_t n);
void out_str(struct cg *g, const char *s);
void out_fmt(struct cg *g, const char *fmt, ...);
void out_vfmt(struct cg *g, const char *fmt, va_list ap);
int out_room(struct cg *g, struct cc_buf *b, size_t n);
int out_prepare(struct cg *g);
void out_section(struct cg *g, int section);
void out_data(struct cg *g, const struct ir_data *d);
void out_file_asm(struct cg *g, const struct strlit *s);
void out_symbol_head(struct cg *g, const struct ir_sym *sym, int global, int is_func);
void out_drain(struct cg *g);

#endif
