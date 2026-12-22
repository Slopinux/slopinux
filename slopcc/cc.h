#ifndef SLOPCC_CC_H
#define SLOPCC_CC_H

/*
 * The slopcc parser (Stage 8 #14b, docs/slopcc/README.md §5, D-111): C17 translation phases
 * 5-7 on the preprocessor's token stream, building the syntax tree that semantic
 * analysis (14c) checks and annotates.
 *
 * parse.c   parser state, token lookahead, scopes, translation unit, entry point
 * literal.c phases 5-7 for constants: integer, floating, character, string literals
 * type.c    type construction, declaration specifiers to types
 * decl.c    declaration specifiers, declarators, type names, declarations, functions
 * tag.c     struct, union and enum specifiers and tag scopes (decl.h is shared)
 * init.c    initializers, _Static_assert, _Alignas
 * expr.c    expressions
 * stmt.c    statements
 * gnu.c     the GCC extensions Slopinux's sources use: __attribute__, __asm__
 * builtin.c the __builtin_* and __atomic_* table and __builtin_va_list
 * dump.c    the --dump-tree text form
 *
 * What the parser decides: the grammar, the type each declaration declares, which
 * declaration every identifier, typedef name and tag refers to (ordinary identifiers
 * and tags are bound in C17 6.2.1 scopes while parsing, because a C parser cannot tell
 * a typedef name from another identifier without them). What it leaves to 14c: the
 * types of expressions, conversions, constant evaluation, layout, compatibility of
 * redeclarations and the other constraints of C17 6.5-6.9.
 *
 * Every allocation comes from pp->arena; diagnostics go through diag.c.
 */

#include <stdint.h>

#include "pp.h"

/* Limits (docs/slopcc/README.md §5, "Limits"). Exceeding one is a fatal error. */
#define CC_MAX_NEST       512u   /* recursion: statements, expressions, declarators, ... */
#define CC_MAX_TREE_DEPTH 1024u  /* depth of an expression or type tree (see dump.c) */
#define CC_MAX_PARAMS     1024u  /* parameters of one function declarator */
#define CC_MAX_ARGS       1024u  /* arguments of one call */
#define CC_MAX_MEMBERS    16384u /* members of one struct or union */
#define CC_MAX_ENUMS      16384u /* enumerators of one enum */
#define CC_MAX_TOKENS     8000000ul /* tokens of one translation unit */
#define CC_MAX_STRING     ((size_t)16 * 1024 * 1024) /* code units of one string literal */

/* Keywords (C17 6.4.1) and the GCC spellings of gnu.c; stored in ident->keyword. */
enum keyword {
    KW_NONE,
    KW_AUTO, KW_BREAK, KW_CASE, KW_CHAR, KW_CONST, KW_CONTINUE, KW_DEFAULT, KW_DO,
    KW_DOUBLE, KW_ELSE, KW_ENUM, KW_EXTERN, KW_FLOAT, KW_FOR, KW_GOTO, KW_IF,
    KW_INLINE, KW_INT, KW_LONG, KW_REGISTER, KW_RESTRICT, KW_RETURN, KW_SHORT,
    KW_SIGNED, KW_SIZEOF, KW_STATIC, KW_STRUCT, KW_SWITCH, KW_TYPEDEF, KW_UNION,
    KW_UNSIGNED, KW_VOID, KW_VOLATILE, KW_WHILE, KW_ALIGNAS, KW_ALIGNOF, KW_ATOMIC,
    KW_BOOL, KW_COMPLEX, KW_GENERIC, KW_IMAGINARY, KW_NORETURN, KW_STATIC_ASSERT,
    KW_THREAD_LOCAL,
    /* GCC (gnu.c, builtin.c) */
    KW_ATTRIBUTE,  /* __attribute__, __attribute */
    KW_ASM,        /* __asm__, __asm */
    KW_INT128,     /* __int128 */
    KW_VOLATILE_GNU, /* __volatile__ (only after __asm__) */
    KW_BUILTIN     /* a name of the table in builtin.c */
};

/* ------------------------------------------------------------------ types */

enum type_kind {
    TY_VOID, TY_BOOL, TY_CHAR, TY_SCHAR, TY_UCHAR, TY_SHORT, TY_USHORT, TY_INT, TY_UINT,
    TY_LONG, TY_ULONG, TY_LLONG, TY_ULLONG, TY_INT128, TY_UINT128,
    TY_FLOAT, TY_DOUBLE, TY_LDOUBLE,
    TY_STRUCT, TY_UNION, TY_ENUM, TY_POINTER, TY_ARRAY, TY_FUNC,
    TY_ERROR       /* after an error; never in a tree that is dumped */
};

#define Q_CONST    1u
#define Q_VOLATILE 2u
#define Q_RESTRICT 4u
#define Q_ATOMIC   8u /* _Atomic as a qualifier (C17 6.7.3, D-200) */

struct node;
struct decl;
struct tag;
struct attr;

/*
 * A type. Types are values: qualifying or naming one makes a copy, so pointers to
 * types are not compared for identity; struct, union and enum identity is the tag.
 */
struct type {
    unsigned char kind;       /* enum type_kind */
    unsigned char quals;      /* Q_* */
    unsigned short depth;     /* tree depth: derivations, array sizes, parameter types
                                 (CC_MAX_TREE_DEPTH) */
    struct type *base;        /* pointer: pointee; array: element; function: return */
    struct tag *tag;          /* struct, union, enum */
    struct decl *tdef;        /* set when this copy was named by a typedef name */
    /* arrays */
    struct node *size;        /* NULL for [] */
    unsigned char array_static; /* parameter [static N] */
    unsigned char array_quals;  /* parameter [const N] */
    /* functions */
    struct decl *params;      /* D_PARAM list (decl->next), NULL for (void) and () */
    unsigned nparams;
    unsigned char variadic;
    unsigned char proto;      /* enum fn_form */
    /* semantic analysis (14c) */
    unsigned char checked;    /* check_type() has run on this copy (sema.h) */
    unsigned char fndef;      /* function type of a definition without a prototype (an
                                 identifier list, or `()`): its parameters count when a
                                 prototype is compared with it (6.7.6.3p15) */
    unsigned char alen_known; /* array: `alen` is the number of elements */
    uint64_t alen;
};

/* The three forms of a function declarator (C17 6.7.6.3). */
enum fn_form {
    FN_PROTOTYPE,  /* a parameter type list, also (void): a prototype */
    FN_EMPTY,      /* (): no information about the parameters, no prototype */
    FN_OLDSTYLE    /* an identifier list (only in a definition): params in list order,
                      each with the type its declaration list gave it (unpromoted); no
                      prototype */
};

struct tag {
    unsigned char kind;       /* TY_STRUCT, TY_UNION, TY_ENUM */
    unsigned char defined;    /* the member or enumerator list has been seen */
    struct ident *name;       /* NULL when anonymous */
    const char *file;         /* where the tag was first declared */
    unsigned line;
    const char *def_file;     /* where its list starts */
    unsigned def_line;
    struct decl *members;     /* D_MEMBER (and D_STATIC_ASSERT) list, decl->next */
    struct decl *enumerators; /* D_ENUMCONST list */
    struct attr *attrs;       /* __attribute__ on the tag, in source order (after the
                                 keyword, then after the list) */
    struct scope *scope;      /* the scope the tag is declared in */
    unsigned char defining;   /* its list is being read (C17 6.7.2.3p1: no nested
                                 redefinition) */
    /* layout (14c, layout.c) */
    unsigned char complete;   /* the layout is computed: the type is complete */
    unsigned char busy;       /* the layout is being computed */
    unsigned char has_flex;   /* a flexible array member, directly or in a union member */
    unsigned char has_const;  /* a const-qualified member, directly or recursively */
    unsigned char has_atomic; /* an _Atomic member, directly or recursively */
    unsigned char packed;     /* __attribute__((packed)) */
    unsigned char under;      /* enum: TY_INT or TY_UINT, its compatible integer type */
    unsigned nest;            /* aggregate nesting depth (struct, union and array levels) */
    unsigned nindex;
    uint64_t size;
    uint64_t align;
    struct member_ref *index; /* members by name, those of anonymous members included */
    struct decl *eresume;     /* enum: the first enumerator not yet evaluated, */
    int64_t enext;            /* the value it gets without `= value`, */
    unsigned char ehave;      /* whether enext is valid, */
    unsigned char estarted;   /* and whether evaluation has begun (layout.c) */
};

/* A member reachable by name in a struct or union (layout.c). */
struct member_ref {
    struct ident *name;
    struct decl *member;
    unsigned char quals;      /* qualifiers from enclosing anonymous members */
    uint64_t offset;          /* byte offset of the member in the outer struct or union */
    struct decl *via;         /* the anonymous member of this tag that contains it, or
                                 NULL for a direct member */
};

/* ------------------------------------------------------------ declarations */

enum decl_kind {
    D_VAR, D_FUNC, D_TYPEDEF, D_PARAM, D_MEMBER, D_ENUMCONST,
    D_NONE /* a member declaration without declarators (it only defines a tag) */
};

enum storage { SC_NONE, SC_TYPEDEF, SC_EXTERN, SC_STATIC, SC_AUTO, SC_REGISTER };

/* Attributes Slopinux's sources use or that later stages honour (gnu.c). */
enum attr_kind { A_NORETURN, A_NOINLINE, A_FALLTHROUGH, A_FORMAT, A_PACKED, A_ALIGNED };

struct attr {
    struct attr *next;
    unsigned char kind;       /* enum attr_kind */
    const char *file;
    unsigned line;
    struct ident *arch;       /* format: the archetype (printf, ...) */
    struct node *args;        /* format: string index, first to check; aligned: N */
};

struct decl {
    struct decl *next;        /* in its list: block or file declarations, parameters,
                                 members, enumerators */
    struct decl *prior;       /* an earlier declaration of the same name in the same
                                 scope (redeclarations are checked in 14c) */
    struct decl *hidden;      /* the declaration of the same name that was visible where
                                 this one was declared, in any scope */
    struct ident *name;       /* NULL for unnamed parameters and members */
    struct type *type;
    const char *file;
    unsigned line;
    unsigned char kind;       /* enum decl_kind */
    unsigned char storage;    /* enum storage */
    unsigned char thread_local;
    unsigned char is_inline;
    unsigned char is_noreturn; /* _Noreturn */
    unsigned char builtin;    /* predefined by slopcc (builtin.c) */
    unsigned char implicit;   /* __func__ */
    struct node *align;       /* _Alignas list (N_ALIGNAS nodes) */
    struct attr *attrs;       /* __attribute__ in the declaration specifiers */
    struct attr *attrs_after; /* __attribute__ after the declarator (or enumerator) */
    struct node *init;        /* initializer */
    struct node *body;        /* function definition: N_BLOCK */
    struct node *width;       /* bit-field width */
    struct node *value;       /* enumerator value expression or NULL */
    struct node *assert_expr; /* D_NONE from _Static_assert in a member list */
    struct node *assert_msg;
    struct tag *deftag;       /* the tag whose list these specifiers define */
    /* semantic analysis (14c) */
    unsigned char linkage;    /* enum linkage */
    unsigned char duration;   /* enum duration: objects */
    unsigned char defined;    /* object or function definition */
    unsigned char tentative;  /* a tentative definition (C17 6.9.2) */
    unsigned char analysed;
    unsigned char bitfield;   /* member: a bit-field (also zero-width) */
    unsigned char bpacked;    /* bit-field: placed as a packed one */
    unsigned char adjusted;   /* parameter: array and function types adjusted */
    unsigned char evaluated;  /* enumerator: `value` holds its value */
    unsigned bit;             /* bit-field: first bit in the byte at `offset` */
    unsigned bwidth;          /* bit-field: width */
    uint64_t offset;          /* member: byte offset in its struct or union */
    uint64_t oalign;          /* object: alignment from _Alignas or aligned (0: natural);
                                 in an entity, from cc_codegen() on, the strictest of
                                 all its declarations */
    int64_t evalue;           /* enumerator value */
    unsigned char used;       /* entity: used in an evaluated expression (6.9p3) */
    unsigned char has_def;    /* entity: a definition has been seen */
    unsigned char had_tentative; /* entity: a tentative definition has been seen */
    struct decl *entity;      /* the first declaration of the same object or function */
    uint64_t requested_align; /* entity: first nonzero _Alignas, excluding attributes */
    struct decl *latest;      /* entity: its latest file-scope declaration (or first) */
    struct type *etype;       /* entity: the composite type of all its declarations,
                                 visible or not (6.2.7p2); the type of the object or
                                 function (a declaration's own type has only what was
                                 visible where it was declared, 6.2.7p4) */
    struct type *ftype;       /* entity: etype as of its latest file-scope declaration,
                                 which a tentative definition completes (6.9.2p2) */
    struct decl *def;         /* entity: its function definition */
    struct type *deftype;     /* function definition: its own type, whose parameters the
                                 body uses (type becomes the composite type) */
    struct init_elem *elems;  /* the analysed initializer (sinit.c) */
    /* code generation (14d, ir.h) */
    void *cg;                 /* entity with linkage, or object with static storage and
                                 no linkage: its struct ir_sym */
    unsigned cg_slot;         /* automatic object or parameter: its frame slot */
    unsigned cg_gen;          /* the function lowering cg and cg_slot were set in */
};

enum linkage { L_NONE, L_INTERNAL, L_EXTERNAL };
enum duration { SD_NONE, SD_STATIC, SD_THREAD, SD_AUTO };

/* One scalar (or string) of an analysed initializer, in object order. */
struct init_elem {
    struct init_elem *next;
    uint64_t offset;          /* byte offset in the initialized object */
    unsigned bit, width;      /* bit-field position and width (width 0: not a bit-field) */
    struct type *type;        /* type of the initialized subobject */
    struct node *expr;        /* converted expression; N_STRING for a character array */
};

/* ------------------------------------------------------------------- tree */

enum node_kind {
    /* expressions */
    N_IDENT,         /* name, decl */
    N_INT,           /* ival, type */
    N_FLOAT,         /* text/len (spelling), type */
    N_CHAR,          /* ival (the value as int64), type */
    N_STRING,        /* str */
    N_GENERIC,       /* a: controlling expression, b: N_ASSOC list */
    N_ASSOC,         /* type (NULL for default), a */
    N_CALL,          /* a: function, b: arguments */
    N_INDEX,         /* a[b] */
    N_MEMBER,        /* a.name or a->name (op P_DOT / P_ARROW) */
    N_POSTINC, N_POSTDEC,
    N_COMPOUND,      /* compound literal: type, b: N_INIT_LIST */
    N_UNARY,         /* op: P_INC, P_DEC (prefix), P_AMP, P_STAR, P_PLUS, P_MINUS,
                        P_TILDE, P_NOT; a */
    N_SIZEOF_EXPR,   /* a */
    N_SIZEOF_TYPE,   /* type */
    N_ALIGNOF,       /* type */
    N_CAST,          /* type, a */
    N_BINARY,        /* op, a, b */
    N_COND,          /* a ? b : c */
    N_ASSIGN,        /* op (P_ASSIGN or a compound one), a, b */
    N_COMMA,         /* a, b */
    N_BUILTIN,       /* builtin, a: arguments; type for va_arg and offsetof; b: the
                        offsetof member designator (N_DESIG list) */
    N_ALIGNAS,       /* _Alignas: type, or a: constant expression */
    N_ERROR,
    /* initializers */
    N_INIT_LIST,     /* a: N_INIT_ITEM list */
    N_INIT_ITEM,     /* a: designators (N_DESIG list or NULL), b: initializer */
    N_DESIG,         /* name (.member) or a ([index]) */
    /* statements and block items */
    N_BLOCK,         /* a: items; scope; decl: the implicit __func__ of a function body */
    N_DECL,          /* decl: the declared list (decl->next); tag: defined tag */
    N_TAGDEF,        /* tag: a struct, union or enum definition completed here */
    N_STATIC_ASSERT, /* a: expression, b: N_STRING */
    N_EXPR,          /* a */
    N_NULL,          /* attrs: __attribute__((fallthrough)) */
    N_IF,            /* a, b, c (else or NULL); d: the `else if` arms after the first,
                        each an N_IF with a and b only (so a chain is not nested) */
    N_SWITCH,        /* a, b */
    N_CASE,          /* a, b */
    N_DEFAULT,       /* b */
    /* N_CASE, N_DEFAULT and N_LABEL: when several labels precede one statement, the
     * first label holds the statement in b and the others in its d list (linked by d,
     * their b is NULL), so a run of labels is not nested */
    N_WHILE,         /* a, b */
    N_DO,            /* b, a */
    N_FOR,           /* a: N_DECL, N_STATIC_ASSERT, N_EXPR or NULL, b, c, d: body;
                        scope: its own */
    N_GOTO,          /* name */
    N_CONTINUE, N_BREAK,
    N_RETURN,        /* a or NULL */
    N_LABEL,         /* name, b */
    N_ASM,           /* b: N_STRING template; a: outputs, c: inputs (N_ASM_OPERAND),
                        d: clobbers (N_STRING); op: 1 when volatile. As an item of the
                        translation unit (file scope): b only, a basic asm (D-200) */
    N_ASM_OPERAND,   /* name ([name] or NULL), b: N_STRING constraint, a: expression */
    /* external definitions */
    N_FUNCDEF,       /* decl (decl->body is the N_BLOCK) */
    /* inserted by semantic analysis (14c) */
    N_CONV           /* implicit conversion of a to ety; op: enum conv_reason */
};

/* Why an implicit conversion (N_CONV) was inserted. */
enum conv_reason {
    CV_DECAY,        /* array to pointer (C17 6.3.2.1p3) */
    CV_FUNC,         /* function designator to pointer (6.3.2.1p4) */
    CV_NULL,         /* null pointer constant to a pointer type (6.3.2.3p3) */
    CV_POINTER,      /* pointer to another pointer type: == != and ?: (6.5.9, 6.5.15) */
    CV_PROMOTE,      /* integer promotion (6.3.1.1p2) */
    CV_ARITH,        /* usual arithmetic conversions (6.3.1.8) */
    CV_ASSIGN,       /* as if by assignment: assignment, initialization, argument,
                        return (6.5.16.1, 6.7.9, 6.5.2.2, 6.8.6.4) */
    CV_DEFAULT_ARG   /* default argument promotions (6.5.2.2p6-7) */
};

/* Constant classes of an analysed expression (C17 6.6). */
enum const_kind {
    CK_NONE,
    CK_INT,          /* integer constant expression; value in ival/ihi unless cerr */
    CK_ARITH         /* arithmetic constant expression that is not an integer one */
};

/* String literal prefixes, after concatenation (C17 6.4.5). */
enum str_prefix { SP_NONE, SP_U8, SP_L, SP_U16, SP_U32 };

struct strlit {
    uint32_t *units;          /* code units, without the terminating zero */
    size_t count;
    unsigned char prefix;     /* enum str_prefix */
};

struct node {
    unsigned short kind;      /* enum node_kind */
    unsigned char op;         /* enum punct for operators; N_ASM: volatile */
    unsigned char paren;      /* the expression was written in parentheses */
    unsigned depth;           /* expression tree depth (CC_MAX_TREE_DEPTH) */
    const char *file;
    unsigned line;
    struct node *a, *b, *c, *d;
    struct node *next;        /* in lists */
    struct type *type;        /* type operand; constants: their type */
    struct decl *decl;
    struct ident *name;
    struct tag *tag;
    struct attr *attrs;
    struct strlit *str;
    struct scope *scope;      /* N_BLOCK, N_FOR: its scope */
    const char *text;         /* floating constant spelling */
    size_t len;
    uint64_t ival;            /* constants; integer constant expressions: low 64 bits */
    unsigned builtin;         /* enum builtin_id */
    /* semantic analysis (14c) */
    struct type *ety;         /* the expression's type (qualified for an lvalue) */
    struct type *cty;         /* compound assignment: the computation type */
    uint64_t ihi;             /* integer constant expressions: high 64 bits (128-bit
                                 two's complement of the value) */
    uint64_t off;             /* N_MEMBER: offset of the member in the operand's type */
    unsigned char lv;         /* an lvalue (C17 6.3.2.1p1) */
    unsigned char cst;        /* enum const_kind */
    unsigned char cerr;       /* why a constant could not be evaluated (sema.h CE_*) */
    unsigned char analysed;
    unsigned char known;      /* CK_ARITH: its value was computed (14e, sconst.c): the
                                 floating value's bits (sfval.c fv_encode) or the integer
                                 value in ival/ihi */
    /* code generation (14d, ir.h) */
    void *cg;                 /* N_LABEL: its block in the function being lowered */
    unsigned cg_gen;          /* the function lowering cg was set in */
};

/* ---------------------------------------------------------------- builtins */

enum builtin_id {
    B_VA_START, B_VA_ARG, B_VA_END, B_VA_COPY, B_OFFSETOF,
    B_HUGE_VAL, B_HUGE_VALF, B_HUGE_VALL, B_INF, B_INFF, B_INFL,
    B_NAN, B_NANF, B_NANL,
    B_ISNAN, B_ISINF, B_ISFINITE, B_ISNORMAL, B_SIGNBIT, B_FPCLASSIFY,
    B_CLZ, B_CLZL, B_CLZLL, B_CTZ, B_CTZL, B_CTZLL, B_BSWAP16, B_BSWAP32, B_BSWAP64,
    B_MEMCPY,
    B_ADD_OVERFLOW, B_SUB_OVERFLOW, B_MUL_OVERFLOW,
    B_UNREACHABLE,
    /* thread features (D-200) */
    B_TRAP, B_THREAD_POINTER,
    B_ATOMIC_LOAD_N, B_ATOMIC_STORE_N, B_ATOMIC_EXCHANGE_N, B_ATOMIC_COMPARE_EXCHANGE_N,
    B_ATOMIC_ADD_FETCH, B_ATOMIC_SUB_FETCH,
    B_COUNT
};

/* How a builtin's operands are written (builtin.c). */
enum builtin_form {
    BF_CALL,      /* ordinary arguments, `nargs` of them */
    BF_VA_ARG,    /* (va_list, type-name) */
    BF_OFFSETOF   /* (type-name, member-designator) */
};

struct builtin_info {
    const char *name;
    unsigned char id;         /* enum builtin_id */
    unsigned char form;       /* enum builtin_form */
    unsigned char nargs;
    const char *signature;    /* result and parameters, read by 14c (builtin.c) */
};

const struct builtin_info *builtin_info(unsigned id);

/* ------------------------------------------------------------- the parser */

/* One binding of an identifier in a scope (C17 6.2.1). */
struct binding {
    struct binding *outer;      /* the binding this one hides */
    struct binding *scope_next; /* the next binding of the same scope */
    struct ident *id;
    struct scope *scope;
    struct decl *decl;          /* ordinary identifier */
    struct tag *tag;            /* tag */
    unsigned char is_tag;
};

/* Kinds of scope (C17 6.2.1). */
enum scope_kind {
    SK_FILE,       /* file scope */
    SK_BLOCK,      /* a compound statement */
    SK_PARAMS,     /* function prototype scope; also the outermost block of a function
                      definition, whose parameters it holds */
    SK_STATEMENT   /* a selection or iteration statement, or one of its substatements */
};

struct scope {
    struct scope *parent;
    struct binding *bindings;  /* newest first */
    struct binding *for_decl;  /* the scope of a for statement whose first clause is a
                                  declaration: `bindings` as it stood after that clause,
                                  so this list holds what it declared (C17 6.8.5p3) */
    unsigned char kind;        /* enum scope_kind */
    const char *file;          /* where it starts */
    unsigned line;
};

struct parser {
    struct pp *pp;
    struct tok *la[3];          /* lookahead */
    unsigned nla;
    struct tok *prev;           /* the last token consumed (EOF locations) */
    unsigned long ntokens;
    unsigned nest;              /* recursion depth (CC_MAX_NEST) */
    struct scope *scope;
    struct node **items;        /* where N_TAGDEF items of completed tags go */
    const char *main_file;
    struct node *top;           /* the translation unit's items */
    struct scope *file_scope;
    struct tag *va_list_tag;    /* struct __va_list_tag (builtin.c) */
};

/* parse.c */
int cc_parse(struct pp *pp, struct parser *p);
struct tok *peek(struct parser *p, unsigned n);
struct tok *next(struct parser *p);
int is_punct_tok(const struct tok *t, int punct);
int is_punct(struct parser *p, int punct);
int accept(struct parser *p, int punct);
int expect(struct parser *p, int punct, const char *what);
int tok_keyword(const struct tok *t);
int is_keyword(struct parser *p, int kw);
int accept_keyword(struct parser *p, int kw);
void syntax(struct parser *p, const struct tok *t, const char *fmt, ...);
void error_at(struct parser *p, const struct tok *t, const char *fmt, ...);
void unsupported(struct parser *p, const struct tok *t, const char *what);
const char *tok_spell(const struct tok *t, char *buf, size_t size);
int enter(struct parser *p, const struct tok *t, const char *what);
void leave(struct parser *p);
void *cc_alloc(struct parser *p, size_t size);
struct node *new_node(struct parser *p, int kind, const struct tok *at);
struct node *node_list_append(struct node **head, struct node **tail, struct node *n);
void add_item(struct parser *p, struct node *n);
struct scope *push_scope(struct parser *p, int kind, const struct tok *at);
void reopen_scope(struct parser *p, struct scope *s);
void pop_scope(struct parser *p);
void bind_ordinary(struct parser *p, struct decl *d);
struct decl *lookup_ordinary(struct parser *p, struct ident *id);
struct decl *typedef_name(struct parser *p, const struct tok *t);
struct tag *lookup_tag(struct parser *p, struct ident *id, int current_only);
void bind_tag(struct parser *p, struct tag *tag);

/* literal.c */
struct node *parse_number(struct parser *p, struct tok *t);
struct node *parse_char_const(struct parser *p, struct tok *t);
struct node *parse_strings(struct parser *p);

/* type.c */
struct type *new_type(struct parser *p, int kind, const struct tok *at);
struct type *derive(struct parser *p, int kind, struct type *base, const struct tok *at);
struct type *qualify(struct parser *p, struct type *t, unsigned quals);
int is_function_type(const struct type *t);

/* Declaration specifiers (decl.c, type.c). */
struct specs {
    struct type *type;
    unsigned char storage;    /* enum storage */
    unsigned char thread_local;
    unsigned char is_inline;
    unsigned char is_noreturn;
    struct node *align;       /* _Alignas list, in source order */
    struct node **align_tail;
    struct attr *attrs;       /* __attribute__ in the specifiers, in source order */
    struct attr **attrs_tail;
    struct tag *deftag;
    const struct tok *at;     /* first token */
    /* type specifier counts (type.c): at most CC_MAX_TOKENS in a translation unit, so
     * `unsigned` cannot wrap and lose duplicate-specifier evidence */
    unsigned n_void, n_char, n_short, n_int, n_long, n_float, n_double, n_signed,
             n_unsigned, n_bool, n_int128, n_other;
    struct type *other;       /* struct/union/enum or typedef type */
    unsigned quals;
    unsigned char seen_type;  /* any type specifier seen */
};

void specs_type(struct parser *p, struct specs *s);

/* decl.c */
int starts_declaration(struct parser *p);
int starts_type_name(struct parser *p, unsigned n);
struct type *parse_type_name(struct parser *p, struct tag **deftag);
struct node *parse_declaration(struct parser *p, int file_scope, struct attr *pre);
struct node *parse_initializer(struct parser *p);
struct node *parse_static_assert(struct parser *p);
struct node *parse_alignas(struct parser *p);

/* expr.c */
struct node *parse_expr(struct parser *p);
struct node *parse_assign(struct parser *p);
struct node *parse_const_expr(struct parser *p);
struct node *new_expr(struct parser *p, int kind, const struct tok *at, struct node *a,
                      struct node *b);

/* stmt.c */
struct node *parse_compound(struct parser *p, struct decl *func);
struct node *parse_statement(struct parser *p);

/* gnu.c */
int parse_attributes(struct parser *p, struct attr ***tail);
struct node *parse_asm_statement(struct parser *p);
struct node *parse_file_asm(struct parser *p);
int skip_gnu_decl_suffix(struct parser *p, struct decl *d);

/* builtin.c */
int builtins_init(struct parser *p);
struct node *parse_builtin(struct parser *p);

/* dump.c */
int cc_dump(struct parser *p, struct cc_buf *out);
void type_text(struct parser *p, struct cc_buf *out, const struct type *t);

/* sema.c: semantic analysis of the parsed translation unit (14c); 0, or -1 after
 * errors. tdump.c: the analysed tree as text (--dump-types). */
struct sema;
int cc_sema(struct parser *p, struct sema **out);
int sema_errors(const struct sema *s);
int cc_dump_types(struct sema *s, struct cc_buf *out,
                  int (*flush)(void *ctx, const char *data, size_t len), void *ctx);

/* cgen.c: code generation (14d) for an analysed translation unit without errors:
 * x86-64 assembly text, or the IR as text (ir.h). `sanitize` selects the checks that
 * trap on undefined behaviour (14k, README §16, lcheck.c): SAN_UNDEFINED (the checks of
 * -fsanitize=undefined) and SAN_FLOAT_CAST (-fsanitize=float-cast-overflow). */
#define SAN_UNDEFINED  1u
#define SAN_FLOAT_CAST 2u
/* The transformations of -O1 (14l, docs/slopcc/README.md §18); --opt-passes= selects
 * a subset. */
#define OPT_FOLD     1u   /* constant folding and propagation (ofold.c) */
#define OPT_DCE      2u   /* dead-code elimination (odce.c) */
#define OPT_REGALLOC 4u   /* register allocation (opromote.c, ra.c) */
#define OPT_ALL      (OPT_FOLD | OPT_DCE | OPT_REGALLOC)

int cc_codegen(struct sema *s, int dump_ir, unsigned sanitize, unsigned opt, struct cc_buf *out,
               int (*flush)(void *ctx, const char *data, size_t len), void *ctx);

#endif
