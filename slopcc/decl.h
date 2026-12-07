#ifndef SLOPCC_DECL_H
#define SLOPCC_DECL_H

/* Shared by the declaration parser's files: decl.c, tag.c (cc.h has the rest). */

#include "cc.h"

/* What a list of declaration specifiers may contain. */
enum { CTX_DECL, CTX_MEMBER, CTX_PARAM, CTX_TYPENAME };

/* How a declarator may be written. */
enum { DM_NAMED, DM_ABSTRACT, DM_EITHER };

/* One derivation of a declarator, in application order. */
struct dop {
    struct dop *next;
    const struct tok *at;
    unsigned char kind;       /* TY_POINTER, TY_ARRAY, TY_FUNC */
    unsigned char quals;      /* pointer */
    unsigned char array_static, array_quals;
    struct node *size;
    struct decl *params;
    unsigned nparams;
    unsigned char variadic;
    unsigned char proto;      /* enum fn_form */
    struct scope *pscope;     /* the parameters' prototype scope */
};

struct declarator {
    struct tok *name;         /* NULL when abstract */
    const struct tok *at;     /* where it starts */
    struct dop *head, *tail;
    struct dop *idlist_ok;    /* the one identifier list allowed (a definition's) */
};

int parse_specifiers(struct parser *p, struct specs *s, int ctx);
int declarator(struct parser *p, int mode, struct declarator *d);
struct type *apply(struct parser *p, struct type *t, const struct declarator *dc);
struct type *tag_specifier(struct parser *p, struct specs *s);

#endif
