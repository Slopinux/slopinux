/*
 * slopas: expressions, with GNU as precedence (highest first): unary - ~ +; then
 * * / % << >>; then | & ^; then + -. Arithmetic is 64-bit two's complement. The
 * value of an expression is `add - sub + c` (as_value): symbols may only be added or
 * subtracted, at most one each, and only constants take part in the other operators.
 * A symbol defined by .set as a constant counts as that constant. Operands are
 * numbers (decimal, 0x hex, 0b binary, 0 octal), symbols, `.` (the current position),
 * numeric local label references (1b, 1f) and parenthesised expressions. A symbol may
 * carry a TLS relocation operator (`x@tpoff`, `x@gottpoff`, `x@dtpoff`); then only
 * constants may be added to it or subtracted from it, and only instructions and .quad
 * accept the value.
 */

#include <string.h>

#include "as.h"

int as_is_symstart(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.';
}

int as_is_symchar(int c)
{
    return as_is_symstart(c) || (c >= '0' && c <= '9');
}

const char *as_skip_space(const char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

int as_value_const(const struct as_value *v)
{
    return v->add == NULL && v->sub == NULL;
}

static const char *const op_names[] = { "", "@tpoff", "@gottpoff", "@dtpoff" };

const char *as_op_name(int op)
{
    return op_names[op];
}

/* Refuses a value with a relocation operator where none is supported. */
int as_no_op(struct as *as, const struct as_value *v, const char *where)
{
    if (v->op == OP_NONE)
        return 0;
    as_error(as, "relocation operator %s is not supported in %s", as_op_name(v->op), where);
    return -1;
}

static int expr(struct as *as, const char **p, struct as_value *out, int depth);

/* Combines a + sign*b into out; at most one added and one subtracted symbol remain. */
static int add_values(struct as *as, struct as_value *a, const struct as_value *b, int sign)
{
    struct as_sym *adds[2], *subs[2];
    int na = 0, ns = 0, i, j;

    if ((a->op != OP_NONE && !as_value_const(b)) ||
        (b->op != OP_NONE && (!as_value_const(a) || sign < 0))) {
        as_error(as, "only constants can be added to %s%s", a->op ? a->add->name : b->add->name,
                 as_op_name(a->op ? a->op : b->op));
        return -1;
    }
    /* Check before cancellation: GNU as rejects -label+other even when
     * other-label would fold to a constant in this section. */
    if (a->sub != NULL && a->add == NULL && sign > 0 && b->add != NULL) {
        as_error(as, "cannot subtract a symbol before adding one");
        return -1;
    }
    a->op |= b->op; /* one of them is OP_NONE */
    if (a->add)
        adds[na++] = a->add;
    if (a->sub)
        subs[ns++] = a->sub;
    if (sign > 0) {
        if (b->add)
            adds[na++] = b->add;
        if (b->sub)
            subs[ns++] = b->sub;
        a->c = (int64_t)((uint64_t)a->c + (uint64_t)b->c);
    } else {
        if (b->sub)
            adds[na++] = b->sub;
        if (b->add)
            subs[ns++] = b->add;
        a->c = (int64_t)((uint64_t)a->c - (uint64_t)b->c);
    }
    for (i = 0; i < na; i++) {
        for (j = 0; j < ns; j++) {
            if (adds[i] != NULL && adds[i] == subs[j]) {
                adds[i] = NULL;
                subs[j] = NULL;
            }
        }
    }
    a->add = a->sub = NULL;
    for (i = 0; i < na; i++) {
        if (adds[i] == NULL)
            continue;
        if (a->add != NULL) {
            as_error(as, "expression adds two symbols (not supported)");
            return -1;
        }
        a->add = adds[i];
    }
    for (i = 0; i < ns; i++) {
        if (subs[i] == NULL)
            continue;
        if (a->sub != NULL) {
            as_error(as, "expression subtracts two symbols (not supported)");
            return -1;
        }
        a->sub = subs[i];
    }
    /* Two labels defined already in the same section with no jump or alignment
     * between them: the difference is known now, and GNU as uses it now (an
     * immediate or displacement then gets its short form). */
    if (a->add != NULL && a->sub != NULL && a->add->kind == SK_LABEL &&
        a->sub->kind == SK_LABEL && a->add->pos.sec == a->sub->pos.sec &&
        a->add->pos.nvar == a->sub->pos.nvar) {
        a->c = (int64_t)((uint64_t)a->c + a->add->pos.fixed - a->sub->pos.fixed);
        a->add = a->sub = NULL;
    }
    return 0;
}

static int need_const(struct as *as, const struct as_value *a, const struct as_value *b,
                      const char *op)
{
    if (!as_value_const(a) || (b != NULL && !as_value_const(b))) {
        as_error(as, "operator %s needs constant operands (not supported with symbols)", op);
        return -1;
    }
    return 0;
}

/* A number, or one with the suffix L, as sloplibc's headers write system call numbers. */
static int number(struct as *as, const char **p, struct as_value *out)
{
    const char *s = *p;
    unsigned base = 10;
    uint64_t v = 0;
    int digits = 0;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B') && (s[2] == '0' || s[2] == '1')) {
        base = 2;
        s += 2;
    } else if (s[0] == '0') {
        base = 8;
    }
    for (;; s++) {
        unsigned d;

        if (*s >= '0' && *s <= '9')
            d = (unsigned)(*s - '0');
        else if (*s >= 'a' && *s <= 'f')
            d = (unsigned)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F')
            d = (unsigned)(*s - 'A' + 10);
        else
            break;
        if (d >= base) {
            if (base == 16 || !as_is_symchar((unsigned char)*s))
                break;
            as_error(as, "invalid digit '%c' in a number", *s);
            return -1;
        }
        if (v > (UINT64_MAX - d) / base) {
            as_error(as, "number too large for 64 bits");
            return -1;
        }
        v = v * base + d;
        digits++;
    }
    if (digits == 0 && base == 16) {
        as_error(as, "hexadecimal number without digits");
        return -1;
    }
    if (*s == 'L')
        s++;
    if (as_is_symchar((unsigned char)*s)) {
        as_error(as, "invalid character '%c' after a number", *s);
        return -1;
    }
    out->add = out->sub = NULL;
    out->op = OP_NONE;
    out->c = (int64_t)v;
    *p = s;
    return 0;
}

/* Numeric local label reference: digits followed by b or f, at p (len bytes). */
int as_numeric_label_ref(struct as *as, const char *p, size_t len, struct as_sym **out)
{
    unsigned n = 0;
    size_t i;

    if (len > 2 && p[0] == '0') {
        as_error(as, "numeric local label %.*s: leading zeros are not supported",
                 (int)len - 1, p);
        return -1;
    }
    if (len > 3) {
        as_error(as, "numeric local label %.*s: only 0 to 99 are supported", (int)len - 1, p);
        return -1;
    }
    for (i = 0; i + 1 < len; i++)
        n = n * 10u + (unsigned)(p[i] - '0');
    if (p[len - 1] == 'b') {
        if (as->fb_last[n] == NULL) {
            as_error(as, "numeric local label %ub refers to no earlier label %u:", n, n);
            return -1;
        }
        *out = as->fb_last[n];
    } else {
        if (as->fb_next[n] == NULL) {
            as->fb_next[n] = as_sym_numeric(as, n);
            if (as->fb_next[n] == NULL)
                return -1;
            as->fb_next[n]->line = as->line;
        }
        *out = as->fb_next[n];
    }
    return 0;
}

static int symbol_value(struct as *as, struct as_sym *sym, struct as_value *out)
{
    struct as_value r;

    sym->referenced = 1;
    if (sym->kind == SK_ABS || sym->kind == SK_EQU) {
        if (as_resolve_sym(as, sym, &r, as->line) < 0)
            return -1;
        if (r.add == NULL && sym->kind == SK_EQU) {
            /* GNU as would write a relocation in a PC-relative operand */
            as_error(as, "symbol %s is set to a constant defined after it (not supported)",
                     sym->name);
            return -1;
        }
        if (r.add == NULL) {
            *out = r;
            return 0;
        }
    }
    out->add = sym;
    out->sub = NULL;
    out->op = OP_NONE;
    out->c = 0;
    return 0;
}

static int primary(struct as *as, const char **p, struct as_value *out, int depth)
{
    const char *s = as_skip_space(*p);

    if (*s == '(') {
        s++;
        if (expr(as, &s, out, depth + 1) < 0)
            return -1;
        s = as_skip_space(s);
        if (*s != ')') {
            as_error(as, "missing ')' in an expression");
            return -1;
        }
        *p = s + 1;
        return 0;
    }
    if (*s >= '0' && *s <= '9') {
        const char *e = s;

        while (*e >= '0' && *e <= '9')
            e++;
        if ((*e == 'b' || *e == 'f') && !as_is_symchar((unsigned char)e[1]) &&
            !(s[0] == '0' && e == s + 1 && *e == 'b' && (e[1] == '0' || e[1] == '1'))) {
            struct as_sym *sym;

            if (as_numeric_label_ref(as, s, (size_t)(e + 1 - s), &sym) < 0)
                return -1;
            *p = e + 1;
            return symbol_value(as, sym, out);
        }
        *p = s;
        return number(as, p, out);
    }
    if (*s == '.' && !as_is_symchar((unsigned char)s[1])) {
        struct as_sym *dot = as_sym_dot(as);

        if (dot == NULL || as_define_label(as, dot) < 0)
            return -1;
        *p = s + 1;
        out->add = dot;
        out->sub = NULL;
        out->op = OP_NONE;
        out->c = 0;
        return 0;
    }
    if (as_is_symstart((unsigned char)*s)) {
        const char *e = s;
        const char *r;
        struct as_sym *sym;
        int op = OP_NONE;

        while (as_is_symchar((unsigned char)*e))
            e++;
        r = e;
        if (*e == '@') {
            for (r = e + 1; as_is_symchar((unsigned char)*r); r++)
                ;
            for (op = OP_TPOFF; op < OP_COUNT; op++) {
                if (strlen(op_names[op]) == (size_t)(r - e) &&
                    memcmp(op_names[op], e, (size_t)(r - e)) == 0)
                    break;
            }
            if (op == OP_COUNT) {
                as_error(as, "relocation operator %.*s is not supported", (int)(r - e), e);
                return -1;
            }
        }
        sym = as_sym_get(as, s, (size_t)(e - s));
        if (sym == NULL || symbol_value(as, sym, out) < 0)
            return -1;
        if (op != OP_NONE && out->add == NULL) {
            as_error(as, "%s%s: the symbol is a constant", sym->name, as_op_name(op));
            return -1;
        }
        out->op = (unsigned char)op;
        *p = r;
        return 0;
    }
    if (*s == '\'') {
        as_error(as, "character constants are not supported");
        return -1;
    }
    if (*s == '\0')
        as_error(as, "missing expression");
    else
        as_error(as, "unexpected '%c' in an expression", *s);
    return -1;
}

static int unary(struct as *as, const char **p, struct as_value *out, int depth)
{
    const char *s = as_skip_space(*p);

    if (depth > AS_MAX_EXPR_DEPTH) {
        as_error(as, "expression nested too deeply (more than %d levels)", AS_MAX_EXPR_DEPTH);
        return -1;
    }
    if (*s == '-' || *s == '~' || *s == '+') {
        char op = *s;

        s++;
        if (unary(as, &s, out, depth + 1) < 0)
            return -1;
        *p = s;
        if (op == '-') {
            struct as_sym *t = out->add;

            if (as_no_op(as, out, "a negated expression") < 0)
                return -1;
            out->add = out->sub;
            out->sub = t;
            out->c = (int64_t)(0u - (uint64_t)out->c);
        } else if (op == '~') {
            if (need_const(as, out, NULL, "~") < 0)
                return -1;
            out->c = (int64_t)~(uint64_t)out->c;
        }
        return 0;
    }
    if (*s == '!') {
        as_error(as, "operator ! is not supported");
        return -1;
    }
    *p = s;
    return primary(as, p, out, depth);
}

static int mul_op(const char *s, int *len)
{
    *len = 1;
    if (*s == '*' || *s == '/' || *s == '%')
        return *s;
    if ((s[0] == '<' && s[1] == '<') || (s[0] == '>' && s[1] == '>')) {
        *len = 2;
        return s[0];
    }
    return 0;
}

static int term(struct as *as, const char **p, struct as_value *out, int depth)
{
    const char *s;
    int op, len;

    if (unary(as, p, out, depth) < 0)
        return -1;
    for (;;) {
        struct as_value b;
        uint64_t x, y;

        s = as_skip_space(*p);
        op = mul_op(s, &len);
        if (op == 0)
            break;
        s += len;
        if (unary(as, &s, &b, depth) < 0)
            return -1;
        *p = s;
        if (need_const(as, out, &b, op == '<' ? "<<" : op == '>' ? ">>" :
                       op == '*' ? "*" : op == '/' ? "/" : "%") < 0)
            return -1;
        x = (uint64_t)out->c;
        y = (uint64_t)b.c;
        if (op == '*') {
            out->c = (int64_t)(x * y);
        } else if (op == '/' || op == '%') {
            if (y == 0) {
                as_error(as, "division by zero in an expression");
                return -1;
            }
            if (out->c == INT64_MIN && b.c == -1)
                out->c = op == '/' ? INT64_MIN : 0;
            else
                out->c = op == '/' ? out->c / b.c : out->c % b.c;
        } else {
            if (y >= 64) {
                as_error(as, "shift count %llu out of range", (unsigned long long)y);
                return -1;
            }
            /* >> is a logical shift, as in GNU as */
            out->c = (int64_t)(op == '<' ? x << y : x >> y);
        }
    }
    return 0;
}

static int bits(struct as *as, const char **p, struct as_value *out, int depth)
{
    if (term(as, p, out, depth) < 0)
        return -1;
    for (;;) {
        const char *s = as_skip_space(*p);
        struct as_value b;
        char op = *s;

        if (op != '|' && op != '&' && op != '^')
            break;
        if (s[1] == op) {
            as_error(as, "operator %c%c is not supported", op, op);
            return -1;
        }
        s++;
        if (term(as, &s, &b, depth) < 0)
            return -1;
        *p = s;
        if (need_const(as, out, &b, op == '|' ? "|" : op == '&' ? "&" : "^") < 0)
            return -1;
        if (op == '|')
            out->c = (int64_t)((uint64_t)out->c | (uint64_t)b.c);
        else if (op == '&')
            out->c = (int64_t)((uint64_t)out->c & (uint64_t)b.c);
        else
            out->c = (int64_t)((uint64_t)out->c ^ (uint64_t)b.c);
    }
    return 0;
}

static int expr(struct as *as, const char **p, struct as_value *out, int depth)
{
    if (depth > AS_MAX_EXPR_DEPTH) {
        as_error(as, "expression nested too deeply (more than %d levels)", AS_MAX_EXPR_DEPTH);
        return -1;
    }
    if (bits(as, p, out, depth) < 0)
        return -1;
    for (;;) {
        const char *s = as_skip_space(*p);
        struct as_value b;
        char op = *s;

        if (op != '+' && op != '-')
            break;
        s++;
        if (bits(as, &s, &b, depth) < 0)
            return -1;
        *p = s;
        if (add_values(as, out, &b, op == '+' ? 1 : -1) < 0)
            return -1;
    }
    {
        const char *s = as_skip_space(*p);

        if ((s[0] == '=' && s[1] == '=') || s[0] == '<' || s[0] == '>' ||
            (s[0] == '!' && s[1] == '=') || (s[0] == '&' && s[1] == '&')) {
            as_error(as, "comparison and logical operators are not supported");
            return -1;
        }
    }
    return 0;
}

int as_parse_expr(struct as *as, const char **p, struct as_value *out)
{
    const char *s = *p;

    /* GNU as makes the symbol _GLOBAL_OFFSET_TABLE_ when it meets a relocation operator,
     * before the symbols of the expression, and writes it as an undefined one. */
    while (*s != '\0' && *s != ',' && *s != '@')
        s++;
    if (*s == '@' && as_sym_get(as, "_GLOBAL_OFFSET_TABLE_", 21) == NULL)
        return -1;
    out->add = out->sub = NULL;
    out->op = OP_NONE;
    out->c = 0;
    return expr(as, p, out, 0);
}
