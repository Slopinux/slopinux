#ifndef SLOPCC_SEMA_H
#define SLOPCC_SEMA_H

/*
 * Semantic analysis (Stage 8 #14c, docs/slopcc/README.md §9, D-113): types of expressions,
 * conversions, constant expressions, object and struct layout of the x86-64 System V
 * ABI, linkage, redeclarations, initializers and the constraints of C17 6.5-6.9.
 *
 * sema.c     entry point, diagnostics, the translation unit, attributes
 * stype.c    type predicates, sizes, promotions, compatibility, composite types
 * layout.c   struct, union and enum layout, member lookup
 * cint.c     128-bit integer arithmetic with defined results (constant evaluation)
 * sfloat.c   floating constants converted to integers exactly (casts in constants)
 * sconst.c   constant expressions: integer, arithmetic, address constants
 * sexpr.c    expressions (sbuiltin.c: the __builtin_* calls)
 * sinit.c    initializers
 * sdecl.c    declarations, linkage, redeclarations, tentative definitions
 * sstmt.c    statements and function definitions
 * tdump.c    --dump-types
 *
 * The analysis annotates the parser's tree in place: every expression node gets its
 * type (ety), lvalue flag and constant class; implicit conversions become N_CONV
 * nodes inserted above the converted operand, so the operand keeps its own type
 * (the trap-on-undefined-behaviour instrumentation of 14k needs both). Errors are
 * reported with the node's location and analysis goes on (an erroneous expression
 * has the error type, and errors involving it are not reported again) up to the
 * preprocessor's error limit.
 *
 * Recursion follows the tree: expressions and types are at most CC_MAX_TREE_DEPTH
 * deep, statements CC_MAX_NEST, aggregates (struct, union and array nesting) are
 * limited to CC_MAX_TREE_DEPTH levels when a tag is laid out.
 */

#include "cc.h"

/* Largest object size in bytes (GCC's limit for x86-64: PTRDIFF_MAX). */
#define SEMA_MAX_OBJECT 0x7fffffffffffffffull
/* Largest alignment accepted by _Alignas and aligned (2^28, as GCC for ELF). */
#define SEMA_MAX_ALIGN ((uint64_t)1 << 28)
/* Associations of one _Generic selection: their types are compared pairwise for
 * compatibility (6.5.1.1p2), which no key can avoid in general, so they are bounded. */
#define SEMA_MAX_GENERIC 1024

/* A 128-bit integer in two's complement (cint.c). */
struct cint {
    uint64_t lo, hi;
};

/* Why a constant expression is not valid where it is evaluated (node->cerr), for every
 * constant class: the first such reason of an evaluated operand. */
enum {
    CE_NONE, CE_OVERFLOW, CE_DIVZERO, CE_SHIFT, CE_NEGSHIFT, CE_FLOAT_RANGE,
    CE_COMMA,      /* a comma operator: constant only where it is not evaluated (6.6p3) */
    CE_UNDECIDED   /* an operand with one of the above is evaluated or not depending on
                      a floating value, which 14c does not compute (14e) */
};

/* A would-be violation of 6.7.4p3 in a function that may be an inline definition;
 * reported at the end if it still is one (sstmt.c). */
struct inline_issue {
    struct inline_issue *next;
    struct decl *func;
    const char *file;
    unsigned line;
    int what;                 /* 0: defines a modifiable static object, 1: refers to an
                                 identifier with internal linkage */
    const char *name;
};

/* The innermost switch statement being analysed (sstmt.c). */
struct sw_case {
    struct cint value;
    struct node *at;
};

struct switch_ctx {
    struct switch_ctx *outer;
    struct type *type;        /* the promoted type of the controlling expression */
    struct sw_case *cases;
    size_t ncases, cap;
    struct node *dflt;
};

struct sema {
    struct parser *p;
    struct pp *pp;
    struct type *basic[TY_LDOUBLE + 1];
    struct type *err;         /* the error type */
    struct type *size_t_type; /* unsigned long */
    struct type *ptrdiff_type;/* long */
    struct type *void_ptr;
    /* the function being analysed */
    struct decl *func;
    struct type *ret;
    struct switch_ctx *sw;
    unsigned loops;           /* enclosing iteration statements */
    unsigned breaks;          /* enclosing iteration and switch statements */
    struct node *gotos;       /* N_GOTO nodes of the function (linked by ->c) */
    struct decl *inline_func; /* the function, while it may be an inline definition */
    struct inline_issue *issues, **issues_tail; /* 6.7.4p3 violations if it stays one */
    unsigned unevaluated;     /* inside sizeof or _Alignof (6.9p3 "used") */
    struct decl **entities;   /* first declarations of file-level objects and functions
                                 with linkage, in order (sdecl.c) */
    size_t nentities, capentities;
    struct node none;         /* an analysed error expression, when even that cannot be
                                 allocated (expr() never returns NULL) */
    struct init_frame *frames;/* initializer cursor stack (sinit.c) */
    size_t nframes, capframes;
};

/* sema.c */
void serr(struct sema *s, const struct node *at, const char *fmt, ...);
void serr_decl(struct sema *s, const struct decl *at, const char *fmt, ...);
void serr_at(struct sema *s, const char *file, unsigned line, const char *fmt, ...);
void sunsupported(struct sema *s, const char *file, unsigned line, const char *what);
void *salloc(struct sema *s, size_t size);
int sema_stopped(const struct sema *s);
const char *type_str(struct sema *s, const struct type *t);
int check_attrs(struct sema *s, const struct decl *d, int what);
void tag_attrs(struct sema *s, const struct tag *tag);
enum { AT_OBJECT, AT_FUNCTION, AT_TYPEDEF, AT_MEMBER, AT_PARAM };

/* stype.c */
int is_integer(const struct type *t);
int is_floating(const struct type *t);
int is_arith(const struct type *t);
int is_scalar(const struct type *t);
int is_pointer(const struct type *t);
int is_struct_union(const struct type *t);
int is_void(const struct type *t);
int is_error(const struct type *t);
int is_object_type(const struct type *t);
int is_complete(const struct type *t);
int is_char_kind(int kind);
int int_kind(const struct type *t);
int is_signed_kind(int kind);
unsigned kind_width(int kind);
int is_unsigned_type(const struct type *t);
struct type *basic_type(struct sema *s, int kind);
struct type *unqual(struct sema *s, struct type *t);
struct type *with_quals(struct sema *s, struct type *t, unsigned quals);
struct type *pointer_to(struct sema *s, struct type *t);
struct type *array_of(struct sema *s, struct type *elem, uint64_t len);
struct type *promoted(struct sema *s, struct type *t);
struct type *arith_result(struct sema *s, struct type *a, struct type *b);
int compatible(const struct type *a, const struct type *b);
int compatible_unqual(const struct type *a, const struct type *b);
unsigned object_quals(const struct type *t);
int same_type(const struct type *a, const struct type *b);
int proto_fits_definition(const struct type *p, const struct type *def);
struct type *composite(struct sema *s, struct type *a, struct type *b);
int type_size(const struct type *t, uint64_t *size);
uint64_t type_align(const struct type *t);
int check_type(struct sema *s, struct type *t, const char *file, unsigned line);
struct type *param_adjust(struct sema *s, struct type *t);
unsigned agg_depth(const struct type *t);
int is_modifiable(const struct type *t);
int is_va_list_type(struct sema *s, const struct type *t);

/* layout.c */
void layout_tag(struct sema *s, struct tag *tag, const char *file, unsigned line);
const struct member_ref *find_member(const struct tag *tag, const struct ident *name);
int enum_value(struct sema *s, struct decl *d, int64_t *v);

/* cint.c */
struct cint ci_u64(uint64_t v);
struct cint ci_i64(int64_t v);
int ci_neg_p(struct cint v);
int64_t ci_to_i64(struct cint v);
int ci_zero_p(struct cint v);
int ci_eq(struct cint a, struct cint b);
int ci_cmp(struct cint a, struct cint b, int is_signed);
int ci_fits(struct cint v, unsigned width, int is_signed);
int ci_fits_value(struct cint v, int src_signed, unsigned width, int is_signed);
struct cint ci_wrap(struct cint v, unsigned width, int is_signed);
int ci_binary(int op, struct cint a, struct cint b, unsigned width, int is_signed,
              struct cint *r);
int ci_shift(int op, struct cint a, struct cint count, int count_signed, unsigned width,
             int is_signed, struct cint *r);
int ci_to_text(struct cint v, int is_signed, char *buf, size_t size);

/* sfloat.c */
int float_const_to_int(struct sema *s, const char *text, size_t len, int fkind, int ikind,
                       struct cint *r);

/* sfval.c: floating values, computed exactly and rounded to nearest even (§13) */
enum { FV_ZERO, FV_NUM, FV_INF, FV_NAN };
#define FV_UNORDERED 2  /* fv_cmp: a NaN operand */

struct fval {
    unsigned char kind;       /* TY_FLOAT, TY_DOUBLE or TY_LDOUBLE */
    unsigned char cls;        /* FV_* */
    unsigned char neg;        /* the sign (also of zeros, infinities and NaNs) */
    int32_t exp;              /* FV_NUM: the value is sig * 2^exp, canonical */
    uint64_t sig;
};

struct fval fv_zero(int kind, int neg);
struct fval fv_inf(int kind, int neg);
struct fval fv_nan(int kind, int neg);
int fv_parse(const char *text, size_t len, int kind, struct fval *r);
int fv_from_int(struct cint v, int is_signed, int kind, struct fval *r);
int fv_convert(struct fval a, int kind, struct fval *r);
int fv_to_int(struct fval a, unsigned width, int is_signed, struct cint *r);
int fv_arith(int op, struct fval a, struct fval b, struct fval *r);
struct fval fv_negate(struct fval a);
int fv_cmp(struct fval a, struct fval b);
int fv_is_zero(struct fval a);
void fv_encode(struct fval a, uint64_t *lo, uint64_t *hi);
struct fval fv_decode(int kind, uint64_t lo, uint64_t hi);
void fv_text(struct fval a, char *buf, size_t size);

/* sconst.c */
struct cint node_value(const struct node *n);
void set_value(struct node *n, struct cint v);
int const_int(struct sema *s, struct node *e, const char *what, struct cint *v);
int is_npc(const struct node *e);
int float_range(struct sema *s, const struct node *e, unsigned width, int is_signed);
int is_addr_const(struct sema *s, const struct node *e);
int static_init_ok(struct sema *s, struct node *e, struct type *to);
const char *cerr_text(int cerr);
void fold_conv(struct sema *s, struct node *n, struct node *from);
void fold_unary(struct sema *s, struct node *n);
void fold_binary(struct sema *s, struct node *n);
void fold_cond(struct sema *s, struct node *n);
void fold_float_const(struct sema *s, struct node *n);
void fold_float_builtin(struct sema *s, struct node *n, int nan);

/* sexpr.c: primary, postfix and unary expressions, the dispatcher */
struct node *expr(struct sema *s, struct node *n);
struct node *compound_literal(struct sema *s, struct node *n);

/* sconv.c: conversions and the assignment rules */
struct node *efail(struct sema *s, struct node *n);
struct node *rvalue(struct sema *s, struct node *n);
struct node *rexpr(struct sema *s, struct node *n);
struct type *vtype(struct sema *s, const struct node *e);
struct type *ptype(struct sema *s, const struct node *e);
struct node *promote(struct sema *s, struct node *e);
int is_register(const struct node *e);
const struct decl *selected_bitfield(const struct node *e);
struct node *convert(struct sema *s, struct node *e, struct type *to, int reason);
struct node *assign_conv(struct sema *s, struct node *e, struct type *to,
                         const char *what, const struct node *at);
struct node *new_conv(struct sema *s, struct node *e, struct type *to, int reason);
struct node *scalar_cond(struct sema *s, struct node *e, const char *what);

/* sbinary.c: binary, conditional and assignment operators */
struct node *binary_expr(struct sema *s, struct node *n);
struct node *conditional_expr(struct sema *s, struct node *n);
struct node *assignment_expr(struct sema *s, struct node *n);

/* sbuiltin.c */
struct node *builtin_call(struct sema *s, struct node *n);

/* sinit.c */
void check_initializer(struct sema *s, struct decl *d, int is_static);

/* sdecl.c */
void declaration(struct sema *s, struct node *n, int file_scope);
void declare(struct sema *s, struct decl *d, int file_scope);
void finish_tentatives(struct sema *s);
void inline_issue(struct sema *s, const char *file, unsigned line, int what,
                  const char *name);
void finish_inline(struct sema *s);
int object_align(struct sema *s, struct decl *d, uint64_t *align);
struct node *static_assertion(struct sema *s, struct node *e, struct node *msg,
                              const char *file, unsigned line);

/* sstmt.c */
void function_definition(struct sema *s, struct node *n);
int inline_definition(const struct decl *d);
void block_item(struct sema *s, struct node *n);
void asm_stmt(struct sema *s, struct node *n);

#endif
