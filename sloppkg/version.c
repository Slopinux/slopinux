/*
 * Package names, versions and relations (docs/SLOPPKG.md §3, §4).
 */

#include <stddef.h>
#include <string.h>

#include "sloppkg.h"

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int sp_name_valid(const char *name, size_t len)
{
    size_t i;

    if (len == 0 || len > SP_NAME_MAX)
        return 0;
    if (!((name[0] >= 'a' && name[0] <= 'z') || is_digit(name[0])))
        return 0;
    for (i = 0; i < len; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || is_digit(c) || c == '+' || c == '.' ||
              c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

int sp_version_valid(const char *version, size_t len)
{
    size_t i;

    if (len == 0 || len > SP_VERSION_MAX || !is_digit(version[0]))
        return 0;
    for (i = 0; i < len; i++) {
        char c = version[i];

        if (!(is_digit(c) || is_letter(c) || c == '.' || c == '+' || c == '~' || c == '-'))
            return 0;
        /* A digit run of more than one digit must not start with 0. */
        if (c == '0' && (i == 0 || !is_digit(version[i - 1])) && i + 1 < len &&
            is_digit(version[i + 1]))
            return 0;
    }
    return 1;
}

/* Token classes, in ascending order (docs/SLOPPKG.md §4). */
enum { CLASS_TILDE, CLASS_END, CLASS_DASH, CLASS_PLUS, CLASS_DOT, CLASS_LETTERS,
       CLASS_DIGITS };

static int token_class(const char *p)
{
    if (*p == '\0')
        return CLASS_END;
    if (*p == '~')
        return CLASS_TILDE;
    if (*p == '-')
        return CLASS_DASH;
    if (*p == '+')
        return CLASS_PLUS;
    if (*p == '.')
        return CLASS_DOT;
    if (is_letter(*p))
        return CLASS_LETTERS;
    return CLASS_DIGITS;
}

static size_t run_length(const char *p, int (*member)(char))
{
    size_t n = 0;

    while (p[n] != '\0' && member(p[n]))
        n++;
    return n;
}

/* Returns <0, 0 or >0. Both arguments must be valid versions. */
int sp_version_compare(const char *a, const char *b)
{
    for (;;) {
        int ca = token_class(a);
        int cb = token_class(b);

        if (ca != cb)
            return ca < cb ? -1 : 1;
        if (ca == CLASS_END)
            return 0;
        if (ca == CLASS_DIGITS || ca == CLASS_LETTERS) {
            int (*member)(char) = ca == CLASS_DIGITS ? is_digit : is_letter;
            size_t la = run_length(a, member);
            size_t lb = run_length(b, member);
            size_t common = la < lb ? la : lb;
            int c;

            if (ca == CLASS_DIGITS && la != lb)
                return la < lb ? -1 : 1;
            c = memcmp(a, b, common);
            if (c != 0)
                return c < 0 ? -1 : 1;
            if (la != lb)
                return la < lb ? -1 : 1;
            a += la;
            b += lb;
        } else {
            a++;
            b++;
        }
    }
}

int sp_relation_parse(const char *text, struct sp_relation *rel)
{
    const char *space = strchr(text, ' ');
    size_t name_len = space != NULL ? (size_t)(space - text) : strlen(text);
    const char *op;
    const char *version;
    size_t op_len;

    rel->text = text;
    if (!sp_name_valid(text, name_len))
        return -1;
    memcpy(rel->name, text, name_len);
    rel->name[name_len] = '\0';
    rel->op = SP_OP_NONE;
    rel->version[0] = '\0';
    if (space == NULL)
        return 0;

    op = space + 1;
    space = strchr(op, ' ');
    if (space == NULL)
        return -1;
    op_len = (size_t)(space - op);
    if (op_len == 1 && op[0] == '=')
        rel->op = SP_OP_EQ;
    else if (op_len == 1 && op[0] == '<')
        rel->op = SP_OP_LT;
    else if (op_len == 2 && op[0] == '<' && op[1] == '=')
        rel->op = SP_OP_LE;
    else if (op_len == 1 && op[0] == '>')
        rel->op = SP_OP_GT;
    else if (op_len == 2 && op[0] == '>' && op[1] == '=')
        rel->op = SP_OP_GE;
    else
        return -1;
    version = space + 1;
    if (!sp_version_valid(version, strlen(version)))
        return -1;
    memcpy(rel->version, version, strlen(version) + 1);
    return 0;
}

int sp_relation_satisfied(const struct sp_relation *rel, const char *version)
{
    int c;

    if (rel->op == SP_OP_NONE)
        return 1;
    c = sp_version_compare(version, rel->version);
    switch (rel->op) {
    case SP_OP_EQ:
        return c == 0;
    case SP_OP_LT:
        return c < 0;
    case SP_OP_LE:
        return c <= 0;
    case SP_OP_GT:
        return c > 0;
    case SP_OP_GE:
        return c >= 0;
    case SP_OP_NONE:
        break;
    }
    return 1;
}
