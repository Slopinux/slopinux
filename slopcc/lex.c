/*
 * Translation phase 3 (C17 6.4, 5.1.1.2): the source text after phases 1-2 is cut
 * into preprocessing tokens and white space; each comment is white space.
 *
 * Preprocessing tokens: header-name (only when the caller asks, for #include),
 * identifier (ASCII letters, digits and '_'), pp-number, character-constant and
 * string-literal with every C17 prefix, punctuator (digraphs included) and "each
 * non-white-space character that cannot be one of the above" for the printable ASCII
 * characters left over ('$', '@', '`', '\'). Other bytes, including non-ASCII ones,
 * are only accepted in comments and literals.
 *
 * Not supported, and an error outside skipped groups rather than a silent split into
 * several tokens: universal character names outside literals ('\u' or '\U' after an
 * identifier or pp-number, or starting a token; C17 6.4.2.1, 6.4.3) and '$' next to an
 * identifier character (GCC accepts '$' in identifiers; the owner decided on
 * 2026-12-06 that slopcc stays strict, D-095).
 *
 * In assembly source (pp->assembly, D-201) a '$' directly before an identifier or a
 * pp-number is the immediate sign: a TK_OTHER token of its own, and what follows is
 * lexed and macro-replaced as usual. A '$' directly after an identifier or pp-number
 * stays an error there too, also when macro replacement joins the two (ppout.c).
 *
 * An unterminated comment is a fatal error. An unterminated character constant or
 * string literal is an error, except in tolerant mode (skipped groups, #error),
 * where the quote becomes a TK_OTHER token as C17 6.4p3 allows.
 */

#include <string.h>

#include "pp.h"

static const struct {
    const char *text;
    unsigned char len;
    unsigned char code;
} puncts[] = {
    { "%:%:", 4, P_HASHHASH },
    { "...", 3, P_ELLIPSIS }, { "<<=", 3, P_SHL_ASSIGN }, { ">>=", 3, P_SHR_ASSIGN },
    { "->", 2, P_ARROW }, { "++", 2, P_INC }, { "--", 2, P_DEC }, { "<<", 2, P_SHL },
    { ">>", 2, P_SHR }, { "<=", 2, P_LE }, { ">=", 2, P_GE }, { "==", 2, P_EQ },
    { "!=", 2, P_NE }, { "&&", 2, P_ANDAND }, { "||", 2, P_OROR },
    { "*=", 2, P_MUL_ASSIGN }, { "/=", 2, P_DIV_ASSIGN }, { "%=", 2, P_MOD_ASSIGN },
    { "+=", 2, P_ADD_ASSIGN }, { "-=", 2, P_SUB_ASSIGN }, { "&=", 2, P_AND_ASSIGN },
    { "^=", 2, P_XOR_ASSIGN }, { "|=", 2, P_OR_ASSIGN }, { "##", 2, P_HASHHASH },
    { "<:", 2, P_LBRACKET }, { ":>", 2, P_RBRACKET }, { "<%", 2, P_LBRACE },
    { "%>", 2, P_RBRACE }, { "%:", 2, P_HASH },
    { "[", 1, P_LBRACKET }, { "]", 1, P_RBRACKET }, { "(", 1, P_LPAREN },
    { ")", 1, P_RPAREN }, { "{", 1, P_LBRACE }, { "}", 1, P_RBRACE }, { ".", 1, P_DOT },
    { "&", 1, P_AMP }, { "*", 1, P_STAR }, { "+", 1, P_PLUS }, { "-", 1, P_MINUS },
    { "~", 1, P_TILDE }, { "!", 1, P_NOT }, { "/", 1, P_SLASH }, { "%", 1, P_PERCENT },
    { "<", 1, P_LT }, { ">", 1, P_GT }, { "^", 1, P_CARET }, { "|", 1, P_PIPE },
    { "?", 1, P_QUESTION }, { ":", 1, P_COLON }, { ";", 1, P_SEMI }, { "=", 1, P_ASSIGN },
    { ",", 1, P_COMMA }, { "#", 1, P_HASH }
};

static int is_ident_start(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int is_ident_char(int c)
{
    return is_ident_start(c) || is_digit(c);
}

static unsigned hash_name(const char *s, size_t len)
{
    unsigned h = 2166136261u;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

static int grow_idtab(struct pp *pp)
{
    size_t ncap = pp->idcap == 0 ? 1024 : pp->idcap * 2;
    struct ident **n;
    size_t i;

    if (ncap > (size_t)-1 / sizeof *n)
        return -1;
    n = pp_alloc(pp, ncap * sizeof *n);
    if (n == NULL)
        return -1;
    memset(n, 0, ncap * sizeof *n);
    for (i = 0; i < pp->idcap; i++) {
        struct ident *id = pp->idtab[i];

        while (id != NULL) {
            struct ident *next = id->hash_next;
            size_t slot = hash_name(id->name, id->len) & (ncap - 1);

            id->hash_next = n[slot];
            n[slot] = id;
            id = next;
        }
    }
    pp->idtab = n;
    pp->idcap = ncap;
    return 0;
}

struct ident *pp_intern(struct pp *pp, const char *name, size_t len)
{
    struct ident *id;
    size_t slot;

    if (pp->idcount >= pp->idcap / 2 && grow_idtab(pp) < 0)
        return NULL;
    slot = hash_name(name, len) & (pp->idcap - 1);
    for (id = pp->idtab[slot]; id != NULL; id = id->hash_next) {
        if (id->len == len && memcmp(id->name, name, len) == 0)
            return id;
    }
    id = pp_alloc(pp, sizeof *id);
    if (id == NULL)
        return NULL;
    id->name = pp_strndup(pp, name, len);
    if (id->name == NULL)
        return NULL;
    id->len = len;
    id->serial = pp->next_serial++;
    id->macro = NULL;
    id->keyword = 0;
    id->ord = NULL;
    id->tag = NULL;
    id->ext = NULL;
    id->label = NULL;
    id->label_fn = NULL;
    id->hash_next = pp->idtab[slot];
    pp->idtab[slot] = id;
    pp->idcount++;
    return id;
}

/* Length of the quoted literal starting at text[q] (the quote), or 0 if unterminated. */
static size_t quoted_len(const char *text, size_t q)
{
    char quote = text[q];
    size_t p = q + 1;

    for (;;) {
        char c = text[p];

        if (c == quote)
            return p + 1 - q;
        if (c == '\n' || c == '\0')
            return 0;
        if (c == '\\') {
            if (text[p + 1] == '\n' || text[p + 1] == '\0')
                return 0;
            p += 2;
        } else {
            p++;
        }
    }
}

/* Length of a literal prefix (L, u, U, u8) at text[p] directly followed by a quote. */
static size_t literal_prefix(const char *text, size_t p)
{
    if (text[p] == 'u' && text[p + 1] == '8' && text[p + 2] == '"')
        return 2;
    if ((text[p] == 'L' || text[p] == 'u' || text[p] == 'U') &&
        (text[p + 1] == '"' || text[p + 1] == '\''))
        return 1;
    return 0;
}

/* scan_token() results other than 0. */
#define SCAN_UNTERMINATED (-1) /* unterminated literal: a TK_OTHER of length 1 */
#define SCAN_UCN          (-2) /* a universal character name outside a literal */
#define SCAN_DOLLAR       (-3) /* '$' next to an identifier character */

static int is_ucn_start(const char *text, size_t p)
{
    return text[p] == '\\' && (text[p + 1] == 'u' || text[p + 1] == 'U');
}

/* What follows an identifier or pp-number that ends at text[p]. */
static int after_name(const char *text, size_t p)
{
    if (is_ucn_start(text, p))
        return SCAN_UCN;
    if (text[p] == '$')
        return SCAN_DOLLAR;
    return 0;
}

/*
 * Scans one token starting at text[p] (not white space, not a comment, not a
 * new-line, p < len). Sets kind, punct and the length; returns 0 or one of the SCAN_*
 * codes. The token is set in every case, so that lexing can go on after the error.
 */
static int scan_token(const struct pp *pp, const char *text, size_t p, struct tok *t)
{
    unsigned char c = (unsigned char)text[p];
    size_t pre, n;
    unsigned i;

    t->punct = P_NONE;
    pre = literal_prefix(text, p);
    if (pre != 0 || c == '"' || c == '\'') {
        n = quoted_len(text, p + pre);
        t->kind = text[p + pre] == '"' ? TK_STRING : TK_CHAR;
        if (n == 0) {
            if (pre != 0) {
                /* the prefix alone is an identifier; the quote is lexed next */
                t->kind = TK_IDENT;
                t->len = pre;
                return 0;
            }
            t->kind = TK_OTHER;
            t->len = 1;
            return SCAN_UNTERMINATED;
        }
        t->len = pre + n;
        return 0;
    }
    if (is_ident_start(c)) {
        n = 1;
        while (is_ident_char((unsigned char)text[p + n]))
            n++;
        t->kind = TK_IDENT;
        t->len = n;
        return after_name(text, p + n);
    }
    if (is_digit(c) || (c == '.' && is_digit((unsigned char)text[p + 1]))) {
        n = 1;
        for (;;) {
            unsigned char d = (unsigned char)text[p + n];

            if ((d == 'e' || d == 'E' || d == 'p' || d == 'P') &&
                (text[p + n + 1] == '+' || text[p + n + 1] == '-'))
                n += 2;
            else if (is_ident_char(d) || d == '.')
                n++;
            else
                break;
        }
        t->kind = TK_NUMBER;
        t->len = n;
        return after_name(text, p + n);
    }
    for (i = 0; i < sizeof puncts / sizeof puncts[0]; i++) {
        if (strncmp(text + p, puncts[i].text, puncts[i].len) == 0) {
            t->kind = TK_PUNCT;
            t->punct = puncts[i].code;
            t->len = puncts[i].len;
            return 0;
        }
    }
    t->kind = TK_OTHER;
    t->len = 1;
    /* A '\\' or '$' right after a name was reported with the name. */
    if (p > 0 && is_ident_char((unsigned char)text[p - 1]))
        return 0;
    if (is_ucn_start(text, p))
        return SCAN_UCN;
    /* In assembly source fine before a name or number; L"x" is neither. */
    if (c == '$' && is_ident_char((unsigned char)text[p + 1]) &&
        (!pp->assembly || literal_prefix(text, p + 1) != 0))
        return SCAN_DOLLAR;
    return 0;
}

/* Skips a header-name at text[p] if there is one on this line; returns its length. */
static size_t header_len(const char *text, size_t p)
{
    char close = text[p] == '<' ? '>' : '"';
    size_t q = p + 1;

    if (text[p] != '<' && text[p] != '"')
        return 0;
    while (text[q] != close) {
        if (text[q] == '\n' || text[q] == '\0')
            return 0;
        q++;
    }
    return q + 1 - p;
}

/*
 * The next token of `lx` into *t (location, spelling and flags set; next, id, hs
 * cleared). With header_ok a header-name is recognised. Returns 0, or -1 after a
 * fatal error (t is then TK_EOF).
 */
int lex_next(struct pp *pp, struct lexer *lx, struct tok *t, int header_ok)
{
    const char *text = lx->src->text;
    size_t len = lx->src->len;
    size_t p = lx->pos;
    unsigned flags = lx->bol ? TF_BOL : 0u;

    memset(t, 0, sizeof *t);
    t->file = lx->name;
    for (;;) {
        char c;

        if (p >= len) {
            lx->pos = len;
            t->kind = TK_EOF;
            t->line = (unsigned)((long)lexer_line(lx, len) + lx->line_adjust);
            return pp->fatal ? -1 : 0;
        }
        c = text[p];
        if (c == ' ' || c == '\t' || c == '\v' || c == '\f') {
            /* C17 6.10p5 (a constraint): only space and tab inside a directive. */
            if ((c == '\v' || c == '\f') && lx->directive && !lx->tolerant)
                pp_error_at(pp, lx->name, (unsigned)((long)lexer_line(lx, p) + lx->line_adjust),
                            "%s in a preprocessing directive",
                            c == '\f' ? "form feed" : "vertical tab");
            flags |= TF_SPACE;
            p++;
        } else if (c == '/' && text[p + 1] == '*') {
            size_t start = p;

            p += 2;
            while (p < len && !(text[p] == '*' && text[p + 1] == '/'))
                p++;
            if (p >= len) {
                unsigned line = lexer_line(lx, start);

                lx->pos = len;
                t->kind = TK_EOF;
                pp_fatal_at(pp, lx->name, (unsigned)((long)line + lx->line_adjust),
                            "unterminated comment");
                return -1;
            }
            p += 2;
            flags |= TF_SPACE;
        } else if (c == '/' && text[p + 1] == '/') {
            while (text[p] != '\n')
                p++;
            flags |= TF_SPACE;
        } else if (c == '\n') {
            if (lx->directive) {
                t->kind = TK_NEWLINE;
                t->line = (unsigned)((long)lexer_line(lx, p) + lx->line_adjust);
                t->text = text + p;
                t->len = 0;
                lx->pos = p + 1;
                lx->bol = 1;
                return 0;
            }
            p++;
            flags = TF_BOL | TF_SPACE;
        } else {
            break;
        }
    }
    lx->bol = 0;
    t->flags = (unsigned char)flags;
    t->text = text + p;
    t->line = (unsigned)((long)lexer_line(lx, p) + lx->line_adjust);
    if (header_ok) {
        size_t n = header_len(text, p);

        if (n != 0) {
            t->kind = TK_HEADER;
            t->len = n;
            lx->pos = p + n;
            return 0;
        }
    }
    switch (scan_token(pp, text, p, t)) {
    case SCAN_UNTERMINATED:
        if (!lx->tolerant)
            pp_error_tok(pp, t, "missing terminating %c character", text[p]);
        break;
    case SCAN_UCN:
        if (!lx->tolerant)
            pp_error_tok(pp, t, "universal character names are not supported outside "
                         "character constants and string literals");
        break;
    case SCAN_DOLLAR:
        if (!lx->tolerant)
            pp_error_tok(pp, t, "'$' in an identifier is not supported");
        break;
    default:
        break;
    }
    /* "a$" and "$L'x'" were reported above, with the first token of the pair. */
    if (p > 0 && ((text[p] == '$' && is_ident_char((unsigned char)text[p - 1])) ||
                  (text[p - 1] == '$' && literal_prefix(text, p) != 0)))
        t->flags |= TF_APART;
    if (t->kind == TK_OTHER) {
        unsigned char c = (unsigned char)text[p];

        if (c < 0x20 || c >= 0x7f) {
            if (!lx->tolerant)
                pp_error_tok(pp, t, "stray byte 0x%02x in program", (unsigned)c);
        }
    } else if (t->kind == TK_CHAR && t->len == 2 && !lx->tolerant) {
        pp_error_tok(pp, t, "empty character constant");
    }
    if (t->kind == TK_IDENT) {
        t->id = pp_intern(pp, t->text, t->len);
        if (t->id == NULL) {
            t->kind = TK_EOF;
            return -1;
        }
        /* C17 6.10.3p5 (a constraint): anywhere in processed text except a #define's
         * parameter and replacement lists, where macro_define() checks it. */
        if (t->id == pp->id_va_args && !lx->tolerant && !lx->va_args_ok)
            pp_error_tok(pp, t, "__VA_ARGS__ can only appear in the expansion of a "
                         "variadic macro");
    }
    lx->pos = p + t->len;
    return pp->fatal ? -1 : 0;
}

/*
 * Lexes the first preprocessing token of `text` (len bytes, any content). Returns 1
 * with *t set (text pointing into `text`), or 0 if the text is empty, starts with
 * white space or a comment, contains a new-line or NUL, or starts with a token that
 * scan_token() reports (an unterminated literal, a universal character name, '$' next
 * to a name): such text cannot be one token, and the -E writer separates it.
 */
int lex_first(struct pp *pp, const char *text, size_t len, struct tok *t)
{
    char small[256];
    char *buf = small;

    memset(t, 0, sizeof *t);
    if (len == 0 || memchr(text, '\n', len) != NULL || memchr(text, '\0', len) != NULL)
        return 0;
    if (len + 3 > sizeof small) {
        buf = pp_alloc(pp, len + 3);
        if (buf == NULL)
            return 0;
    }
    memcpy(buf, text, len);
    buf[len] = '\n';
    buf[len + 1] = '\0';
    buf[len + 2] = '\0';
    if (buf[0] == ' ' || buf[0] == '\t' || buf[0] == '\v' || buf[0] == '\f')
        return 0;
    if (buf[0] == '/' && (buf[1] == '*' || buf[1] == '/'))
        return 0;
    if (scan_token(pp, buf, 0, t) != 0)
        return 0;
    t->text = text;
    return 1;
}

/* 1 if `text` is exactly one preprocessing token (set in *t), else 0. */
int lex_buffer(struct pp *pp, const char *text, size_t len, struct tok *t)
{
    if (!lex_first(pp, text, len, t) || t->len != len)
        return 0;
    if (t->kind == TK_IDENT) {
        t->id = pp_intern(pp, text, len);
        if (t->id == NULL)
            return 0;
    }
    return 1;
}
