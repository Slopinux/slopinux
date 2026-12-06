/*
 * Constants and string literals (C17 6.4.4, 6.4.5; translation phases 5-7).
 *
 * A pp-number becomes an integer constant (decimal, octal or hexadecimal, value in
 * 64 bits, type from the suffix and the C17 6.4.4.1 table: no extended integer types,
 * so a constant too large for every listed type is an error) or a floating constant
 * (syntax checked here, value converted in 14e; the node keeps the spelling).
 *
 * Character constants: plain ones hold one char (type int, char is signed on
 * x86-64), L'' wchar_t (int), u'' char16_t (unsigned short), U'' char32_t (unsigned
 * int). Multi-character constants are refused, as in #if (D-095).
 *
 * String literals: adjacent literals are concatenated (phase 6); the result has the
 * prefix of its prefixed pieces (u8 with plain is u8; two different wide prefixes are
 * an error, C17 6.4.5p2 leaves that implementation-defined). Plain and u8 strings are
 * bytes; L and U strings are code points; u strings are UTF-16. Non-ASCII source bytes
 * in wide literals and universal character names are decoded from UTF-8.
 */

#include <string.h>

#include "cc.h"

static int hex_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static struct type *basic(struct parser *p, int kind, const struct tok *t)
{
    return new_type(p, kind, t);
}

/* ---------------------------------------------------------- integer constants */

/* Reads an integer suffix: *uns, *longs (0, 1, 2). 0 if valid. */
static int int_suffix(const char *s, size_t n, int *uns, int *longs)
{
    size_t i = 0;

    *uns = 0;
    *longs = 0;
    while (i < n) {
        if ((s[i] == 'u' || s[i] == 'U') && !*uns) {
            *uns = 1;
            i++;
        } else if ((s[i] == 'l' || s[i] == 'L') && *longs == 0) {
            if (i + 1 < n && s[i + 1] == s[i]) {
                *longs = 2;
                i += 2;
            } else {
                *longs = 1;
                i++;
            }
        } else {
            return -1;
        }
    }
    return 0;
}

static int fits(uint64_t v, int kind)
{
    switch (kind) {
    case TY_INT: return v <= 0x7fffffffu;
    case TY_UINT: return v <= 0xffffffffu;
    case TY_LONG: case TY_LLONG: return v <= 0x7fffffffffffffffu;
    default: return 1;
    }
}

static struct node *integer(struct parser *p, struct tok *t, const char *s, size_t n)
{
    static const int dec_list[3][3] = {
        { TY_INT, TY_LONG, TY_LLONG }, { TY_LONG, TY_LLONG, TY_LLONG },
        { TY_LLONG, TY_LLONG, TY_LLONG }
    };
    static const int uns_list[3][3] = {
        { TY_UINT, TY_ULONG, TY_ULLONG }, { TY_ULONG, TY_ULLONG, TY_ULLONG },
        { TY_ULLONG, TY_ULLONG, TY_ULLONG }
    };
    static const int other_list[3][6] = {
        { TY_INT, TY_UINT, TY_LONG, TY_ULONG, TY_LLONG, TY_ULLONG },
        { TY_LONG, TY_ULONG, TY_LLONG, TY_ULLONG, TY_ULLONG, TY_ULLONG },
        { TY_LLONG, TY_ULLONG, TY_ULLONG, TY_ULLONG, TY_ULLONG, TY_ULLONG }
    };
    struct node *node = new_node(p, N_INT, t);
    unsigned base = 10;
    size_t i = 0, digits;
    uint64_t v = 0;
    int overflow = 0, uns, longs, kind = TY_ERROR, k;
    char buf[48];

    if (node == NULL)
        return NULL;
    if (n >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        i = 2;
    } else if (s[0] == '0') {
        base = 8;
    }
    digits = i;
    for (; i < n; i++) {
        int d = hex_value((unsigned char)s[i]);

        if (d < 0 || (base == 10 && d > 9) || (base == 8 && d > 9))
            break;
        if (base == 8 && d > 7) {
            error_at(p, t, "invalid digit '%c' in octal constant", s[i]);
            node->type = basic(p, TY_INT, t);
            return node;
        }
        if (v > (UINT64_MAX - (unsigned)d) / base)
            overflow = 1;
        v = v * base + (unsigned)d;
    }
    if (i == digits) {
        error_at(p, t, "invalid integer constant %s", tok_spell(t, buf, sizeof buf));
        node->type = basic(p, TY_INT, t);
        return node;
    }
    if (int_suffix(s + i, n - i, &uns, &longs) < 0) {
        error_at(p, t, "invalid suffix on integer constant %s", tok_spell(t, buf, sizeof buf));
        node->type = basic(p, TY_INT, t);
        return node;
    }
    if (!overflow) {
        for (k = 0; k < 6 && kind == TY_ERROR; k++) {
            int cand;

            if (uns) {
                if (k >= 3)
                    break;
                cand = uns_list[longs][k];
            } else if (base == 10) {
                if (k >= 3)
                    break;
                cand = dec_list[longs][k];
            } else {
                cand = other_list[longs][k];
            }
            if (fits(v, cand))
                kind = cand;
        }
    }
    if (kind == TY_ERROR) {
        error_at(p, t, "integer constant %s is too large for its type",
                 tok_spell(t, buf, sizeof buf));
        kind = TY_INT;
        v = 0;
    }
    node->ival = v;
    node->type = basic(p, kind, t);
    return node;
}

/* --------------------------------------------------------- floating constants */

static size_t digit_run(const char *s, size_t i, size_t n, int hex)
{
    while (i < n && (hex ? hex_value((unsigned char)s[i]) >= 0 : (s[i] >= '0' && s[i] <= '9')))
        i++;
    return i;
}

/* C17 6.4.4.2; returns the type kind or TY_ERROR. */
static int floating_syntax(const char *s, size_t n)
{
    int hex = n >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    size_t i = hex ? 2 : 0, j;
    int mantissa = 0, dot = 0, exponent = 0;

    j = digit_run(s, i, n, hex);
    mantissa = j > i;
    i = j;
    if (i < n && s[i] == '.') {
        dot = 1;
        j = digit_run(s, i + 1, n, hex);
        mantissa |= j > i + 1;
        i = j;
    }
    if (!mantissa)
        return TY_ERROR;
    if (i < n && (hex ? (s[i] == 'p' || s[i] == 'P') : (s[i] == 'e' || s[i] == 'E'))) {
        i++;
        if (i < n && (s[i] == '+' || s[i] == '-'))
            i++;
        j = digit_run(s, i, n, 0);
        if (j == i)
            return TY_ERROR;
        i = j;
        exponent = 1;
    }
    if (hex ? !exponent : (!dot && !exponent))
        return TY_ERROR;
    if (i == n)
        return TY_DOUBLE;
    if (i + 1 == n && (s[i] == 'f' || s[i] == 'F'))
        return TY_FLOAT;
    if (i + 1 == n && (s[i] == 'l' || s[i] == 'L'))
        return TY_LDOUBLE;
    return TY_ERROR;
}

static int looks_floating(const char *s, size_t n)
{
    int hex = n >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    size_t i;

    for (i = 0; i < n; i++) {
        if (s[i] == '.')
            return 1;
        if (!hex && (s[i] == 'e' || s[i] == 'E'))
            return 1;
        if (hex && (s[i] == 'p' || s[i] == 'P'))
            return 1;
    }
    return 0;
}

struct node *parse_number(struct parser *p, struct tok *t)
{
    char buf[48];
    struct node *node;
    int kind;

    if (!looks_floating(t->text, t->len))
        return integer(p, t, t->text, t->len);
    node = new_node(p, N_FLOAT, t);
    if (node == NULL)
        return NULL;
    kind = floating_syntax(t->text, t->len);
    if (kind == TY_ERROR) {
        error_at(p, t, "invalid floating constant %s", tok_spell(t, buf, sizeof buf));
        kind = TY_DOUBLE;
    }
    node->text = t->text;
    node->len = t->len;
    node->type = basic(p, kind, t);
    return node;
}

/* ------------------------------------------------- characters in literals */

/* Decodes one UTF-8 sequence at s[*i] (s[*i] >= 0x80); -1 if invalid. */
static long utf8_decode(const char *s, size_t n, size_t *i)
{
    unsigned char c = (unsigned char)s[*i];
    size_t len, k;
    unsigned long cp, min;

    if (c >= 0xc2 && c <= 0xdf) {
        len = 2;
        cp = c & 0x1fu;
        min = 0x80;
    } else if (c >= 0xe0 && c <= 0xef) {
        len = 3;
        cp = c & 0x0fu;
        min = 0x800;
    } else if (c >= 0xf0 && c <= 0xf4) {
        len = 4;
        cp = c & 0x07u;
        min = 0x10000;
    } else {
        return -1;
    }
    if (n - *i < len)
        return -1;
    for (k = 1; k < len; k++) {
        unsigned char d = (unsigned char)s[*i + k];

        if ((d & 0xc0u) != 0x80u)
            return -1;
        cp = (cp << 6) | (d & 0x3fu);
    }
    if (cp < min || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu))
        return -1;
    *i += len;
    return (long)cp;
}

/*
 * One character of a literal body at s[*i] (before the closing quote at s[n]).
 * Sets *value and *ucn (1 for a code point that needs encoding: a source character
 * or a universal character name, 0 for a numeric escape that is one code unit).
 * Returns 0, or -1 after an error. `wide` says whether source bytes are decoded.
 */
static int one_char(struct parser *p, struct tok *t, const char *s, size_t n, size_t *i,
                    int wide, uint32_t *value, int *ucn)
{
    unsigned char c = (unsigned char)s[*i];

    *ucn = 1;
    if (c != '\\') {
        if (c >= 0x80 && wide) {
            long cp = utf8_decode(s, n, i);

            if (cp < 0) {
                error_at(p, t, "invalid UTF-8 in a wide literal");
                return -1;
            }
            *value = (uint32_t)cp;
            return 0;
        }
        *value = c;
        *ucn = c >= 0x80 ? 0 : 1;
        (*i)++;
        return 0;
    }
    c = (unsigned char)s[*i + 1];
    *i += 2;
    switch (c) {
    case '\'': *value = 39; return 0;
    case '"': *value = 34; return 0;
    case '?': *value = 63; return 0;
    case '\\': *value = 92; return 0;
    case 'a': *value = 7; return 0;
    case 'b': *value = 8; return 0;
    case 'f': *value = 12; return 0;
    case 'n': *value = 10; return 0;
    case 'r': *value = 13; return 0;
    case 't': *value = 9; return 0;
    case 'v': *value = 11; return 0;
    case 'x': {
        uint64_t v = 0;
        size_t start = *i;

        *ucn = 0;
        while (*i < n && hex_value((unsigned char)s[*i]) >= 0) {
            v = v * 16u + (unsigned)hex_value((unsigned char)s[*i]);
            if (v > 0xffffffffu) {
                error_at(p, t, "hexadecimal escape sequence out of range");
                return -1;
            }
            (*i)++;
        }
        if (*i == start) {
            error_at(p, t, "\\x used with no following hex digits");
            return -1;
        }
        *value = (uint32_t)v;
        return 0;
    }
    case 'u': case 'U': {
        size_t want = c == 'u' ? 4 : 8, k;
        uint32_t v = 0;

        for (k = 0; k < want; k++) {
            if (*i >= n || hex_value((unsigned char)s[*i]) < 0) {
                error_at(p, t, "incomplete universal character name");
                return -1;
            }
            v = v * 16u + (unsigned)hex_value((unsigned char)s[*i]);
            (*i)++;
        }
        /* C17 6.4.3p2 */
        if ((v < 0xa0u && v != 0x24u && v != 0x40u && v != 0x60u) ||
            (v >= 0xd800u && v <= 0xdfffu) || v > 0x10ffffu) {
            error_at(p, t, "invalid universal character name");
            return -1;
        }
        *value = v;
        return 0;
    }
    default:
        if (c >= '0' && c <= '7') {
            uint32_t v = (uint32_t)(c - '0');
            size_t k;

            for (k = 0; k < 2 && *i < n && s[*i] >= '0' && s[*i] <= '7'; k++, (*i)++)
                v = v * 8u + (uint32_t)(s[*i] - '0');
            *ucn = 0;
            *value = v;
            return 0;
        }
        error_at(p, t, "unknown escape sequence '\\%c'", c >= 0x20 && c < 0x7f ? c : '?');
        return -1;
    }
}

/* Largest code unit for a prefix. */
static uint32_t unit_max(int prefix)
{
    switch (prefix) {
    case SP_U16: return 0xffffu;
    case SP_L: case SP_U32: return 0xffffffffu;
    default: return 0xffu;
    }
}

/* ------------------------------------------------------ character constants */

struct node *parse_char_const(struct parser *p, struct tok *t)
{
    struct node *node = new_node(p, N_CHAR, t);
    const char *s = t->text;
    size_t n = t->len, i, end;
    int prefix = SP_NONE, ucn, kind = TY_INT;
    uint32_t v = 0;

    if (node == NULL)
        return NULL;
    if (s[0] == 'L') {
        prefix = SP_L;
    } else if (s[0] == 'u') {
        prefix = SP_U16;
        kind = TY_USHORT;
    } else if (s[0] == 'U') {
        prefix = SP_U32;
        kind = TY_UINT;
    }
    i = prefix == SP_NONE ? 1 : 2;
    end = n - 1;
    node->op = (unsigned char)prefix;
    node->type = basic(p, kind, t);
    if (i >= end) {
        error_at(p, t, "empty character constant");
        return node;
    }
    if (one_char(p, t, s, end, &i, prefix != SP_NONE, &v, &ucn) < 0)
        return node;
    if (i != end) {
        error_at(p, t, "multi-character character constant not supported");
        return node;
    }
    if (prefix == SP_NONE && ucn && v >= 0x80) {
        error_at(p, t, "character constant does not fit in char");
        return node;
    }
    if (v > unit_max(prefix)) {
        error_at(p, t, "character constant out of range for its type");
        return node;
    }
    if (prefix == SP_NONE)
        node->ival = v >= 0x80u ? (uint64_t)0 - (uint64_t)(0x100u - v) : v; /* signed char */
    else if (prefix == SP_L)
        node->ival = v >= 0x80000000u ? (uint64_t)0 - ((uint64_t)0x100000000u - v) : v;
    else
        node->ival = v;
    return node;
}

/* --------------------------------------------------------- string literals */

struct sbuf {
    uint32_t *units;
    size_t count, cap;
};

static int put_unit(struct parser *p, const struct tok *t, struct sbuf *b, uint32_t u)
{
    if (b->count == b->cap) {
        size_t cap = b->cap == 0 ? 64 : b->cap * 2;
        uint32_t *n;

        if (b->count >= CC_MAX_STRING) {
            syntax(p, t, "string literal longer than %lu code units",
                   (unsigned long)CC_MAX_STRING);
            return -1;
        }
        n = cc_alloc(p, cap * sizeof *n);
        if (n == NULL)
            return -1;
        if (b->count != 0)
            memcpy(n, b->units, b->count * sizeof *n);
        b->units = n;
        b->cap = cap;
    }
    b->units[b->count++] = u;
    return 0;
}

/* Appends code point `cp` in the encoding of `prefix`. */
static int put_code_point(struct parser *p, const struct tok *t, struct sbuf *b, int prefix,
                          uint32_t cp)
{
    if (prefix == SP_L || prefix == SP_U32)
        return put_unit(p, t, b, cp);
    if (prefix == SP_U16) {
        if (cp < 0x10000u)
            return put_unit(p, t, b, cp);
        cp -= 0x10000u;
        if (put_unit(p, t, b, 0xd800u + (cp >> 10)) < 0)
            return -1;
        return put_unit(p, t, b, 0xdc00u + (cp & 0x3ffu));
    }
    if (cp < 0x80u)
        return put_unit(p, t, b, cp);
    if (cp < 0x800u)
        return put_unit(p, t, b, 0xc0u | (cp >> 6)) < 0 ? -1 :
               put_unit(p, t, b, 0x80u | (cp & 0x3fu));
    if (cp < 0x10000u) {
        if (put_unit(p, t, b, 0xe0u | (cp >> 12)) < 0 ||
            put_unit(p, t, b, 0x80u | ((cp >> 6) & 0x3fu)) < 0)
            return -1;
        return put_unit(p, t, b, 0x80u | (cp & 0x3fu));
    }
    if (put_unit(p, t, b, 0xf0u | (cp >> 18)) < 0 ||
        put_unit(p, t, b, 0x80u | ((cp >> 12) & 0x3fu)) < 0 ||
        put_unit(p, t, b, 0x80u | ((cp >> 6) & 0x3fu)) < 0)
        return -1;
    return put_unit(p, t, b, 0x80u | (cp & 0x3fu));
}

static int string_prefix(const struct tok *t, size_t *skip)
{
    const char *s = t->text;

    if (s[0] == 'u' && s[1] == '8') {
        *skip = 3;
        return SP_U8;
    }
    *skip = s[0] == '"' ? 1 : 2;
    switch (s[0]) {
    case 'L': return SP_L;
    case 'u': return SP_U16;
    case 'U': return SP_U32;
    default: return SP_NONE;
    }
}

/* Adjacent string literals from the current token on, concatenated (C17 6.4.5). */
struct node *parse_strings(struct parser *p)
{
    struct tok *first = peek(p, 0), **pieces = NULL;
    struct node *node = new_node(p, N_STRING, first);
    struct strlit *str = cc_alloc(p, sizeof *str);
    struct sbuf b = { NULL, 0, 0 };
    size_t npieces = 0, cap = 0, k;
    int prefix = SP_NONE, wide;

    if (node == NULL || str == NULL)
        return NULL;
    /* Phase 6 decides the prefix of the result, which decides how every piece is
     * encoded: first collect the pieces. */
    while (peek(p, 0)->kind == TK_STRING) {
        struct tok *t = next(p);
        size_t skip;
        int pre = string_prefix(t, &skip);

        if (npieces == cap) {
            size_t ncap = cap == 0 ? 8 : cap * 2;
            struct tok **n = cc_alloc(p, ncap * sizeof *n);

            if (n == NULL)
                return NULL;
            if (npieces != 0)
                memcpy(n, pieces, npieces * sizeof *n);
            pieces = n;
            cap = ncap;
        }
        pieces[npieces++] = t;
        if (pre == SP_NONE || pre == prefix)
            continue;
        if (pre == SP_U8) {
            if (prefix == SP_NONE)
                prefix = SP_U8;
            else if (prefix != SP_U8) {
                syntax(p, t, "concatenation of u8 and wide string literals");
                return NULL;
            }
        } else if (prefix == SP_NONE) {
            prefix = pre;
        } else {
            syntax(p, t, "concatenation of different kinds of string literals");
            return NULL;
        }
    }
    wide = prefix != SP_NONE && prefix != SP_U8;
    for (k = 0; k < npieces; k++) {
        struct tok *t = pieces[k];
        size_t skip, i, end = t->len - 1;

        (void)string_prefix(t, &skip);
        for (i = skip; i < end;) {
            uint32_t v;
            int ucn;

            if (one_char(p, t, t->text, end, &i, wide, &v, &ucn) < 0)
                break;
            if (ucn) {
                if (put_code_point(p, t, &b, prefix, v) < 0)
                    return NULL;
            } else {
                if (v > unit_max(prefix)) {
                    error_at(p, t, "escape sequence out of range");
                    break;
                }
                if (put_unit(p, t, &b, v) < 0)
                    return NULL;
            }
        }
    }
    str->units = b.units;
    str->count = b.count;
    str->prefix = (unsigned char)prefix;
    node->str = str;
    return node;
}
