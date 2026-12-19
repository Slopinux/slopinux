/*
 * The GCC extensions Slopinux's sources use (owner decision of 2026-12-06: slopcc
 * supports them; docs/slopcc/README.md §5 lists every use and the sub-item that generates
 * code for it).
 *
 * __attribute__ (( attribute-list )), in declaration specifiers, after a declarator,
 * after `struct`/`union`/`enum` or a member list, and as a statement
 * (`__attribute__((fallthrough));`). The attributes kept in the tree are noreturn,
 * noinline, fallthrough, format (archetype, string-index, first-to-check), packed and
 * aligned [(N)]; `__name__` is the same as `name`. Any other attribute is an error,
 * so nothing is silently dropped. Where an attribute is allowed to apply is checked
 * in 14c.
 *
 * __asm__ [volatile|__volatile__|inline] ( template [: outputs [: inputs [: clobbers]]] )
 * as a statement, operands `[name] "constraint" ( expression )`; at file scope only
 * `__asm__ ( template ) ;` (a basic asm, D-200). `asm goto` and asm labels on
 * declarations are not used by the sources and are diagnosed as not supported yet.
 */

#include <string.h>

#include "cc.h"

static const struct {
    const char *name;
    unsigned char kind;
} known[] = {
    { "noreturn", A_NORETURN }, { "noinline", A_NOINLINE },
    { "fallthrough", A_FALLTHROUGH }, { "format", A_FORMAT }, { "packed", A_PACKED },
    { "aligned", A_ALIGNED }
};

/* Strips GCC's optional surrounding "__" from an attribute or archetype name. */
static void plain_name(const struct tok *t, const char **s, size_t *n)
{
    *s = t->text;
    *n = t->len;
    if (*n > 4 && (*s)[0] == '_' && (*s)[1] == '_' && (*s)[*n - 1] == '_' &&
        (*s)[*n - 2] == '_') {
        *s += 2;
        *n -= 4;
    }
}

static int attr_kind(const struct tok *t)
{
    const char *s;
    size_t n, i;

    plain_name(t, &s, &n);
    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (strlen(known[i].name) == n && memcmp(known[i].name, s, n) == 0)
            return known[i].kind;
    }
    return -1;
}

static int one_attribute(struct parser *p, struct attr ***tail)
{
    struct tok *name = peek(p, 0);
    struct attr *a;
    char buf[48];
    int kind;

    if (name->kind != TK_IDENT) {
        syntax(p, name, "expected an attribute name before %s", tok_spell(name, buf, sizeof buf));
        return -1;
    }
    (void)next(p);
    kind = attr_kind(name);
    if (kind < 0) {
        syntax(p, name, "unknown attribute %s", tok_spell(name, buf, sizeof buf));
        return -1;
    }
    a = cc_alloc(p, sizeof *a);
    if (a == NULL)
        return -1;
    a->kind = (unsigned char)kind;
    a->file = name->file;
    a->line = name->line;
    if (kind == A_FORMAT) {
        struct tok *arch;
        struct node *x, *y;

        if (expect(p, P_LPAREN, "'(' after 'format'") < 0)
            return -1;
        arch = peek(p, 0);
        if (arch->kind != TK_IDENT) {
            syntax(p, arch, "expected a format archetype before %s",
                   tok_spell(arch, buf, sizeof buf));
            return -1;
        }
        (void)next(p);
        {
            const char *s;
            size_t len;

            plain_name(arch, &s, &len);
            a->arch = pp_intern(p->pp, s, len);
            if (a->arch == NULL)
                return -1;
        }
        if (expect(p, P_COMMA, "','") < 0 || (x = parse_const_expr(p)) == NULL ||
            expect(p, P_COMMA, "','") < 0 || (y = parse_const_expr(p)) == NULL ||
            expect(p, P_RPAREN, "')'") < 0)
            return -1;
        x->next = y;
        a->args = x;
    } else if (kind == A_ALIGNED) {
        if (accept(p, P_LPAREN)) {
            a->args = parse_const_expr(p);
            if (a->args == NULL || expect(p, P_RPAREN, "')'") < 0)
                return -1;
        }
    } else if (is_punct(p, P_LPAREN)) {
        syntax(p, peek(p, 0), "attribute %s takes no arguments",
               tok_spell(name, buf, sizeof buf));
        return -1;
    }
    **tail = a;
    *tail = &a->next;
    return 0;
}

/*
 * Every __attribute__ (( ... )) at the current position, appended in source order at
 * *tail (the `next` slot of a list's last element, or its head), which is advanced.
 * Returns -1 after a fatal error.
 */
int parse_attributes(struct parser *p, struct attr ***tail)
{
    while (is_keyword(p, KW_ATTRIBUTE)) {
        (void)next(p);
        if (expect(p, P_LPAREN, "'((' after '__attribute__'") < 0 ||
            expect(p, P_LPAREN, "'((' after '__attribute__'") < 0)
            return -1;
        while (!is_punct(p, P_RPAREN)) {
            if (!is_punct(p, P_COMMA) && one_attribute(p, tail) < 0)
                return -1;
            if (!accept(p, P_COMMA))
                break;
        }
        if (expect(p, P_RPAREN, "'))'") < 0 || expect(p, P_RPAREN, "'))'") < 0)
            return -1;
    }
    return 0;
}

/* Skips a balanced ( ... ) at the current token after a "not supported" report. */
static int skip_parens(struct parser *p)
{
    unsigned depth = 0;

    do {
        struct tok *t = next(p);

        if (t->kind == TK_EOF) {
            syntax(p, t, "expected ')' at end of input");
            return -1;
        }
        if (is_punct_tok(t, P_LPAREN))
            depth++;
        else if (is_punct_tok(t, P_RPAREN))
            depth--;
    } while (depth != 0);
    return 0;
}

/* __attribute__ (into d->attrs_after) and asm labels after a declarator. */
int skip_gnu_decl_suffix(struct parser *p, struct decl *d)
{
    struct attr **tail = &d->attrs_after;

    while (*tail != NULL)
        tail = &(*tail)->next;
    for (;;) {
        if (is_keyword(p, KW_ATTRIBUTE)) {
            if (parse_attributes(p, &tail) < 0)
                return -1;
        } else if (is_keyword(p, KW_ASM)) {
            unsupported(p, peek(p, 0), "an __asm__ label on a declaration");
            (void)next(p);
            if (!is_punct(p, P_LPAREN)) {
                syntax(p, peek(p, 0), "expected '(' after '__asm__'");
                return -1;
            }
            if (skip_parens(p) < 0)
                return -1;
        } else {
            return 0;
        }
    }
}

static struct node *asm_string(struct parser *p, const char *what)
{
    struct tok *t = peek(p, 0);
    char buf[48];

    if (t->kind != TK_STRING) {
        syntax(p, t, "expected %s (a string literal) before %s", what,
               tok_spell(t, buf, sizeof buf));
        return NULL;
    }
    return parse_strings(p);
}

/* Operands of an extended asm, up to the next ':' or ')'. */
static int asm_operands(struct parser *p, struct node **list)
{
    struct node *tail = NULL;

    if (is_punct(p, P_COLON) || is_punct(p, P_RPAREN))
        return 0;
    do {
        struct tok *at = peek(p, 0);
        struct node *op = new_node(p, N_ASM_OPERAND, at);

        if (op == NULL)
            return -1;
        if (accept(p, P_LBRACKET)) {
            struct tok *name = peek(p, 0);
            char buf[48];

            if (name->kind != TK_IDENT) {
                syntax(p, name, "expected an operand name before %s",
                       tok_spell(name, buf, sizeof buf));
                return -1;
            }
            op->name = next(p)->id;
            if (expect(p, P_RBRACKET, "']'") < 0)
                return -1;
        }
        op->b = asm_string(p, "an operand constraint");
        if (op->b == NULL || expect(p, P_LPAREN, "'(' and an operand") < 0)
            return -1;
        op->a = parse_expr(p);
        if (op->a == NULL || expect(p, P_RPAREN, "')'") < 0)
            return -1;
        (void)node_list_append(list, &tail, op);
    } while (accept(p, P_COMMA));
    return 0;
}

/* __asm__ statement; at the keyword. */
struct node *parse_asm_statement(struct parser *p)
{
    struct tok *kw = next(p);
    struct node *n = new_node(p, N_ASM, kw), *tail = NULL;

    if (n == NULL)
        return NULL;
    for (;;) {
        int q = tok_keyword(peek(p, 0));

        if (q == KW_VOLATILE || q == KW_VOLATILE_GNU) {
            n->op = 1;
        } else if (q == KW_INLINE) {
            unsupported(p, peek(p, 0), "asm inline");
        } else if (q == KW_GOTO) {
            unsupported(p, peek(p, 0), "asm goto");
            (void)next(p);
            if (skip_parens(p) < 0 || expect(p, P_SEMI, "';'") < 0)
                return NULL;
            return n;
        } else {
            break;
        }
        (void)next(p);
    }
    if (expect(p, P_LPAREN, "'(' after '__asm__'") < 0)
        return NULL;
    n->b = asm_string(p, "an assembler template");
    if (n->b == NULL)
        return NULL;
    if (accept(p, P_COLON)) {
        if (asm_operands(p, &n->a) < 0)
            return NULL;
        if (accept(p, P_COLON)) {
            if (asm_operands(p, &n->c) < 0)
                return NULL;
            if (accept(p, P_COLON) && !is_punct(p, P_RPAREN)) {
                do {
                    struct node *s = asm_string(p, "a clobber");

                    if (s == NULL)
                        return NULL;
                    (void)node_list_append(&n->d, &tail, s);
                } while (accept(p, P_COMMA));
            }
            if (is_punct(p, P_COLON)) {
                /* asm goto labels: skip to the closing parenthesis */
                unsigned depth = 0;

                unsupported(p, peek(p, 0), "asm goto labels");
                while (depth != 0 || !is_punct(p, P_RPAREN)) {
                    struct tok *t = next(p);

                    if (t->kind == TK_EOF)
                        break;
                    if (is_punct_tok(t, P_LPAREN))
                        depth++;
                    else if (is_punct_tok(t, P_RPAREN))
                        depth--;
                }
            }
        }
    }
    if (expect(p, P_RPAREN, "')' after the asm operands") < 0 ||
        expect(p, P_SEMI, "';' after an asm statement") < 0)
        return NULL;
    return n;
}

/*
 * __asm__ ( template ) ; at file scope; at the keyword. A basic asm: its template is
 * copied to the assembler output without `%` substitution (GCC's documentation, "Basic
 * Asm"). Qualifiers are refused, as in GCC. Operands are refused too, although GCC 16
 * accepts them here; no source uses them (D-200).
 */
struct node *parse_file_asm(struct parser *p)
{
    struct tok *kw = next(p), *t = peek(p, 0);
    struct node *n = new_node(p, N_ASM, kw);
    int q = tok_keyword(t);
    char buf[48];

    if (n == NULL)
        return NULL;
    if (q == KW_VOLATILE || q == KW_VOLATILE_GNU || q == KW_INLINE || q == KW_GOTO) {
        syntax(p, t, "%s is not allowed on an __asm__ outside a function",
               tok_spell(t, buf, sizeof buf));
        return NULL;
    }
    if (expect(p, P_LPAREN, "'(' after '__asm__'") < 0)
        return NULL;
    n->b = asm_string(p, "an assembler template");
    if (n->b == NULL)
        return NULL;
    if (is_punct(p, P_COLON)) {
        syntax(p, peek(p, 0), "an __asm__ outside a function cannot have operands");
        return NULL;
    }
    if (expect(p, P_RPAREN, "')' after the assembler template") < 0 ||
        expect(p, P_SEMI, "';' after an __asm__ outside a function") < 0)
        return NULL;
    return n;
}
