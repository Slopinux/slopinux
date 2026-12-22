#ifndef SLOPCC_PP_H
#define SLOPCC_PP_H

/*
 * The slopcc preprocessor: C17 translation phases 1-4 (docs/slopcc/README.md).
 *
 * source.c    phases 1-2: file loading, trigraphs, line splicing, line numbers
 * lex.c       phase 3: preprocessing tokens
 * directive.c phase 4: directives, conditional inclusion, #include, the token source
 * macro.c     phase 4: macro definitions and expansion (hide sets)
 * ppexpr.c    #if constant expressions
 * ppout.c     the -E text writer
 * diag.c      diagnostics and allocation helpers
 *
 * All memory comes from pp->arena and stays valid until pp_release().
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "arena.h"

/* Limits (docs/slopcc/README.md, "Memory and limits"). Exceeding one is a fatal error. */
#define PP_DEFAULT_MEMORY    ((size_t)256 * 1024 * 1024)
#define PP_MAX_FILE_SIZE     ((size_t)16 * 1024 * 1024)
#define PP_MAX_INCLUDE_DEPTH 64u
#define PP_MAX_INCLUDES      4096u
#define PP_MAX_IF_DEPTH      256u
#define PP_MAX_PARAMS        256u
#define PP_MAX_EXPAND_DEPTH  256u
#define PP_MAX_EXPR_DEPTH    256u
#define PP_MAX_EXPANSIONS    4000000ul
#define PP_MAX_ERRORS        20
#define PP_MAX_UNSUPPORTED   200

enum tok_kind {
    TK_EOF,         /* end of the translation unit */
    TK_FILE_END,    /* end of one file (internal, never reaches the consumer) */
    TK_NEWLINE,     /* end of a directive line (directive mode only) */
    TK_IDENT,
    TK_NUMBER,      /* pp-number */
    TK_CHAR,        /* character constant, any prefix */
    TK_STRING,      /* string literal, any prefix */
    TK_PUNCT,
    TK_OTHER,       /* any other single non-white-space byte */
    TK_HEADER,      /* header-name, delimiters included (#include only) */
    TK_PLACEMARKER, /* C17 6.10.3.3 (internal) */
    TK_PRAGMA       /* a #pragma directive or _Pragma operator; text is its body */
};

enum punct {
    P_NONE,
    P_LBRACKET, P_RBRACKET, P_LPAREN, P_RPAREN, P_LBRACE, P_RBRACE, P_DOT, P_ARROW,
    P_INC, P_DEC, P_AMP, P_STAR, P_PLUS, P_MINUS, P_TILDE, P_NOT,
    P_SLASH, P_PERCENT, P_SHL, P_SHR, P_LT, P_GT, P_LE, P_GE, P_EQ, P_NE,
    P_CARET, P_PIPE, P_ANDAND, P_OROR, P_QUESTION, P_COLON, P_SEMI, P_ELLIPSIS,
    P_ASSIGN, P_MUL_ASSIGN, P_DIV_ASSIGN, P_MOD_ASSIGN, P_ADD_ASSIGN, P_SUB_ASSIGN,
    P_SHL_ASSIGN, P_SHR_ASSIGN, P_AND_ASSIGN, P_XOR_ASSIGN, P_OR_ASSIGN,
    P_COMMA, P_HASH, P_HASHHASH
};

/* Token flags. */
#define TF_SPACE     1u /* white space, a comment or a new-line precedes the token */
#define TF_BOL       2u /* first token of a source line */
#define TF_DIRECTIVE 4u /* a '#' starting a directive, read while looking for '(' */
#define TF_APART     8u /* no TF_SPACE, yet not joined to the token before it: a macro
                         * replaced by nothing had white space before it, or lex.c has
                         * already reported the pair (dollar_joined, ppout.c) */

#define TF_AFTER    16u /* trailing separation from an empty assembly macro argument */

struct ident;
struct hideset;
struct macro;
struct binding;

struct tok {
    struct tok *next;
    const char *text;      /* spelling; not NUL-terminated */
    size_t len;
    struct ident *id;      /* TK_IDENT only */
    struct hideset *hs;    /* macros this token must not expand (C17 6.10.3.4) */
    const char *file;      /* presumed file name (#line applies) */
    unsigned line;         /* presumed line */
    unsigned char kind;    /* enum tok_kind */
    unsigned char punct;   /* enum punct for TK_PUNCT */
    unsigned char flags;   /* TF_* */
    unsigned short param;  /* in a macro body: 1 + parameter index, else 0 */
};

struct ident {
    struct ident *hash_next;
    const char *name;      /* NUL-terminated */
    size_t len;
    unsigned serial;       /* creation order; orders hide sets */
    struct macro *macro;   /* current definition or NULL */
    /* Used by the parser (cc.h) after preprocessing: */
    unsigned keyword;      /* enum keyword */
    struct binding *ord;   /* innermost binding as an ordinary identifier */
    struct binding *tag;   /* innermost binding as a tag */
    /* Used by semantic analysis (sema.h): */
    struct decl *ext;      /* the file's declaration of this name with linkage */
    struct node *label;    /* label of this name in the function `label_fn` */
    struct decl *label_fn;
};

struct hideset {
    struct hideset *next;  /* sorted by ident serial, shared tails */
    struct ident *id;
};

enum macro_builtin { MB_NONE, MB_FILE, MB_LINE };

struct macro {
    struct ident *name;
    struct ident **params; /* a variadic macro's last parameter is __VA_ARGS__ */
    unsigned nparams;
    struct tok *body;      /* replacement list */
    unsigned nbody;
    unsigned char funclike;
    unsigned char variadic;
    unsigned char builtin; /* enum macro_builtin */
    const char *file;      /* where it was defined */
    unsigned line;
};

struct srcfile {
    struct srcfile *cache_next;
    const char *path;      /* as opened; also the initial presumed name */
    const char *dir;       /* directory for "..." includes; "" is the current one */
    char *text;            /* after phases 1-2; ends in '\n' unless empty; NUL follows */
    size_t len;
    size_t *splices;       /* text offsets where a backslash-new-line was removed */
    size_t nsplices;
    struct ident *guard;   /* include guard macro, once known */
    unsigned char builtin; /* the <built-in> definitions: standard macros may be set */
};

/* Include guard detection states (lexer.guard_state). */
enum { GUARD_START, GUARD_INSIDE, GUARD_AFTER, GUARD_NONE };

struct lexer {
    struct srcfile *src;
    size_t pos;
    size_t line_pos;       /* text offset up to which phys_line is counted */
    unsigned phys_line;    /* physical line at line_pos */
    size_t splice_idx;
    long line_adjust;      /* presumed line = physical line + line_adjust (#line) */
    const char *name;      /* presumed file name */
    int bol;
    int directive;         /* return TK_NEWLINE at the end of a line */
    int tolerant;          /* skipped text: unterminated quotes are TK_OTHER */
    int va_args_ok;        /* a #define's parameters and replacement list: __VA_ARGS__ */
    unsigned cond_base;    /* conditional depth when the file was entered */
    int guard_state;
    struct ident *guard_name;
};

enum cond_state {
    COND_ACTIVE,  /* the current group is processed */
    COND_SEEKING, /* no group taken yet */
    COND_DONE,    /* a previous group was taken */
    COND_OUTER    /* the enclosing group is skipped */
};

struct cond {
    unsigned char state;
    unsigned char seen_else;
    const char *file;
    unsigned line;
};

/* A token stream: pending tokens first, then (if `source`) the files. */
struct tstream {
    struct tok *pending;
    int source;
    unsigned char carry; /* TF_BOL of a macro name whose replacement was empty */
};

/* Ways of reading raw tokens (macro.c, directive.c). */
enum raw_mode { RAW_NORMAL, RAW_PEEK, RAW_ARGS };

struct cc_buf {
    char *data;
    size_t len;
    size_t cap;
};

struct pp {
    struct cc_arena arena;
    FILE *diag;            /* diagnostics go here; NULL discards them */
    int errors;
    int fatal;
    int unsupported;       /* "not supported yet" diagnostics (not in PP_MAX_ERRORS) */
    int assembly;          /* the main file is assembly source (D-214); set before any push */

    struct ident **idtab;
    size_t idcap;
    size_t idcount;
    unsigned next_serial;
    struct ident *id_defined;
    struct ident *id_va_args;
    struct ident *id_pragma_op;

    const char **incdirs;
    size_t nincdirs;
    size_t capincdirs;

    struct lexer *files;   /* include stack, PP_MAX_INCLUDE_DEPTH entries */
    unsigned depth;
    unsigned includes;
    struct srcfile *cache;

    struct cond *conds;
    unsigned nconds;

    struct tstream main;
    struct tok eof;        /* shared TK_EOF; never linked or modified */
    unsigned long expansions;
    unsigned expand_depth;
};

/* diag.c */
void pp_error_at(struct pp *pp, const char *file, unsigned line, const char *fmt, ...);
void pp_fatal_at(struct pp *pp, const char *file, unsigned line, const char *fmt, ...);
void pp_error_tok(struct pp *pp, const struct tok *t, const char *fmt, ...);
void pp_fatal_tok(struct pp *pp, const struct tok *t, const char *fmt, ...);
void pp_error_here(struct pp *pp, const char *fmt, ...);
void pp_fatal_here(struct pp *pp, const char *fmt, ...);
void pp_unsupported_tok(struct pp *pp, const struct tok *t, const char *fmt, ...);
void *pp_alloc(struct pp *pp, size_t size);
char *pp_strndup(struct pp *pp, const char *s, size_t len);
struct tok *pp_new_tok(struct pp *pp, const struct tok *from);
int buf_append(struct pp *pp, struct cc_buf *buf, const char *s, size_t len);
int buf_putc(struct pp *pp, struct cc_buf *buf, char c);
int buf_append_file_name(struct pp *pp, struct cc_buf *buf, const char *name);

/* source.c */
struct srcfile *src_from_bytes(struct pp *pp, const char *path, const char *dir,
                               char *data, size_t len, size_t cap);
/* src_load() failures that are not errno values. */
#define SRC_DIAGNOSED   (-1)
#define SRC_NOT_REGULAR (-2)
#define SRC_TOO_LARGE   (-3)
#define SRC_CHANGED     (-4)
struct srcfile *src_load(struct pp *pp, const char *path, int *err);
const char *src_error_text(int err);
const char *src_dirname(struct pp *pp, const char *path);
void lexer_start(struct lexer *lx, struct srcfile *src, unsigned cond_base);
unsigned lexer_line(struct lexer *lx, size_t off);
int pp_trigraph_char(char c);
int pp_is_assembly(const char *path);

/* lex.c */
int lex_next(struct pp *pp, struct lexer *lx, struct tok *t, int header_ok);
int lex_first(struct pp *pp, const char *text, size_t len, struct tok *t);
int lex_buffer(struct pp *pp, const char *text, size_t len, struct tok *t);
struct ident *pp_intern(struct pp *pp, const char *name, size_t len);

/* macro.c */
struct tok *expand_next(struct pp *pp, struct tstream *ts);
struct tok *next_raw(struct pp *pp, struct tstream *ts, int mode);
struct tok *expand_list(struct pp *pp, struct tok *list);
struct tok *copy_list(struct pp *pp, const struct tok *list);
int macro_define(struct pp *pp, struct lexer *lx, const struct tok *hash);
int macro_undef(struct pp *pp, struct lexer *lx);
int macro_add_builtin(struct pp *pp, const char *name, int kind);
int tok_spell_eq(const struct tok *a, const struct tok *b);
int would_paste(struct pp *pp, const struct tok *a, const struct tok *b);

/* directive.c */
struct tok *pp_source_token(struct pp *pp, int mode);
struct tok *run_directive(struct pp *pp, struct tok *hash);
struct tok *read_line(struct pp *pp, struct lexer *lx);
int pp_skipping(const struct pp *pp);

/* ppexpr.c: evaluates an expanded #if line; 1 true, 0 false (also after an error). */
int pp_eval_if(struct pp *pp, struct tok *line, const struct tok *where);

/* Public interface (directive.c). */
int pp_init(struct pp *pp, size_t memory_limit, FILE *diag);
int pp_add_include_dir(struct pp *pp, const char *dir);
int pp_push_file(struct pp *pp, const char *path);
int pp_push_buffer(struct pp *pp, const char *name, const char *dir, const char *text,
                   size_t len, int builtin);
int pp_push_command_line(struct pp *pp, const char *text, size_t len);
int pp_push_predefined(struct pp *pp);
struct tok *pp_next(struct pp *pp);
void pp_release(struct pp *pp);

/* ppout.c: the whole translation unit as -E text; -1 after errors, else 0, or 1 when
 * a '#' from macro replacement had to start an output line (the text then does not
 * read back as the same tokens; see ppout.c). */
int pp_write_text(struct pp *pp, struct cc_buf *out, int line_markers);

#endif
