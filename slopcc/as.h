#ifndef SLOPCC_AS_H
#define SLOPCC_AS_H

/*
 * slopas, the Slopinux assembler (Stage 8 #14g, D-142, docs/slopcc/README.md §11).
 *
 * It reads GNU `as` AT&T syntax for x86-64 -- the subset that GCC emits for
 * Slopinux's C sources and that sloplibc's .S files use (the survey in the README)
 * -- and writes an ELF64 relocatable object with the same section contents, symbols
 * and relocations as GNU `as`. Everything outside that subset is refused with a
 * FILE:LINE diagnostic, never assembled differently.
 *
 * Structure: the input is parsed statement by statement (asparse.c, asdir.c,
 * asinsn.c); bytes go into the current section, and everything whose size or value is
 * not known yet becomes a variable item (a relaxable jump or an alignment, aslayout.c)
 * or a fixup (a field to fill in or relocate after layout). After the last line,
 * aslayout.c relaxes the jumps to a fixed point, computes every address, resolves
 * the fixups into bytes or relocations and asobj.c writes the object.
 *
 * Memory: everything comes from one capped arena (AS_ARENA_LIMIT); the limits below
 * bound every input-controlled size, so a hostile input ends with a diagnostic.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "arena.h"

/* Limits (each reached by an input gives a located error; README §11 "Limits"). */
#define AS_ARENA_LIMIT (1024u * 1024u * 1024u) /* all memory of one run */
#define AS_MAX_INPUT (64u * 1024u * 1024u)     /* input file */
#define AS_MAX_SECTIONS 4000u                  /* sections (ELF needs < 0xff00 with .rela) */
#define AS_SEC_HASH 8192u                      /* section name hash slots (> 2 x sections) */
#define AS_MAX_SECTION_SIZE (256u * 1024u * 1024u) /* bytes of one section, and of all */
#define AS_MAX_SYMBOLS 2000000u                /* symbols, labels included */
#define AS_MAX_EXPR_DEPTH 64                   /* nesting of expressions */
#define AS_MAX_ERRORS 20                       /* then stop */
#define AS_MAX_ALIGN 28                        /* .p2align 28 = 256 MiB */
#define AS_MAX_RELAX_WORK 400000000u           /* item evaluations of branch relaxation */
#define AS_MAX_EQU_DEPTH 64                    /* chain of .set symbols */
#define AS_MAX_PUSHED 64u                      /* nesting of .pushsection */

/* Growable array in blocks: elements never move, the block table doubles. Block k
 * holds 8 << k elements up to AS_VEC_BLOCK, so a short array takes little memory. */
#define AS_VEC_FIRST_SHIFT 3u /* 8 elements in the first block */
#define AS_VEC_STEPS 7u       /* blocks that double before the size is fixed */
#define AS_VEC_BLOCK (1u << (AS_VEC_FIRST_SHIFT + AS_VEC_STEPS)) /* 1024 */
struct as_vec {
    unsigned char **blocks;
    size_t nblocks;
    size_t capblocks;
    size_t count;
    size_t esize;
};

/* Byte buffer in chunks (section contents, strings): chunk k holds 64 << k bytes up
 * to AS_CHUNK, so a short string takes little memory; chunks never move. */
#define AS_CHUNK_FIRST_SHIFT 6u /* 64 bytes in the first chunk */
#define AS_CHUNK_STEPS 10u      /* chunks that double before the size is fixed */
#define AS_CHUNK (1u << (AS_CHUNK_FIRST_SHIFT + AS_CHUNK_STEPS)) /* 65536 */
struct as_bytes {
    struct as_vec chunks; /* of unsigned char * */
    uint64_t len;
};

struct as_sym;

/* Relocation operators ("ELF Handling For Thread-Local Storage"). */
enum { OP_NONE, OP_TPOFF, OP_GOTTPOFF, OP_DTPOFF, OP_COUNT };

/* An expression value: add - sub + c. Either symbol may be NULL. With a relocation
 * operator (`add@tpoff + c`) there is no `sub`. */
struct as_value {
    struct as_sym *add;
    struct as_sym *sub;
    int64_t c;
    unsigned char op; /* OP_* */
};

/* A position in a section: `fixed` bytes of fixed content and `nvar` variable items
 * before it. Its address is fixed + (sizes of the first nvar items). */
struct as_pos {
    uint32_t sec;
    uint32_t nvar;
    uint64_t fixed;
};

enum { SK_UNDEF, SK_LABEL, SK_EQU, SK_ABS, SK_COMMON };
enum { BIND_NONE, BIND_LOCAL, BIND_GLOBAL, BIND_WEAK };

struct as_sym {
    const char *name;   /* NUL-terminated */
    size_t len;         /* 0: a numeric label or a `.` position, whose name is GNU as's */
    struct as_sym *hnext;
    unsigned char kind; /* SK_* */
    unsigned char bind; /* BIND_* given by .globl, .weak, .local */
    unsigned char type; /* STT_* from .type or copied by .set, or 0xff for none */
    unsigned char own_type; /* .type named it */
    unsigned char own_size; /* .size named it */
    unsigned char vis;  /* STV_* */
    unsigned char temp; /* .L name, numeric label or `.`: not written unless kept */
    unsigned char kept; /* a relocation refers to it by name */
    unsigned char is_section;
    unsigned char has_size;
    unsigned char referenced; /* used in an expression */
    unsigned char tls;  /* undefined and used with a TLS operator: STT_TLS */
    unsigned char placed; /* it has its place in the symbol table (as_sym_place) */
    unsigned char on_label; /* SK_EQU: set to a label defined before */
    unsigned char late;  /* SK_EQU: takes type and size from its target at the end too */
    unsigned line;      /* line of the definition, or of the first use */
    struct as_pos pos;  /* SK_LABEL */
    struct as_value equ; /* SK_EQU: the value it stands for */
    int64_t absval;     /* SK_ABS */
    uint64_t csize, calign; /* SK_COMMON */
    struct as_value size; /* .size expression */
    unsigned size_line;
    uint32_t secidx;    /* is_section: the section */
    uint32_t elf_index; /* index in .symtab, 0 if not written */
};

/* Variable items. */
enum { IT_JMP, IT_JCC, IT_ALIGN };

struct as_item {
    uint64_t fixed;     /* fixed bytes of the section before the item */
    unsigned char kind;
    unsigned char cc;   /* IT_JCC: condition code */
    unsigned char big;  /* jump: near form (or not resolvable here) */
    unsigned char local; /* jump: target resolved in this section */
    unsigned char p2;   /* IT_ALIGN: log2 of the alignment */
    unsigned char fill_nop; /* IT_ALIGN: NOP padding (else `fill`) */
    unsigned char after_data; /* IT_ALIGN: data came last (NOP padding starts with 0x90) */
    unsigned char fill;
    uint32_t max;       /* IT_ALIGN: most bytes to skip (0: no limit) */
    unsigned line;
    struct as_value target; /* jump */
    uint64_t size;      /* current size */
    uint64_t addr;      /* current address */
};

/* Fixup kinds. */
enum {
    FK_DATA,   /* absolute field of 1, 2, 4 or 8 bytes, R_X86_64_8/16/32/64 */
    FK_S32,    /* absolute sign-extended 32-bit field, R_X86_64_32S */
    FK_PC32,   /* PC-relative 32-bit field, R_X86_64_PC32 */
    FK_BRANCH, /* call/jmp/jcc target: PC32 against a section, PLT32 against a symbol */
    FK_TPOFF,  /* sign-extended 32-bit offset from the thread pointer, R_X86_64_TPOFF32 */
    FK_GOTTPOFF, /* PC-relative 32-bit field: the GOT slot with it, R_X86_64_GOTTPOFF */
    FK_DTPOFF  /* .quad: offset in the module's TLS block, R_X86_64_DTPOFF64 */
};

struct as_fix {
    struct as_pos pos;  /* the field */
    unsigned char size;
    unsigned char kind;
    unsigned char jump; /* of a jump item */
    unsigned char fwd;  /* the target of a call was not yet a label, or was global or weak */
    unsigned char signed_range; /* FK_DATA: the field holds a signed value (imm of a q op) */
    int64_t pcadj;      /* PC-relative: bytes from the field to the end of the instruction */
    struct as_value val;
    unsigned line;
};

struct as_sec {
    const char *name;
    uint32_t type;
    uint64_t flags;
    uint64_t entsize;
    uint64_t align;
    struct as_bytes data; /* fixed content (empty for SHT_NOBITS) */
    uint64_t fixed;     /* fixed bytes so far (also for SHT_NOBITS) */
    struct as_vec items; /* struct as_item */
    struct as_vec fixes; /* struct as_fix, in creation order */
    unsigned char last_data; /* the last thing emitted was data, not an instruction */
    unsigned char any_insn;
    struct as_sym *sym;  /* section symbol (written only if a relocation uses it) */
    uint64_t *prefix;    /* layout: address of item i is prefix[i] + fixed offset */
    uint64_t size;       /* layout: final size */
    uint32_t index;      /* ELF section index */
    uint32_t relindex;   /* ELF index of .rela, 0 if none */
    struct as_vec relocs; /* struct as_reloc, written in order */
};

struct as_reloc {
    uint64_t offset;
    uint32_t type;
    struct as_sym *sym;
    int64_t addend;
};

/* A .local symbol given storage by .comm. */
struct as_lcomm {
    struct as_sym *sym;
    uint64_t size;
    unsigned p2;
};

struct as {
    struct cc_arena arena;
    FILE *diag;           /* where diagnostics go (standard error) */
    const char *file;     /* for diagnostics */
    unsigned line;
    int errors;
    int stop;             /* too many errors or out of memory */
    int insn_count;       /* for .note.gnu.property */
    int used_xmm;
    int used_x87;         /* an instruction GNU as counts as x87 (fcomi, fcmov, ...) */
    struct as_vec secs;   /* struct as_sec * */
    uint32_t *sechash;    /* AS_SEC_HASH slots: section index + 1, 0 empty */
    size_t maxline;       /* bytes in the longest line of the input (no line limit) */
    char *exprbuf;        /* maxline + 1 bytes: one operand's text (asopnd.c) */
    uint32_t cur;         /* current section */
    uint32_t pushed[AS_MAX_PUSHED]; /* .pushsection: the sections to return to */
    uint32_t npushed;
    struct as_sym **htab;
    size_t hsize;
    size_t nsyms;
    struct as_vec syms;   /* struct as_sym *, in creation order */
    struct as_vec chain;  /* struct as_sym *, in symbol table order */
    struct as_sym *file_sym; /* from .file */
    const char *file_name;
    uint32_t comment_sec;   /* .comment index + 1, 0 if none */
    /* numeric local labels 0-99: definitions so far */
    uint32_t fb_count[100];
    struct as_sym *fb_last[100];
    struct as_sym *fb_next[100];
    uint64_t total_bytes;
    struct as_vec lcomms; /* struct as_lcomm, in order */
    unsigned char **out;  /* layout: final contents of each section (NULL for NOBITS) */
};

/* asutil.c */
/* "slopas: MESSAGE" on f, escaped as diagnostics are (asutil.c). */
void as_say(FILE *f, const char *fmt, ...);
void as_error(struct as *as, const char *fmt, ...);
void as_error_at(struct as *as, unsigned line, const char *fmt, ...);
void *as_alloc(struct as *as, size_t size);
void *as_zalloc(struct as *as, size_t size);
char *as_strndup(struct as *as, const char *s, size_t len);
void as_vec_init(struct as_vec *v, size_t esize);
void *as_vec_push(struct as *as, struct as_vec *v);
void *as_vec_at(const struct as_vec *v, size_t i);
int as_bytes_append(struct as *as, struct as_bytes *b, const void *data, size_t len);
void as_bytes_copy(const struct as_bytes *b, unsigned char *out);
void as_bytes_read(const struct as_bytes *b, uint64_t from, uint64_t n, unsigned char *out);
const unsigned char *as_bytes_piece(const struct as_bytes *b, size_t i, size_t *len);
unsigned char as_bytes_at(const struct as_bytes *b, uint64_t i);

/* assym.c */
struct as_sym *as_sym_get(struct as *as, const char *name, size_t len);
struct as_sym *as_sym_lookup(struct as *as, const char *name, size_t len);
int as_check_symbols(struct as *as);
struct as_sym *as_sym_numeric(struct as *as, unsigned n);
struct as_sym *as_sym_dot(struct as *as);
int as_sym_place(struct as *as, struct as_sym *sym);
int as_is_got(const struct as_sym *sym);
int as_check_defined(struct as *as, const struct as_sym *sym);
int as_is_label(const struct as *as, const struct as_sym *sym);
struct as_sec *as_sec(const struct as *as, uint32_t i);
int as_section(struct as *as, const char *name, size_t len, int have_attrs, uint32_t type,
               uint64_t flags, uint64_t entsize);
void as_here(struct as *as, struct as_pos *pos);
int as_define_label(struct as *as, struct as_sym *sym);
int as_emit(struct as *as, const void *bytes, size_t len, int is_data);
int as_emit_zero(struct as *as, uint64_t count);
int as_add_fix(struct as *as, size_t at, int size, int kind, int64_t pcadj,
               const struct as_value *val);
struct as_item *as_add_item(struct as *as, int kind);
int as_resolve_sym(struct as *as, struct as_sym *sym, struct as_value *out, unsigned line);

/* asexpr.c: expressions. `p` is advanced past the expression. */
int as_parse_expr(struct as *as, const char **p, struct as_value *out);
int as_value_const(const struct as_value *v);
const char *as_op_name(int op);
int as_no_op(struct as *as, const struct as_value *v, const char *where);
int as_is_symchar(int c);
int as_is_symstart(int c);
const char *as_skip_space(const char *p);
int as_numeric_label_ref(struct as *as, const char *p, size_t len, struct as_sym **out);

/* asdir.c */
int as_directive(struct as *as, const char *name, size_t len, const char *args);
int as_parse_string(struct as *as, const char **p, struct as_bytes *out);
int as_lcomm_finish(struct as *as);
int as_merge_finish(struct as *as);

/* asinsn.c */
int as_instruction(struct as *as, const char *mnem, size_t len, const char *args);

/* asparse.c */
int as_assemble(struct as *as, const char *file, const char *text, size_t len);
void as_copy_attrs(struct as_sym *to, const struct as_sym *from);
int as_set_symbol(struct as *as, struct as_sym *sym, const char *p);

/* aslayout.c */
int as_layout(struct as *as);
uint64_t as_pos_addr(struct as *as, const struct as_pos *pos);

/* asobj.c */
int as_write_object(struct as *as, unsigned char **out, size_t *outlen);

void as_init(struct as *as);
void as_release(struct as *as);

#endif
