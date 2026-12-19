/*
 * slopcc --dump-types: the analysed translation unit as stable text (docs/slopcc/README.md
 * §9, the oracle of tests/slopcc/sema/NAME.types). One construct per line, children
 * indented by two spaces; types in words as in --dump-tree; locations are line
 * numbers (FILE:LINE outside the main file).
 *
 *   struct S@1: size 8, align 4
 *     member 2 c: char @0
 *     member 3 b: unsigned int @1.0:3      (bit-field: byte 1, bit 0, width 3)
 *   var 5 x: int [external, static, definition]
 *     init @0: int
 *       int 1: int = 1
 *   definition 7 f: function(void) returning int [external]
 *     block 7
 *       return 8
 *         convert promote: int
 *           name c@6: char lvalue
 *
 * Every expression is a tree of lines `KIND DETAILS: TYPE [lvalue] [= VALUE |
 * constant]`, the type being the one semantic analysis gave it (qualified for an
 * lvalue). `= VALUE` is the value of an integer constant expression, `constant` marks
 * an arithmetic constant expression, `= <undefined>` an integer constant expression
 * whose evaluation is undefined, `= VALUE (comma: ...)` a comma operator with constant
 * operands, or an expression containing one where it is evaluated (a constant
 * expression only where it is not evaluated, 6.6p3). An arithmetic constant expression
 * shows the same as `constant <undefined>` and `constant (comma: ...)`, and `constant
 * <maybe undefined>` when such an operand is evaluated or not depending on a floating
 * condition (sconst.c). Implicit conversions are `convert REASON` lines above
 * their operand: decay, function, null, pointer, promote, arith, assign, default-arg.
 * Initializers are listed flattened (sinit.c): `init @OFFSET[.BIT:WIDTH]: TYPE`, or
 * `init @OFFSET: TYPE zero-fill` for an element that zeroes the subobject.
 *
 * Recursion is bounded like the analysis: expressions by CC_MAX_TREE_DEPTH (plus the
 * inserted conversions), statements by CC_MAX_NEST.
 */

#include <stdio.h>
#include <string.h>

#include "sema.h"

struct tdumper {
    struct sema *s;
    struct cc_buf *out;
    int (*flush)(void *ctx, const char *data, size_t len);
    void *ctx;
    int failed;
};

/* The text goes out in pieces of about 1 MiB, so a large translation unit's dump
 * does not have to fit in the arena next to the tree. */
#define TDUMP_CHUNK ((size_t)1 << 20)

static void drain(struct tdumper *w)
{
    if (!w->failed && w->out->len != 0) {
        if (w->flush(w->ctx, w->out->data, w->out->len) < 0)
            w->failed = 1;
        w->out->len = 0;
    }
}

static void put(struct tdumper *w, const char *t, size_t n)
{
    if (!w->failed && buf_append(w->s->pp, w->out, t, n) < 0)
        w->failed = 1;
    if (w->out->len >= TDUMP_CHUNK)
        drain(w);
}

static void puts_(struct tdumper *w, const char *t)
{
    put(w, t, strlen(t));
}

static void putu(struct tdumper *w, unsigned long long v)
{
    char num[32];
    int n = snprintf(num, sizeof num, "%llu", v);

    if (n > 0)
        put(w, num, (size_t)n);
}

static void indent(struct tdumper *w, unsigned level)
{
    unsigned i;

    for (i = 0; i < level; i++)
        put(w, "  ", 2);
}

static void loc(struct tdumper *w, const char *file, unsigned line)
{
    if (file != NULL && strcmp(file, w->s->p->main_file) != 0) {
        puts_(w, file);
        put(w, ":", 1);
    }
    putu(w, line);
}

static void type(struct tdumper *w, const struct type *t)
{
    if (t == NULL) {
        puts_(w, "<none>");
        return;
    }
    if (!w->failed)
        type_text(w->s->p, w->out, t);
}

static void ident(struct tdumper *w, const struct ident *id)
{
    if (id != NULL)
        put(w, id->name, id->len);
    else
        puts_(w, "(anonymous)");
}

static void ref(struct tdumper *w, const struct ident *id, const struct decl *d)
{
    ident(w, id);
    if (d != NULL && !d->builtin) {
        put(w, "@", 1);
        loc(w, d->file, d->line);
    }
}

static void string(struct tdumper *w, const struct strlit *str)
{
    static const char *const prefix[] = { "", "u8", "L", "u", "U" };
    size_t i;

    puts_(w, prefix[str->prefix]);
    put(w, "\"", 1);
    for (i = 0; i < str->count; i++) {
        uint32_t u = str->units[i];

        if (u >= 0x20 && u < 0x7f && u != '"' && u != '\\') {
            char c = (char)u;

            put(w, &c, 1);
        } else {
            char hex[16];
            int n = snprintf(hex, sizeof hex, "\\x{%lx}", (unsigned long)u);

            if (n > 0)
                put(w, hex, (size_t)n);
        }
    }
    put(w, "\"", 1);
}

static const char *op_text(int punct)
{
    static const char *const text[] = {
        "", "[", "]", "(", ")", "{", "}", ".", "->", "++", "--", "&", "*", "+", "-", "~",
        "!", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=", "^", "|", "&&",
        "||", "?", ":", ";", "...", "=", "*=", "/=", "%=", "+=", "-=", "<<=", ">>=",
        "&=", "^=", "|=", ",", "#", "##"
    };

    return punct >= 0 && (size_t)punct < sizeof text / sizeof text[0] ? text[punct] : "?";
}

static const char *conv_text(int reason)
{
    static const char *const text[] = {
        "decay", "function", "null", "pointer", "promote", "arith", "assign", "default-arg"
    };

    return reason >= 0 && reason <= CV_DEFAULT_ARG ? text[reason] : "?";
}

static void texpr(struct tdumper *w, unsigned level, const struct node *n);
static void elems(struct tdumper *w, unsigned level, const struct init_elem *e);

static void value_suffix(struct tdumper *w, const struct node *n)
{
    if (n->lv)
        puts_(w, " lvalue");
    if (n->cst == CK_INT && is_integer(n->ety)) {
        if (n->cerr != CE_NONE && n->cerr != CE_COMMA) {
            puts_(w, " = <undefined>");
        } else {
            char text[48];

            if (ci_to_text(node_value(n), is_signed_kind(int_kind(n->ety)), text,
                           sizeof text) == 0) {
                puts_(w, " = ");
                puts_(w, text);
                if (n->cerr == CE_COMMA)
                    puts_(w, " (comma: not a constant expression where evaluated)");
            }
        }
    } else if (n->cst != CK_NONE) {
        puts_(w, " constant");
        if (n->known && (n->cerr == CE_NONE || n->cerr == CE_COMMA)) {
            char text[64];

            if (is_floating(n->ety))
                fv_text(fv_decode(n->ety->kind, n->ival, n->ihi), text, sizeof text);
            else if (ci_to_text(node_value(n), is_signed_kind(int_kind(n->ety)), text,
                                sizeof text) != 0)
                text[0] = '\0';
            puts_(w, " = ");
            puts_(w, text);
        }
        if (n->cerr == CE_COMMA)
            puts_(w, " (comma: not a constant expression where evaluated)");
        else if (n->cerr == CE_UNDECIDED)
            puts_(w, " <maybe undefined>");
        else if (n->cerr != CE_NONE)
            puts_(w, " <undefined>");
    }
}

static void head(struct tdumper *w, unsigned level, const struct node *n)
{
    static const char *const unary_name[] = { "address", "deref", "plus", "negate",
                                              "bitnot", "not", "preinc", "predec" };

    indent(w, level);
    switch (n->kind) {
    case N_IDENT: puts_(w, "name "); ref(w, n->name, n->decl); break;
    case N_INT: puts_(w, "int "); putu(w, n->ival); break;
    case N_CHAR: puts_(w, "char"); break;
    case N_FLOAT: puts_(w, "float "); put(w, n->text, n->len); break;
    case N_STRING: puts_(w, "string "); string(w, n->str); break;
    case N_GENERIC: puts_(w, "generic"); break;
    case N_CALL: puts_(w, "call"); break;
    case N_INDEX: puts_(w, "index"); break;
    case N_MEMBER:
        puts_(w, "member ");
        puts_(w, n->op == P_DOT ? "." : "->");
        ident(w, n->name);
        puts_(w, " @");
        putu(w, n->off);
        if (n->decl != NULL && n->decl->bitfield) {
            put(w, ".", 1);
            putu(w, n->decl->bit);
            put(w, ":", 1);
            putu(w, n->decl->bwidth);
        }
        break;
    case N_POSTINC: puts_(w, "postinc"); break;
    case N_POSTDEC: puts_(w, "postdec"); break;
    case N_COMPOUND: puts_(w, "compound-literal"); break;
    case N_UNARY: {
        int i = n->op == P_AMP ? 0 : n->op == P_STAR ? 1 : n->op == P_PLUS ? 2 :
                n->op == P_MINUS ? 3 : n->op == P_TILDE ? 4 : n->op == P_NOT ? 5 :
                n->op == P_INC ? 6 : 7;

        puts_(w, unary_name[i]);
        break;
    }
    case N_SIZEOF_EXPR: puts_(w, "sizeof"); break;
    case N_SIZEOF_TYPE: puts_(w, "sizeof "); type(w, n->type); break;
    case N_ALIGNOF: puts_(w, "_Alignof "); type(w, n->type); break;
    case N_CAST: puts_(w, "cast"); break;
    case N_BINARY: puts_(w, "binary "); puts_(w, op_text(n->op)); break;
    case N_COND: puts_(w, "cond"); break;
    case N_ASSIGN:
        puts_(w, "assign ");
        puts_(w, op_text(n->op));
        if (n->cty != NULL) {
            puts_(w, " in ");
            type(w, n->cty);
        }
        break;
    case N_COMMA: puts_(w, "comma"); break;
    case N_BUILTIN:
        puts_(w, "builtin ");
        ident(w, n->name);
        if (n->builtin == B_VA_ARG || n->builtin == B_OFFSETOF) {
            const struct node *d;

            puts_(w, " (");
            type(w, n->type);
            for (d = n->builtin == B_OFFSETOF ? n->b : NULL; d != NULL; d = d->next) {
                if (d->name != NULL) {
                    puts_(w, d == n->b ? ", " : ".");
                    ident(w, d->name);
                } else {
                    puts_(w, "[...]");
                }
            }
            put(w, ")", 1);
        }
        break;
    case N_CONV: puts_(w, "convert "); puts_(w, conv_text(n->op)); break;
    default: puts_(w, "<error>"); break;
    }
    puts_(w, ": ");
    type(w, n->ety);
    value_suffix(w, n);
    put(w, "\n", 1);
}

static void texpr(struct tdumper *w, unsigned level, const struct node *n)
{
    const struct node *c;

    if (n == NULL || w->failed)
        return;
    head(w, level, n);
    switch (n->kind) {
    case N_GENERIC:
        texpr(w, level + 1, n->a);
        if (n->c != NULL) {
            indent(w, level + 1);
            puts_(w, "selected:\n");
            texpr(w, level + 2, n->c);
        }
        break;
    case N_CALL:
        texpr(w, level + 1, n->a);
        for (c = n->b; c != NULL; c = c->next)
            texpr(w, level + 1, c);
        break;
    case N_BUILTIN:
        for (c = n->a; c != NULL; c = c->next)
            texpr(w, level + 1, c);
        if (n->builtin == B_OFFSETOF) {
            for (c = n->b; c != NULL; c = c->next) {
                if (c->name == NULL)
                    texpr(w, level + 1, c->a);
            }
        }
        break;
    case N_COMPOUND:
        if (n->decl != NULL)
            elems(w, level + 1, n->decl->elems);
        break;
    case N_SIZEOF_TYPE: case N_ALIGNOF:
        break;
    default:
        if (n->kind == N_IDENT || n->kind == N_INT || n->kind == N_CHAR ||
            n->kind == N_FLOAT || n->kind == N_STRING)
            break;
        texpr(w, level + 1, n->a);
        texpr(w, level + 1, n->b);
        texpr(w, level + 1, n->c);
        break;
    }
}

static void elems(struct tdumper *w, unsigned level, const struct init_elem *e)
{
    for (; e != NULL && !w->failed; e = e->next) {
        indent(w, level);
        puts_(w, "init @");
        putu(w, e->offset);
        if (e->width != 0) {
            put(w, ".", 1);
            putu(w, e->bit);
            put(w, ":", 1);
            putu(w, e->width);
        }
        puts_(w, ": ");
        type(w, e->type);
        if (e->expr == NULL) {
            puts_(w, " zero-fill\n");
            continue;
        }
        put(w, "\n", 1);
        texpr(w, level + 1, e->expr);
    }
}

/* ------------------------------------------------------------ declarations */

static void flags(struct tdumper *w, const struct decl *d)
{
    static const char *const linkage[] = { "none", "internal", "external" };
    static const char *const duration[] = { "", "static", "thread", "automatic" };

    if (d->kind == D_TYPEDEF)
        return;
    puts_(w, " [");
    puts_(w, linkage[d->linkage]);
    if (d->kind == D_VAR || d->kind == D_PARAM) {
        puts_(w, ", ");
        puts_(w, duration[d->duration]);
        puts_(w, d->defined ? ", definition" : d->tentative ? ", tentative" : ", declaration");
        if (d->oalign != 0) {
            puts_(w, ", align ");
            putu(w, d->oalign);
        }
    }
    put(w, "]", 1);
}

static void decl_line(struct tdumper *w, unsigned level, const char *word, const struct decl *d)
{
    indent(w, level);
    puts_(w, word);
    put(w, " ", 1);
    loc(w, d->file, d->line);
    put(w, " ", 1);
    ident(w, d->name);
    puts_(w, ": ");
    type(w, d->type);
    flags(w, d);
    put(w, "\n", 1);
    elems(w, level + 1, d->elems);
}

static void tag_layout(struct tdumper *w, unsigned level, const struct tag *tag)
{
    const struct decl *d;

    indent(w, level);
    puts_(w, tag->kind == TY_STRUCT ? "struct " : tag->kind == TY_UNION ? "union " : "enum ");
    ident(w, tag->name);
    put(w, "@", 1);
    loc(w, tag->file, tag->line);
    if (!tag->complete) {
        puts_(w, ": incomplete\n");
        return;
    }
    if (tag->kind == TY_ENUM) {
        puts_(w, ": ");
        puts_(w, tag->under == TY_INT ? "int" : "unsigned int");
        put(w, "\n", 1);
        for (d = tag->enumerators; d != NULL; d = d->next) {
            char text[32];

            indent(w, level + 1);
            puts_(w, "enumerator ");
            loc(w, d->file, d->line);
            put(w, " ", 1);
            ident(w, d->name);
            puts_(w, " = ");
            if (ci_to_text(ci_i64(d->evalue), 1, text, sizeof text) == 0)
                puts_(w, text);
            put(w, "\n", 1);
        }
        return;
    }
    puts_(w, ": size ");
    putu(w, tag->size);
    puts_(w, ", align ");
    putu(w, tag->align);
    if (tag->packed)
        puts_(w, ", packed");
    if (tag->has_flex)
        puts_(w, ", flexible");
    put(w, "\n", 1);
    for (d = tag->members; d != NULL; d = d->next) {
        indent(w, level + 1);
        if (d->kind == D_NONE) {
            puts_(w, "static_assert ");
            loc(w, d->file, d->line);
            put(w, "\n", 1);
            continue;
        }
        puts_(w, "member ");
        loc(w, d->file, d->line);
        put(w, " ", 1);
        ident(w, d->name);
        puts_(w, ": ");
        type(w, d->type);
        puts_(w, " @");
        putu(w, d->offset);
        if (d->bitfield) {
            put(w, ".", 1);
            putu(w, d->bit);
            put(w, ":", 1);
            putu(w, d->bwidth);
        }
        put(w, "\n", 1);
    }
}

static void tstmt(struct tdumper *w, unsigned level, const struct node *n);

static void with_expr(struct tdumper *w, unsigned level, const char *word, const struct node *n,
                      const struct node *e)
{
    indent(w, level);
    puts_(w, word);
    put(w, " ", 1);
    loc(w, n->file, n->line);
    put(w, "\n", 1);
    texpr(w, level + 1, e);
}

static void sub(struct tdumper *w, unsigned level, const char *word, const struct node *s)
{
    indent(w, level);
    puts_(w, word);
    puts_(w, ":\n");
    tstmt(w, level + 1, s);
}

static void tstmt(struct tdumper *w, unsigned level, const struct node *n)
{
    const struct node *i;
    const struct decl *d;

    if (n == NULL || w->failed)
        return;
    switch (n->kind) {
    case N_BLOCK:
        with_expr(w, level, "block", n, NULL);
        if (n->decl != NULL)
            decl_line(w, level + 1, "implicit", n->decl); /* __func__ */
        for (i = n->a; i != NULL; i = i->next)
            tstmt(w, level + 1, i);
        break;
    case N_DECL:
        if (n->decl == NULL) {
            indent(w, level);
            puts_(w, "declaration ");
            loc(w, n->file, n->line);
            puts_(w, ": ");
            type(w, n->type);
            put(w, "\n", 1);
        }
        for (d = n->decl; d != NULL; d = d->next)
            decl_line(w, level, d->kind == D_FUNC ? "function" : d->kind == D_TYPEDEF
                      ? "typedef" : "var", d);
        break;
    case N_TAGDEF:
        tag_layout(w, level, n->tag);
        break;
    case N_STATIC_ASSERT:
        with_expr(w, level, "static_assert", n, n->a);
        break;
    case N_FUNCDEF:
        decl_line(w, level, "definition", n->decl);
        for (d = n->decl->deftype != NULL ? n->decl->deftype->params : NULL; d != NULL;
             d = d->next) {
            indent(w, level + 1);
            puts_(w, "param ");
            loc(w, d->file, d->line);
            put(w, " ", 1);
            ident(w, d->name);
            puts_(w, ": ");
            type(w, d->type);
            put(w, "\n", 1);
        }
        tstmt(w, level + 1, n->decl->body);
        break;
    case N_EXPR:
        with_expr(w, level, "expr", n, n->a);
        break;
    case N_NULL:
        with_expr(w, level, "null", n, NULL);
        break;
    case N_IF:
        with_expr(w, level, "if", n, n->a);
        sub(w, level + 1, "then", n->b);
        for (i = n->d; i != NULL; i = i->next) {
            with_expr(w, level + 1, "else if", i, i->a);
            sub(w, level + 1, "then", i->b);
        }
        if (n->c != NULL)
            sub(w, level + 1, "else", n->c);
        break;
    case N_SWITCH: case N_WHILE: case N_DO:
        with_expr(w, level, n->kind == N_SWITCH ? "switch" : n->kind == N_WHILE ? "while"
                  : "do-while", n, n->a);
        sub(w, level + 1, "body", n->b);
        break;
    case N_CASE: case N_DEFAULT: case N_LABEL:
        /* a run of labels: each on its own line, then the statement */
        for (i = n; i != NULL; i = i->d) {
            if (i->kind == N_LABEL) {
                indent(w, level);
                puts_(w, "label ");
                loc(w, i->file, i->line);
                put(w, " ", 1);
                ident(w, i->name);
                put(w, "\n", 1);
            } else {
                with_expr(w, level, i->kind == N_CASE ? "case" : "default", i,
                          i->kind == N_CASE ? i->a : NULL);
            }
        }
        tstmt(w, level + 1, n->b);
        break;
    case N_FOR:
        with_expr(w, level, "for", n, NULL);
        if (n->a != NULL) {
            indent(w, level + 1);
            puts_(w, "init:\n");
            if (n->a->kind == N_EXPR)
                texpr(w, level + 2, n->a->a);
            else
                tstmt(w, level + 2, n->a);
        }
        if (n->b != NULL) {
            indent(w, level + 1);
            puts_(w, "cond:\n");
            texpr(w, level + 2, n->b);
        }
        if (n->c != NULL) {
            indent(w, level + 1);
            puts_(w, "step:\n");
            texpr(w, level + 2, n->c);
        }
        sub(w, level + 1, "body", n->d);
        break;
    case N_GOTO:
        indent(w, level);
        puts_(w, "goto ");
        loc(w, n->file, n->line);
        put(w, " ", 1);
        ident(w, n->name);
        put(w, "\n", 1);
        break;
    case N_CONTINUE: case N_BREAK:
        with_expr(w, level, n->kind == N_CONTINUE ? "continue" : "break", n, NULL);
        break;
    case N_RETURN:
        with_expr(w, level, "return", n, n->a);
        break;
    case N_ASM:
        with_expr(w, level, n->op ? "asm volatile" : "asm", n, NULL);
        for (i = n->a; i != NULL; i = i->next) {
            indent(w, level + 1);
            puts_(w, "output ");
            string(w, i->b->str);
            put(w, "\n", 1);
            texpr(w, level + 2, i->a);
        }
        for (i = n->c; i != NULL; i = i->next) {
            indent(w, level + 1);
            puts_(w, "input ");
            string(w, i->b->str);
            put(w, "\n", 1);
            texpr(w, level + 2, i->a);
        }
        break;
    default:
        with_expr(w, level, "<error>", n, NULL);
        break;
    }
}

/*
 * The analysed translation unit as text, handed to flush(ctx, data, len) in pieces
 * (`out` is the buffer they are built in). 0 on success, -1 if flush or the memory
 * limit failed.
 */
int cc_dump_types(struct sema *s, struct cc_buf *out,
                  int (*flush)(void *ctx, const char *data, size_t len), void *ctx)
{
    struct tdumper w;
    const struct node *n;

    w.s = s;
    w.out = out;
    w.flush = flush;
    w.ctx = ctx;
    w.failed = 0;
    for (n = s->p->top; n != NULL && !w.failed; n = n->next)
        tstmt(&w, 0, n);
    drain(&w);
    return w.failed ? -1 : 0;
}
