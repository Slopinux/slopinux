/*
 * #if and #elif expressions (C17 6.10.1).
 *
 * The line is macro-replaced first; `defined X` and `defined ( X )` are evaluated
 * before X could be replaced (also when `defined` comes out of a replacement, as GCC
 * does). Remaining identifiers become 0. The expression is an integer constant
 * expression in which every signed type acts as intmax_t and every unsigned type as
 * uintmax_t (64 bits on x86_64), with C's usual arithmetic conversions.
 *
 * Strictness: signed overflow, division by zero, shifts by a negative count or by 64
 * or more, a left shift of a negative value, a comma operator that is evaluated and
 * an integer constant with no type are errors (C17 6.6p3-4 and 6.4.4.1). As in C,
 * operands that are not evaluated (`0 && 1/0`, the unused arm of ?:) are not checked.
 * A plain character constant has the value of its single char (signed on x86_64);
 * wide, UTF and multi-character constants are refused.
 */

#include <string.h>

#include "pp.h"

#define SHOWN 64
#define SHOW_TOK(t) (int)((t)->len > SHOWN ? SHOWN : (t)->len), (t)->text

#define SMAX ((uint64_t)0x7fffffffffffffffull)

struct pval {
    uint64_t v; /* two's complement bits */
    int uns;    /* uintmax_t (else intmax_t) */
};

struct eparser {
    struct pp *pp;
    struct tok *cur;
    const struct tok *where;
    unsigned depth;
    int failed;
};

static int64_t as_signed(uint64_t u)
{
    if (u <= SMAX)
        return (int64_t)u;
    return -(int64_t)(~u) - 1;
}

static struct pval mk(uint64_t v, int uns)
{
    struct pval r;

    r.v = v;
    r.uns = uns;
    return r;
}

static void fail(struct eparser *ep, const struct tok *at, const char *msg)
{
    if (!ep->failed)
        pp_error_tok(ep->pp, at != NULL ? at : ep->where, "%s in #if expression", msg);
    ep->failed = 1;
}

static int is_op(const struct tok *t, int code)
{
    return t != NULL && t->kind == TK_PUNCT && t->punct == code;
}

static int digit_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int valid_int_suffix(const char *s, size_t n, int *uns)
{
    size_t i = 0;
    int u = 0, l = 0;

    while (i < n) {
        if ((s[i] == 'u' || s[i] == 'U') && !u) {
            u = 1;
            i++;
        } else if ((s[i] == 'l' || s[i] == 'L') && !l) {
            l = 1;
            if (i + 1 < n && s[i + 1] == s[i])
                i++;
            i++;
        } else {
            return 0;
        }
    }
    *uns = u;
    return 1;
}

/* C17 6.4.4.1 as #if sees it. */
static struct pval parse_number(struct eparser *ep, const struct tok *t)
{
    const char *s = t->text;
    size_t n = t->len, i = 0, start;
    unsigned base = 10;
    uint64_t v = 0;
    int overflow = 0, uns = 0;

    if (n >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        i = 2;
    } else if (s[0] == '0') {
        base = 8;
    }
    start = i;
    for (; i < n; i++) {
        int d = digit_value(s[i]);

        if (d < 0 || (base == 10 && d > 9) || (base == 8 && d > 9))
            break;
        if (base != 16 && (s[i] == 'e' || s[i] == 'E'))
            break;
        if ((unsigned)d >= base) {
            fail(ep, t, "invalid digit in octal constant");
            return mk(0, 0);
        }
        if (v > (UINT64_MAX - (uint64_t)d) / base)
            overflow = 1;
        else
            v = v * base + (uint64_t)d;
    }
    if (i == start && base == 16) {
        fail(ep, t, "invalid hexadecimal constant");
        return mk(0, 0);
    }
    if (memchr(s + i, '.', n - i) != NULL ||
        (base != 16 && (memchr(s + i, 'e', n - i) != NULL || memchr(s + i, 'E', n - i) != NULL)) ||
        memchr(s + i, 'p', n - i) != NULL || memchr(s + i, 'P', n - i) != NULL) {
        fail(ep, t, "floating constant");
        return mk(0, 0);
    }
    if (!valid_int_suffix(s + i, n - i, &uns)) {
        fail(ep, t, "invalid integer constant");
        return mk(0, 0);
    }
    if (overflow) {
        fail(ep, t, "integer constant too large");
        return mk(0, 0);
    }
    if (!uns && v > SMAX) {
        if (base == 10) {
            fail(ep, t, "decimal constant too large for intmax_t");
            return mk(0, 0);
        }
        uns = 1;
    }
    return mk(v, uns);
}

/* C17 6.4.4.4 for a plain character constant holding one char. */
static struct pval parse_char(struct eparser *ep, const struct tok *t)
{
    const char *s = t->text;
    size_t n = t->len, i = 1;
    unsigned value;

    if (s[0] != '\'') {
        fail(ep, t, "wide or UTF character constant not supported");
        return mk(0, 0);
    }
    if (n < 3) {
        fail(ep, t, "empty character constant");
        return mk(0, 0);
    }
    if (s[i] != '\\') {
        value = (unsigned char)s[i++];
    } else {
        char e = s[i + 1];

        i += 2;
        switch (e) {
        case '\'': value = 39; break;
        case '"': value = 34; break;
        case '?': value = 63; break;
        case '\\': value = 92; break;
        case 'a': value = 7; break;
        case 'b': value = 8; break;
        case 'f': value = 12; break;
        case 'n': value = 10; break;
        case 'r': value = 13; break;
        case 't': value = 9; break;
        case 'v': value = 11; break;
        case 'x': {
            size_t digits = 0;

            value = 0;
            while (i < n - 1 && digit_value(s[i]) >= 0) {
                if (value > 0xffu) {
                    fail(ep, t, "hexadecimal escape sequence out of range");
                    return mk(0, 0);
                }
                value = value * 16u + (unsigned)digit_value(s[i]);
                i++;
                digits++;
            }
            if (digits == 0) {
                fail(ep, t, "\\x used with no following hex digits");
                return mk(0, 0);
            }
            break;
        }
        default:
            if (e >= '0' && e <= '7') {
                size_t k;

                value = (unsigned)(e - '0');
                for (k = 0; k < 2 && i < n - 1 && s[i] >= '0' && s[i] <= '7'; k++, i++)
                    value = value * 8u + (unsigned)(s[i] - '0');
            } else {
                fail(ep, t, "unknown or unsupported escape sequence in character constant");
                return mk(0, 0);
            }
            break;
        }
        if (value > 0xffu) {
            fail(ep, t, "escape sequence out of range");
            return mk(0, 0);
        }
    }
    if (i != n - 1) {
        fail(ep, t, "multi-character character constant not supported");
        return mk(0, 0);
    }
    /* char is signed on x86_64 */
    if (value >= 128u)
        return mk((uint64_t)0 - (uint64_t)(256u - value), 0);
    return mk(value, 0);
}

static struct pval comma_expr(struct eparser *ep, int eval);
static struct pval cond_expr(struct eparser *ep, int eval);

static struct tok *advance(struct eparser *ep)
{
    struct tok *t = ep->cur;

    if (t != NULL)
        ep->cur = t->next;
    return t;
}

static int enter(struct eparser *ep)
{
    if (++ep->depth > PP_MAX_EXPR_DEPTH) {
        fail(ep, ep->cur, "expression nested too deeply");
        return 0;
    }
    return 1;
}

static struct pval unary(struct eparser *ep, int eval)
{
    struct tok *t = advance(ep);
    struct pval v = mk(0, 0);

    if (ep->failed)
        return v;
    if (t == NULL) {
        fail(ep, NULL, "missing operand");
        return v;
    }
    if (!enter(ep))
        return v;
    if (is_op(t, P_LPAREN)) {
        v = comma_expr(ep, eval);
        if (!ep->failed && !is_op(advance(ep), P_RPAREN))
            fail(ep, t, "missing ')'");
    } else if (is_op(t, P_PLUS)) {
        v = unary(ep, eval);
    } else if (is_op(t, P_MINUS)) {
        v = unary(ep, eval);
        if (v.uns)
            v.v = (uint64_t)0 - v.v;
        else if (eval && v.v == SMAX + 1)
            fail(ep, t, "integer overflow");
        else
            v.v = (uint64_t)0 - v.v;
    } else if (is_op(t, P_TILDE)) {
        v = unary(ep, eval);
        v.v = ~v.v;
    } else if (is_op(t, P_NOT)) {
        v = unary(ep, eval);
        v = mk(v.v == 0, 0);
    } else if (t->kind == TK_NUMBER) {
        v = parse_number(ep, t);
    } else if (t->kind == TK_CHAR) {
        v = parse_char(ep, t);
    } else if (t->kind == TK_IDENT) {
        v = mk(0, 0);
    } else {
        fail(ep, t, "invalid token");
    }
    ep->depth--;
    return v;
}

static int precedence(const struct tok *t)
{
    if (t == NULL || t->kind != TK_PUNCT)
        return 0;
    switch (t->punct) {
    case P_STAR: case P_SLASH: case P_PERCENT: return 10;
    case P_PLUS: case P_MINUS: return 9;
    case P_SHL: case P_SHR: return 8;
    case P_LT: case P_GT: case P_LE: case P_GE: return 7;
    case P_EQ: case P_NE: return 6;
    case P_AMP: return 5;
    case P_CARET: return 4;
    case P_PIPE: return 3;
    case P_ANDAND: return 2;
    case P_OROR: return 1;
    default: return 0;
    }
}

/* Signed a*b, or -1 on overflow. */
static int smul(int64_t a, int64_t b, int64_t *r)
{
    uint64_t ma, mb, p;
    int neg = (a < 0) != (b < 0);

    if (a == 0 || b == 0) {
        *r = 0;
        return 0;
    }
    ma = a < 0 ? (uint64_t)0 - (uint64_t)a : (uint64_t)a;
    mb = b < 0 ? (uint64_t)0 - (uint64_t)b : (uint64_t)b;
    if (ma > UINT64_MAX / mb)
        return -1;
    p = ma * mb;
    if (neg) {
        if (p > SMAX + 1)
            return -1;
        *r = p == SMAX + 1 ? as_signed(p) : -(int64_t)p;
    } else {
        if (p > SMAX)
            return -1;
        *r = (int64_t)p;
    }
    return 0;
}

static struct pval binary_op(struct eparser *ep, const struct tok *op, struct pval a,
                             struct pval b, int eval)
{
    int uns = a.uns || b.uns;
    int64_t sa = as_signed(a.v), sb = as_signed(b.v), sr = 0;

    switch (op->punct) {
    case P_SHL:
    case P_SHR: {
        uint64_t count;

        uns = a.uns;
        if (!eval)
            return mk(0, uns);
        if ((!b.uns && sb < 0) || b.v >= 64) {
            fail(ep, op, "shift count out of range");
            return mk(0, uns);
        }
        count = b.v;
        if (op->punct == P_SHL) {
            if (uns)
                return mk(a.v << count, 1);
            if (sa < 0) {
                fail(ep, op, "left shift of a negative value");
                return mk(0, 0);
            }
            if ((uint64_t)sa > (SMAX >> count)) {
                fail(ep, op, "integer overflow");
                return mk(0, 0);
            }
            return mk(a.v << count, 0);
        }
        if (uns || sa >= 0)
            return mk(a.v >> count, uns);
        return mk(~((~a.v) >> count), 0); /* arithmetic shift, as GCC */
    }
    case P_LT: return mk(uns ? a.v < b.v : sa < sb, 0);
    case P_GT: return mk(uns ? a.v > b.v : sa > sb, 0);
    case P_LE: return mk(uns ? a.v <= b.v : sa <= sb, 0);
    case P_GE: return mk(uns ? a.v >= b.v : sa >= sb, 0);
    case P_EQ: return mk(a.v == b.v, 0);
    case P_NE: return mk(a.v != b.v, 0);
    case P_AMP: return mk(a.v & b.v, uns);
    case P_CARET: return mk(a.v ^ b.v, uns);
    case P_PIPE: return mk(a.v | b.v, uns);
    default:
        break;
    }
    if (!eval)
        return mk(0, uns);
    switch (op->punct) {
    case P_PLUS:
        if (!uns && ((sb > 0 && sa > INT64_MAX - sb) || (sb < 0 && sa < INT64_MIN - sb)))
            break;
        return mk(a.v + b.v, uns);
    case P_MINUS:
        if (!uns && ((sb < 0 && sa > INT64_MAX + sb) || (sb > 0 && sa < INT64_MIN + sb)))
            break;
        return mk(a.v - b.v, uns);
    case P_STAR:
        if (uns)
            return mk(a.v * b.v, 1);
        if (smul(sa, sb, &sr) < 0)
            break;
        return mk((uint64_t)sr, 0);
    case P_SLASH:
    case P_PERCENT:
        if (b.v == 0) {
            fail(ep, op, "division by zero");
            return mk(0, uns);
        }
        if (uns)
            return mk(op->punct == P_SLASH ? a.v / b.v : a.v % b.v, 1);
        if (sa == INT64_MIN && sb == -1)
            break;
        return mk((uint64_t)(op->punct == P_SLASH ? sa / sb : sa % sb), 0);
    default:
        fail(ep, op, "invalid operator");
        return mk(0, uns);
    }
    fail(ep, op, "integer overflow");
    return mk(0, uns);
}

static struct pval binary(struct eparser *ep, int minprec, int eval)
{
    struct pval lhs = unary(ep, eval);

    while (!ep->failed) {
        struct tok *op = ep->cur;
        int prec = precedence(op);
        struct pval rhs;

        if (prec == 0 || prec < minprec)
            break;
        advance(ep);
        if (op->punct == P_ANDAND) {
            rhs = binary(ep, prec + 1, eval && lhs.v != 0);
            lhs = mk(lhs.v != 0 && rhs.v != 0, 0);
        } else if (op->punct == P_OROR) {
            rhs = binary(ep, prec + 1, eval && lhs.v == 0);
            lhs = mk(lhs.v != 0 || rhs.v != 0, 0);
        } else {
            rhs = binary(ep, prec + 1, eval);
            if (ep->failed)
                break;
            lhs = binary_op(ep, op, lhs, rhs, eval);
        }
    }
    return lhs;
}

static struct pval cond_expr(struct eparser *ep, int eval)
{
    struct pval c = binary(ep, 1, eval), a, b;
    struct tok *q = ep->cur;

    if (ep->failed || !is_op(q, P_QUESTION))
        return c;
    advance(ep);
    if (!enter(ep))
        return c;
    a = comma_expr(ep, eval && c.v != 0);
    if (!ep->failed && !is_op(advance(ep), P_COLON))
        fail(ep, q, "'?' without ':'");
    b = ep->failed ? c : cond_expr(ep, eval && c.v == 0);
    ep->depth--;
    return mk(c.v != 0 ? a.v : b.v, a.uns || b.uns);
}

static struct pval comma_expr(struct eparser *ep, int eval)
{
    struct pval v = cond_expr(ep, eval);

    while (!ep->failed && is_op(ep->cur, P_COMMA)) {
        if (eval) {
            fail(ep, ep->cur, "comma operator");
            break;
        }
        advance(ep);
        v = cond_expr(ep, eval);
    }
    return v;
}

int pp_eval_if(struct pp *pp, struct tok *line, const struct tok *where)
{
    struct tstream ts;
    struct tok *head = NULL, **tail = &head;
    struct eparser ep;
    struct pval v;

    if (pp->fatal)
        return 0;
    ts.pending = line;
    ts.source = 0;
    ts.carry = 0;
    for (;;) {
        struct tok *t = expand_next(pp, &ts);

        if (t->kind == TK_EOF)
            break;
        if (t->kind == TK_IDENT && t->id == pp->id_defined) {
            struct tok *name = next_raw(pp, &ts, RAW_NORMAL);
            int paren = is_op(name, P_LPAREN);

            if (paren)
                name = next_raw(pp, &ts, RAW_NORMAL);
            if (name == NULL || name->kind != TK_IDENT) {
                pp_error_tok(pp, t, "operator \"defined\" requires an identifier");
                return 0;
            }
            if (paren && !is_op(next_raw(pp, &ts, RAW_NORMAL), P_RPAREN)) {
                pp_error_tok(pp, t, "missing ')' after \"defined\"");
                return 0;
            }
            t->kind = TK_NUMBER;
            t->id = NULL;
            t->text = name->id->macro != NULL ? "1" : "0";
            t->len = 1;
        }
        *tail = t;
        tail = &t->next;
    }
    if (pp->fatal)
        return 0;
    if (head == NULL) {
        pp_error_tok(pp, where, "#%.*s with no expression", SHOW_TOK(where));
        return 0;
    }
    memset(&ep, 0, sizeof ep);
    ep.pp = pp;
    ep.cur = head;
    ep.where = where;
    v = cond_expr(&ep, 1);
    if (!ep.failed && ep.cur != NULL) {
        pp_error_tok(pp, ep.cur, "unexpected \"%.*s\" in #if expression", SHOW_TOK(ep.cur));
        return 0;
    }
    return ep.failed ? 0 : v.v != 0;
}
