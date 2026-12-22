/*
 * slopas: the input text. Lines end with a new-line; `#` starts a comment that runs
 * to the end of the line and `;` separates statements, both outside string literals.
 * A statement is any number of labels (`name:` or a numeric local label `N:`),
 * followed by a directive, an instruction, an assignment `name = expr`, or nothing.
 */

#include <string.h>

#include "as.h"
#include "aself.h"

static int define_numeric(struct as *as, const char *s, size_t len)
{
    unsigned n = 0;
    size_t i;
    struct as_sym *sym;

    if (len > 1 && s[0] == '0') {
        as_error(as, "numeric local label %.*s: leading zeros are not supported", (int)len, s);
        return -1;
    }
    if (len > 2) {
        as_error(as, "numeric local label %.*s: only 0 to 99 are supported", (int)len, s);
        return -1;
    }
    for (i = 0; i < len; i++)
        n = n * 10u + (unsigned)(s[i] - '0');
    sym = as->fb_next[n];
    as->fb_next[n] = NULL;
    if (sym == NULL) {
        sym = as_sym_numeric(as, n);
        if (sym == NULL)
            return -1;
    }
    if (as_define_label(as, sym) < 0)
        return -1;
    as->fb_last[n] = sym;
    return 0;
}

static int assignment(struct as *as, struct as_sym *sym, const char *p);

static int statement(struct as *as, const char *s)
{
    for (;;) {
        const char *e, *after;

        s = as_skip_space(s);
        if (!as_is_symchar((unsigned char)*s))
            break;
        e = s;
        while (as_is_symchar((unsigned char)*e))
            e++;
        after = as_skip_space(e);
        if (*after == ':') {
            if (*s >= '0' && *s <= '9') {
                const char *d = s;

                while (d < e && *d >= '0' && *d <= '9')
                    d++;
                if (d != e) {
                    as_error(as, "invalid label %.*s", (int)(e - s), s);
                    return -1;
                }
                if (define_numeric(as, s, (size_t)(e - s)) < 0)
                    return -1;
            } else {
                struct as_sym *sym = as_sym_get(as, s, (size_t)(e - s));

                if (sym == NULL || as_define_label(as, sym) < 0)
                    return -1;
            }
            s = after + 1;
            continue;
        }
        if (*after == '=' && after[1] != '=' && as_is_symstart((unsigned char)*s)) {
            struct as_sym *sym = as_sym_get(as, s, (size_t)(e - s));

            if (sym == NULL)
                return -1;
            return assignment(as, sym, after + 1);
        }
        break;
    }
    if (*s == '\0')
        return 0;
    if (*s == '.') {
        const char *e = s + 1;

        while (as_is_symchar((unsigned char)*e))
            e++;
        return as_directive(as, s, (size_t)(e - s), as_skip_space(e));
    }
    if (*s >= 'a' && *s <= 'z') {
        const char *e = s;

        while ((*e >= 'a' && *e <= 'z') || (*e >= '0' && *e <= '9'))
            e++;
        if (*e != '\0' && *e != ' ' && *e != '\t') {
            as_error(as, "invalid character '%c' in an instruction mnemonic", *e);
            return -1;
        }
        return as_instruction(as, s, (size_t)(e - s), as_skip_space(e));
    }
    as_error(as, "unexpected '%c' at the start of a statement", *s);
    return -1;
}

/* A symbol set to another one gets that one's type and size, as GNU as does: a function
 * type before any other, and a size only if it has none or 0. */
void as_copy_attrs(struct as_sym *to, const struct as_sym *from)
{
    if (from->type != 0xff && (to->type == 0xff || to->type == STT_NOTYPE ||
                               from->type == STT_FUNC))
        to->type = from->type;
    if (from->has_size && (!to->has_size || (to->size.add == NULL && to->size.c == 0))) {
        to->has_size = 1;
        to->size = from->size;
        to->size_line = from->size_line;
    }
}

/* `name = expr` and `.set name, expr`. */
static int assignment(struct as *as, struct as_sym *sym, const char *p)
{
    struct as_value v;

    if (sym->len == 1 && sym->name[0] == '.') {
        /* GNU as moves the location counter */
        as_error(as, "assignment to . (the location counter) is not supported");
        return -1;
    }
    /* GNU as: first this symbol, then those of the expression */
    if (as_sym_place(as, sym) < 0 || as_parse_expr(as, &p, &v) < 0)
        return -1;
    p = as_skip_space(p);
    if (*p != '\0') {
        as_error(as, "unexpected text after an expression: %s", p);
        return -1;
    }
    if (as_check_defined(as, sym) < 0)
        return -1;
    if (as_no_op(as, &v, "a symbol definition") < 0)
        return -1;
    if (v.add != NULL && as_sym_place(as, v.add) < 0)
        return -1;
    if (v.sub != NULL) {
        as_error(as, "symbol %s: a difference of symbols cannot be equated (not supported)",
                 sym->name);
        return -1;
    }
    if (v.add == sym) {
        as_error(as, "symbol %s is defined in terms of itself", sym->name);
        return -1;
    }
    sym->line = as->line;
    if (v.add == NULL) {
        sym->kind = SK_ABS;
        sym->absval = v.c;
    } else {
        sym->kind = SK_EQU;
        sym->equ = v;
        as_copy_attrs(sym, v.add);
        sym->on_label = v.add->on_label || v.add->kind == SK_LABEL;
        sym->late = v.c == 0 && (v.add->kind == SK_UNDEF ||
                                 (v.add->kind == SK_EQU && v.add->late));
    }
    return 0;
}

int as_set_symbol(struct as *as, struct as_sym *sym, const char *p)
{
    return assignment(as, sym, p);
}

/* Splits one line into statements (copied to buf, NUL-terminated) and runs them. */
static int line(struct as *as, const char *s, size_t len, char *buf)
{
    size_t i = 0, n = 0;
    int in_str = 0, rc = 0;

    for (;;) {
        char c = i < len ? s[i] : '\0';

        if (in_str) {
            if (c == '\0') {
                as_error(as, "unterminated string literal");
                return -1;
            }
            buf[n++] = c;
            if (c == '\\' && i + 1 < len) {
                buf[n++] = s[++i];
            } else if (c == '"') {
                in_str = 0;
            }
            i++;
            continue;
        }
        if (c == '"') {
            in_str = 1;
            buf[n++] = c;
            i++;
            continue;
        }
        if (c == '\0' || c == '#' || c == ';') {
            buf[n] = '\0';
            if (statement(as, buf) < 0)
                rc = -1;
            if (as->stop || c != ';')
                return rc;
            n = 0;
            i++;
            continue;
        }
        if (c == '\t' || c == '\r')
            c = ' ';
        if ((unsigned char)c < 0x20 || (unsigned char)c >= 0x7f) {
            as_error(as, "invalid byte 0x%02x outside a string literal", (unsigned char)c);
            return -1;
        }
        buf[n++] = c;
        i++;
    }
}

static int finish_numeric(struct as *as)
{
    int n, rc = 0;

    for (n = 0; n < 100; n++) {
        if (as->fb_next[n] != NULL) {
            as_error_at(as, as->fb_next[n]->line, "numeric local label %df refers to no "
                        "later label %d:", n, n);
            rc = -1;
        }
    }
    return rc;
}

int as_assemble(struct as *as, const char *file, const char *text, size_t len)
{
    size_t start = 0;
    char *buf;

    as->file = file;
    as->line = 0;
    /* No line limit (D-142 choice 22): the buffers for one line and one operand take
     * the longest line, which the input limit bounds. */
    as->maxline = 0;
    while (start < len) {
        const char *nl = memchr(text + start, '\n', len - start);
        size_t end = nl != NULL ? (size_t)(nl - text) : len;

        if (end - start > as->maxline)
            as->maxline = end - start;
        start = end + 1;
    }
    start = 0;
    if (len >= 8 && memcmp(text, "#NO_APP\n", 8) == 0) {
        /* GNU as then reads the text without its comment and space handling */
        as->line = 1;
        as_error(as, "#NO_APP on the first line is not supported");
        return -1;
    }
    buf = as_alloc(as, as->maxline + 1u);
    if (buf == NULL)
        return -1;
    /* .text, .data and .bss exist in every object, in this order; input starts in .text. */
    if (as_section(as, ".text", 5, 0, 0, 0, 0) < 0 ||
        as_section(as, ".data", 5, 0, 0, 0, 0) < 0 || as_section(as, ".bss", 4, 0, 0, 0, 0) < 0)
        return -1;
    as->cur = 0;
    while (start < len && !as->stop) {
        const char *nl = memchr(text + start, '\n', len - start);
        size_t end = nl != NULL ? (size_t)(nl - text) : len;

        as->line++;
        if (memchr(text + start, '\0', end - start) != NULL) {
            as_error(as, "NUL byte in the input");
        } else {
            (void)line(as, text + start, end - start, buf);
        }
        start = end + 1;
    }
    if (as->stop)
        return -1;
    if (finish_numeric(as) < 0 || as_lcomm_finish(as) < 0 || as_merge_finish(as) < 0 ||
        as_check_symbols(as) < 0 || as->errors)
        return -1;
    return as_layout(as);
}
