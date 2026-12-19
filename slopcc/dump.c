/*
 * slopcc --dump-tree: the syntax tree as stable text (docs/slopcc/README.md §5, "Tree
 * dump"), one construct per line, children indented by two spaces. Locations are
 * line numbers, `FILE:LINE` outside the main file.
 *
 *   var 3 x: static array[10] of pointer to int
 *   function 5 f: function(a: int, ...) returning void [noreturn]
 *   definition 7 g: function(void) returning int
 *     block 7
 *       expr 8: (x@3 = (1 + (2 * y@4)))
 *
 * Expressions are fully parenthesized C on one line; an identifier is printed with
 * the location of the declaration it refers to (`x@3`), so scoping is visible.
 * Types are written in words, read inside out: `array[3] of pointer to function(int)
 * returning char`. Struct, union and enum types are `struct NAME@LOC` (the location of
 * the tag's first declaration); typedef names are `NAME@LOC`.
 *
 * Recursion is bounded: expressions and types by CC_MAX_TREE_DEPTH, statements by
 * CC_MAX_NEST.
 */

#include <stdio.h>
#include <string.h>

#include "cc.h"

struct dumper {
    struct parser *p;
    struct cc_buf *out;
    const struct scope *scope; /* the scope whose item list is being written */
    int failed;
};

static void put(struct dumper *w, const char *s, size_t n)
{
    if (!w->failed && buf_append(w->p->pp, w->out, s, n) < 0)
        w->failed = 1;
}

static void puts_(struct dumper *w, const char *s)
{
    put(w, s, strlen(s));
}

static void putu(struct dumper *w, unsigned long long v)
{
    char num[32];
    int n = snprintf(num, sizeof num, "%llu", v);

    if (n > 0)
        put(w, num, (size_t)n);
}

static void indent(struct dumper *w, unsigned level)
{
    unsigned i;

    for (i = 0; i < level; i++)
        put(w, "  ", 2);
}

/* A location: LINE in the main file, FILE:LINE elsewhere. */
static void loc(struct dumper *w, const char *file, unsigned line)
{
    if (file != NULL && strcmp(file, w->p->main_file) != 0) {
        puts_(w, file);
        put(w, ":", 1);
    }
    putu(w, line);
}

static void ident(struct dumper *w, const struct ident *id)
{
    if (id != NULL)
        put(w, id->name, id->len);
}

/* A reference to a declared name: NAME@LOC (builtins without a location). */
static void ref(struct dumper *w, const struct ident *id, const struct decl *d)
{
    ident(w, id);
    if (d == NULL) {
        puts_(w, "@?");
    } else if (!d->builtin) {
        put(w, "@", 1);
        loc(w, d->file, d->line);
    }
}

static void expr(struct dumper *w, const struct node *n);
static void type_words(struct dumper *w, const struct type *t);

static const char *const base_names[] = {
    "void", "_Bool", "char", "signed char", "unsigned char", "short", "unsigned short",
    "int", "unsigned int", "long", "unsigned long", "long long", "unsigned long long",
    "__int128", "unsigned __int128", "float", "double", "long double"
};

static void quals(struct dumper *w, unsigned q)
{
    if (q & Q_CONST)
        puts_(w, "const ");
    if (q & Q_VOLATILE)
        puts_(w, "volatile ");
    if (q & Q_RESTRICT)
        puts_(w, "restrict ");
    if (q & Q_ATOMIC)
        puts_(w, "_Atomic ");
}

static void tag_ref(struct dumper *w, const struct tag *tag)
{
    puts_(w, tag->kind == TY_STRUCT ? "struct " : tag->kind == TY_UNION ? "union " : "enum ");
    ident(w, tag->name);
    if (strcmp(tag->file, "<built-in>") != 0) {
        put(w, "@", 1);
        loc(w, tag->file, tag->line);
    }
}

static void params(struct dumper *w, const struct type *t)
{
    const struct decl *d;

    put(w, "(", 1);
    if (t->params == NULL && !t->variadic && t->proto == FN_PROTOTYPE)
        puts_(w, "void"); /* (void); () prints as () */
    for (d = t->params; d != NULL; d = d->next) {
        if (d != t->params)
            puts_(w, ", ");
        if (d->storage == SC_REGISTER)
            puts_(w, "register ");
        if (d->name != NULL) {
            ident(w, d->name);
            puts_(w, ": ");
        }
        type_words(w, d->type);
    }
    if (t->variadic)
        puts_(w, ", ...");
    put(w, ")", 1);
}

/* A type in words; iterative along the derivation chain. */
static void type_words(struct dumper *w, const struct type *t)
{
    while (t != NULL) {
        if (t->tdef != NULL) {
            quals(w, t->quals & ~(unsigned)t->tdef->type->quals);
            ref(w, t->tdef->name, t->tdef);
            return;
        }
        quals(w, t->quals);
        switch (t->kind) {
        case TY_POINTER:
            puts_(w, "pointer to ");
            break;
        case TY_ARRAY:
            puts_(w, "array[");
            if (t->array_static)
                puts_(w, "static ");
            quals(w, t->array_quals);
            if (t->alen_known)
                putu(w, t->alen); /* computed by semantic analysis */
            else if (t->size != NULL)
                expr(w, t->size);
            puts_(w, "] of ");
            break;
        case TY_FUNC:
            /* function(...) is a prototype, function() has no parameter information,
             * old-style function(...) an identifier list with its declared types */
            puts_(w, t->proto == FN_OLDSTYLE ? "old-style function" : "function");
            params(w, t);
            puts_(w, " returning ");
            break;
        case TY_STRUCT: case TY_UNION: case TY_ENUM:
            tag_ref(w, t->tag);
            return;
        case TY_ERROR:
            puts_(w, "<error>");
            return;
        default:
            puts_(w, base_names[t->kind]);
            return;
        }
        t = t->base;
    }
}

void type_text(struct parser *p, struct cc_buf *out, const struct type *t)
{
    struct dumper w;

    w.p = p;
    w.out = out;
    w.scope = NULL;
    w.failed = 0;
    type_words(&w, t);
}

/* ------------------------------------------------------------ expressions */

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

static void string(struct dumper *w, const struct strlit *s)
{
    static const char *const prefix[] = { "", "u8", "L", "u", "U" };
    unsigned width = s->prefix == SP_U16 ? 4 : (s->prefix == SP_L || s->prefix == SP_U32) ? 8 : 2;
    size_t i;

    puts_(w, prefix[s->prefix]);
    put(w, "\"", 1);
    for (i = 0; i < s->count; i++) {
        uint32_t u = s->units[i];

        if (u == '"' || u == '\\') {
            char e[2] = { '\\', (char)u };

            put(w, e, 2);
        } else if (u >= 0x20 && u < 0x7f) {
            char c = (char)u;

            put(w, &c, 1);
        } else {
            char hex[16];
            int n = snprintf(hex, sizeof hex, "\\x%0*lx", (int)width, (unsigned long)u);

            if (n > 0)
                put(w, hex, (size_t)n);
            /* a hexadecimal escape takes every hex digit after it: end the literal
             * so that it reads back as written ("a\x00" "bc") */
            if (i + 1 < s->count) {
                uint32_t v = s->units[i + 1];

                if ((v >= '0' && v <= '9') || (v >= 'a' && v <= 'f') || (v >= 'A' && v <= 'F'))
                    puts_(w, "\" \"");
            }
        }
    }
    put(w, "\"", 1);
}

static void init_list(struct dumper *w, const struct node *list)
{
    const struct node *item, *d;

    put(w, "{", 1);
    for (item = list->a; item != NULL; item = item->next) {
        if (item != list->a)
            puts_(w, ", ");
        for (d = item->a; d != NULL; d = d->next) {
            if (d->name != NULL) {
                put(w, ".", 1);
                ident(w, d->name);
            } else {
                put(w, "[", 1);
                expr(w, d->a);
                put(w, "]", 1);
            }
        }
        if (item->a != NULL)
            puts_(w, " = ");
        expr(w, item->b);
    }
    put(w, "}", 1);
}

static void args(struct dumper *w, const struct node *a)
{
    for (; a != NULL; a = a->next) {
        expr(w, a);
        if (a->next != NULL)
            puts_(w, ", ");
    }
}

static void expr(struct dumper *w, const struct node *n)
{
    if (n == NULL) {
        puts_(w, "<none>");
        return;
    }
    while (n->kind == N_CONV)
        n = n->a; /* inserted by semantic analysis: the operand as written */
    switch (n->kind) {
    case N_IDENT:
        ref(w, n->name, n->decl);
        break;
    case N_INT:
        putu(w, n->ival);
        if (n->type->kind != TY_INT) {
            put(w, ":", 1);
            type_words(w, n->type);
        }
        break;
    case N_CHAR: {
        static const char *const prefix[] = { "", "u8", "L", "u", "U" };

        puts_(w, prefix[n->op < 5 ? n->op : 0]);
        put(w, "'", 1);
        /* the value is the 64-bit two's complement of an int for plain and L
         * constants: print negative ones through unsigned arithmetic */
        if (n->type->kind == TY_INT && n->ival > (uint64_t)INT64_MAX) {
            put(w, "-", 1);
            putu(w, (uint64_t)0 - n->ival);
        } else {
            putu(w, n->ival);
        }
        put(w, "'", 1);
        break;
    }
    case N_FLOAT:
        put(w, n->text, n->len);
        put(w, ":", 1);
        type_words(w, n->type);
        break;
    case N_STRING:
        string(w, n->str);
        break;
    case N_GENERIC: {
        const struct node *a;

        puts_(w, "_Generic(");
        expr(w, n->a);
        for (a = n->b; a != NULL; a = a->next) {
            puts_(w, ", ");
            if (a->type != NULL)
                type_words(w, a->type);
            else
                puts_(w, "default");
            puts_(w, ": ");
            expr(w, a->a);
        }
        put(w, ")", 1);
        break;
    }
    case N_CALL:
        expr(w, n->a);
        put(w, "(", 1);
        args(w, n->b);
        put(w, ")", 1);
        break;
    case N_INDEX:
        expr(w, n->a);
        put(w, "[", 1);
        expr(w, n->b);
        put(w, "]", 1);
        break;
    case N_MEMBER:
        expr(w, n->a);
        puts_(w, n->op == P_DOT ? "." : "->");
        ident(w, n->name);
        break;
    case N_POSTINC: case N_POSTDEC:
        put(w, "(", 1);
        expr(w, n->a);
        puts_(w, n->kind == N_POSTINC ? "++)" : "--)");
        break;
    case N_COMPOUND:
        put(w, "(", 1);
        type_words(w, n->type);
        put(w, ")", 1);
        init_list(w, n->b);
        break;
    case N_UNARY:
        put(w, "(", 1);
        puts_(w, op_text(n->op));
        expr(w, n->a);
        put(w, ")", 1);
        break;
    case N_SIZEOF_EXPR:
        puts_(w, "(sizeof ");
        expr(w, n->a);
        put(w, ")", 1);
        break;
    case N_SIZEOF_TYPE: case N_ALIGNOF:
        puts_(w, n->kind == N_SIZEOF_TYPE ? "sizeof(" : "_Alignof(");
        type_words(w, n->type);
        put(w, ")", 1);
        break;
    case N_CAST:
        puts_(w, "((");
        type_words(w, n->type);
        puts_(w, ") ");
        expr(w, n->a);
        put(w, ")", 1);
        break;
    case N_BINARY: case N_ASSIGN:
        put(w, "(", 1);
        expr(w, n->a);
        put(w, " ", 1);
        puts_(w, op_text(n->op));
        put(w, " ", 1);
        expr(w, n->b);
        put(w, ")", 1);
        break;
    case N_COMMA:
        put(w, "(", 1);
        expr(w, n->a);
        puts_(w, ", ");
        expr(w, n->b);
        put(w, ")", 1);
        break;
    case N_COND:
        put(w, "(", 1);
        expr(w, n->a);
        puts_(w, " ? ");
        expr(w, n->b);
        puts_(w, " : ");
        expr(w, n->c);
        put(w, ")", 1);
        break;
    case N_BUILTIN: {
        const struct node *d;

        ident(w, n->name);
        put(w, "(", 1);
        if (n->builtin == B_OFFSETOF) {
            type_words(w, n->type);
            puts_(w, ", ");
            for (d = n->b; d != NULL; d = d->next) {
                if (d->name != NULL) {
                    if (d != n->b)
                        put(w, ".", 1);
                    ident(w, d->name);
                } else {
                    put(w, "[", 1);
                    expr(w, d->a);
                    put(w, "]", 1);
                }
            }
        } else {
            args(w, n->a);
            if (n->builtin == B_VA_ARG) {
                puts_(w, ", ");
                type_words(w, n->type);
            }
        }
        put(w, ")", 1);
        break;
    }
    case N_INIT_LIST:
        init_list(w, n);
        break;
    case N_ALIGNAS:
        puts_(w, "_Alignas(");
        if (n->type != NULL)
            type_words(w, n->type);
        else
            expr(w, n->a);
        put(w, ")", 1);
        break;
    default:
        puts_(w, "<error>");
        break;
    }
}

/* ----------------------------------------------------------- declarations */

static void attrs_labelled(struct dumper *w, const char *label, const struct attr *a)
{
    static const char *const names[] = {
        "noreturn", "noinline", "fallthrough", "format", "packed", "aligned"
    };

    if (a == NULL)
        return;
    puts_(w, " [");
    puts_(w, label);
    for (; a != NULL; a = a->next) {
        puts_(w, names[a->kind]);
        if (a->kind == A_FORMAT) {
            put(w, "(", 1);
            ident(w, a->arch);
            puts_(w, ", ");
            args(w, a->args);
            put(w, ")", 1);
        } else if (a->kind == A_ALIGNED && a->args != NULL) {
            put(w, "(", 1);
            expr(w, a->args);
            put(w, ")", 1);
        }
        if (a->next != NULL)
            puts_(w, ", ");
    }
    put(w, "]", 1);
}

/* Attributes of the specifiers, a tag or a statement: ` [a, b]`. */
static void attrs(struct dumper *w, const struct attr *a)
{
    attrs_labelled(w, "", a);
}

static void specifiers(struct dumper *w, const struct decl *d)
{
    static const char *const storage[] = { "", "", "extern ", "static ", "auto ", "register " };
    const struct node *a;

    puts_(w, storage[d->storage]);
    if (d->thread_local)
        puts_(w, "_Thread_local ");
    if (d->is_inline)
        puts_(w, "inline ");
    if (d->is_noreturn)
        puts_(w, "_Noreturn ");
    for (a = d->align; a != NULL; a = a->next) {
        expr(w, a);
        put(w, " ", 1);
    }
}

static void decl_line(struct dumper *w, unsigned level, const char *word, const struct decl *d)
{
    indent(w, level);
    puts_(w, word);
    put(w, " ", 1);
    loc(w, d->file, d->line);
    put(w, " ", 1);
    if (d->name != NULL)
        ident(w, d->name);
    else
        puts_(w, "(anonymous)");
    puts_(w, ": ");
    specifiers(w, d);
    type_words(w, d->type);
    if (d->width != NULL) {
        puts_(w, " : ");
        expr(w, d->width);
    }
    attrs(w, d->attrs);
    attrs_labelled(w, "after: ", d->attrs_after);
    put(w, "\n", 1);
    if (d->init != NULL) {
        indent(w, level + 1);
        puts_(w, "= ");
        expr(w, d->init);
        put(w, "\n", 1);
    }
}

static void static_assert_line(struct dumper *w, unsigned level, const char *file,
                               unsigned line, const struct node *e, const struct node *msg)
{
    indent(w, level);
    puts_(w, "static_assert ");
    loc(w, file, line);
    puts_(w, ": ");
    expr(w, e);
    puts_(w, ", ");
    expr(w, msg);
    put(w, "\n", 1);
}

static void tag_definition(struct dumper *w, unsigned level, const struct tag *tag)
{
    const struct decl *d;

    indent(w, level);
    puts_(w, "define ");
    loc(w, tag->def_file, tag->def_line);
    puts_(w, ": ");
    tag_ref(w, tag);
    attrs(w, tag->attrs);
    if (tag->scope != NULL && tag->scope != w->scope) {
        /* the tag belongs to a scope that has no item list of its own: parameters,
         * a controlling expression, a for declaration, a non-block substatement */
        static const char *const kind[] = { "file", "block", "parameters", "statement" };

        puts_(w, " (scope: ");
        puts_(w, kind[tag->scope->kind]);
        put(w, " ", 1);
        loc(w, tag->scope->file, tag->scope->line);
        put(w, ")", 1);
    }
    put(w, "\n", 1);
    for (d = tag->enumerators; d != NULL; d = d->next) {
        indent(w, level + 1);
        puts_(w, "enumerator ");
        loc(w, d->file, d->line);
        put(w, " ", 1);
        ident(w, d->name);
        attrs(w, d->attrs_after);
        if (d->value != NULL) {
            puts_(w, " = ");
            expr(w, d->value);
        }
        put(w, "\n", 1);
    }
    for (d = tag->members; d != NULL; d = d->next) {
        if (d->kind == D_NONE && d->assert_expr != NULL)
            static_assert_line(w, level + 1, d->file, d->line, d->assert_expr, d->assert_msg);
        else
            decl_line(w, level + 1, d->kind == D_NONE ? "member-none" : "member", d);
    }
}

static const char *decl_word(const struct decl *d)
{
    switch (d->kind) {
    case D_FUNC: return "function";
    case D_TYPEDEF: return "typedef";
    default: return "var";
    }
}

static void declaration(struct dumper *w, unsigned level, const struct node *n)
{
    const struct decl *d;

    if (n->decl == NULL) {
        /* only specifiers: a tag declaration (or nothing, diagnosed in 14c) */
        indent(w, level);
        puts_(w, "declaration ");
        loc(w, n->file, n->line);
        if (n->type != NULL) {
            puts_(w, ": ");
            type_words(w, n->type);
        }
        put(w, "\n", 1);
        return;
    }
    for (d = n->decl; d != NULL; d = d->next)
        decl_line(w, level, decl_word(d), d);
}

/* ------------------------------------------------------------- statements */

static void stmt(struct dumper *w, unsigned level, const struct node *n);

static void head(struct dumper *w, unsigned level, const char *word, const struct node *n)
{
    indent(w, level);
    puts_(w, word);
    put(w, " ", 1);
    loc(w, n->file, n->line);
}

static void head_expr(struct dumper *w, unsigned level, const char *word,
                      const struct node *n, const struct node *e)
{
    head(w, level, word, n);
    puts_(w, ": ");
    expr(w, e);
    put(w, "\n", 1);
}

static void labelled(struct dumper *w, unsigned level, const char *word, const struct node *s)
{
    indent(w, level);
    puts_(w, word);
    puts_(w, ":\n");
    stmt(w, level + 1, s);
}

static void asm_operands(struct dumper *w, unsigned level, const char *word,
                         const struct node *op)
{
    for (; op != NULL; op = op->next) {
        indent(w, level);
        puts_(w, word);
        puts_(w, ": ");
        if (op->name != NULL) {
            put(w, "[", 1);
            ident(w, op->name);
            puts_(w, "] ");
        }
        expr(w, op->b);
        puts_(w, " (");
        expr(w, op->a);
        puts_(w, ")\n");
    }
}

static void label_line(struct dumper *w, unsigned level, const struct node *l)
{
    if (l->kind == N_CASE) {
        head_expr(w, level, "case", l, l->a);
        return;
    }
    head(w, level, l->kind == N_DEFAULT ? "default" : "label", l);
    if (l->kind == N_LABEL) {
        put(w, " ", 1);
        ident(w, l->name);
    }
    put(w, "\n", 1);
}

static void stmt(struct dumper *w, unsigned level, const struct node *n)
{
    const struct node *i;

    switch (n->kind) {
    case N_BLOCK: {
        const struct scope *outer = w->scope;

        head(w, level, "block", n);
        put(w, "\n", 1);
        if (n->decl != NULL)
            decl_line(w, level + 1, "implicit", n->decl); /* __func__ */
        w->scope = n->scope;
        for (i = n->a; i != NULL; i = i->next)
            stmt(w, level + 1, i);
        w->scope = outer;
        break;
    }
    case N_DECL:
        declaration(w, level, n);
        break;
    case N_TAGDEF:
        tag_definition(w, level, n->tag);
        break;
    case N_STATIC_ASSERT:
        static_assert_line(w, level, n->file, n->line, n->a, n->b);
        break;
    case N_FUNCDEF:
        decl_line(w, level, "definition", n->decl);
        stmt(w, level + 1, n->decl->body);
        break;
    case N_EXPR:
        head_expr(w, level, "expr", n, n->a);
        break;
    case N_NULL:
        head(w, level, "null", n);
        attrs(w, n->attrs);
        put(w, "\n", 1);
        break;
    case N_IF:
        head_expr(w, level, "if", n, n->a);
        labelled(w, level + 1, "then", n->b);
        for (i = n->d; i != NULL; i = i->next) {
            head_expr(w, level + 1, "else if", i, i->a);
            labelled(w, level + 1, "then", i->b);
        }
        if (n->c != NULL)
            labelled(w, level + 1, "else", n->c);
        break;
    case N_SWITCH: case N_WHILE:
        head_expr(w, level, n->kind == N_SWITCH ? "switch" : "while", n, n->a);
        stmt(w, level + 1, n->b);
        break;
    case N_DO:
        head_expr(w, level, "do-while", n, n->a);
        stmt(w, level + 1, n->b);
        break;
    case N_CASE: case N_DEFAULT: case N_LABEL:
        /* a run of labels: each on its own line, then the statement */
        for (i = n; i != NULL; i = i->d)
            label_line(w, level, i);
        stmt(w, level + 1, n->b);
        break;
    case N_FOR:
        head(w, level, "for", n);
        put(w, "\n", 1);
        indent(w, level + 1);
        if (n->a == NULL) {
            puts_(w, "init: -\n");
        } else if (n->a->kind == N_EXPR) {
            puts_(w, "init: ");
            expr(w, n->a->a);
            put(w, "\n", 1);
        } else {
            puts_(w, "init:\n");
            stmt(w, level + 2, n->a);
        }
        indent(w, level + 1);
        puts_(w, "cond: ");
        if (n->b != NULL)
            expr(w, n->b);
        else
            put(w, "-", 1);
        put(w, "\n", 1);
        indent(w, level + 1);
        puts_(w, "step: ");
        if (n->c != NULL)
            expr(w, n->c);
        else
            put(w, "-", 1);
        put(w, "\n", 1);
        labelled(w, level + 1, "body", n->d);
        break;
    case N_GOTO:
        head(w, level, "goto", n);
        put(w, " ", 1);
        ident(w, n->name);
        put(w, "\n", 1);
        break;
    case N_CONTINUE: case N_BREAK:
        head(w, level, n->kind == N_CONTINUE ? "continue" : "break", n);
        put(w, "\n", 1);
        break;
    case N_RETURN:
        if (n->a != NULL) {
            head_expr(w, level, "return", n, n->a);
        } else {
            head(w, level, "return", n);
            put(w, "\n", 1);
        }
        break;
    case N_ASM:
        head(w, level, n->op ? "asm volatile" : "asm", n);
        puts_(w, ": ");
        expr(w, n->b);
        put(w, "\n", 1);
        asm_operands(w, level + 1, "output", n->a);
        asm_operands(w, level + 1, "input", n->c);
        for (i = n->d; i != NULL; i = i->next) {
            indent(w, level + 1);
            puts_(w, "clobber: ");
            expr(w, i);
            put(w, "\n", 1);
        }
        break;
    default:
        head(w, level, "<error>", n);
        put(w, "\n", 1);
        break;
    }
}

/* The whole translation unit as text; 0 on success. */
int cc_dump(struct parser *p, struct cc_buf *out)
{
    struct dumper w;
    const struct node *n;

    w.p = p;
    w.out = out;
    w.scope = p->file_scope;
    w.failed = 0;
    for (n = p->top; n != NULL && !w.failed; n = n->next)
        stmt(&w, 0, n);
    return w.failed ? -1 : 0;
}
