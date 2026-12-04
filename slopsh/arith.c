#include "expansion.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Arithmetic expansion $((expression)) (XCU 2.6.4, D-038). The text is first
 * expanded as if in double quotes, then evaluated as a C-like expression on
 * signed 64-bit integers:
 *   ( )   unary + - ~ !   * / %   + -   << >>   < <= > >=   == !=   &   ^   |
 *   &&   ||   ?:   = *= /= %= += -= <<= >>= &= ^= |=
 * Overflow, division by zero and shift counts outside 0..63 are errors. A variable
 * named without `$` must hold an integer (empty or unset is 0). ++, -- and the
 * comma operator are not supported. The branch of &&, || or ?: that is not taken
 * is parsed but not evaluated.
 */

enum { ARITH_DEPTH_MAX = 200 };

/* sloplibc has no <limits.h>; the compiler defines the range of long. */
#define LONG_MAX __LONG_MAX__
#define LONG_MIN (-__LONG_MAX__ - 1L)

struct arith {
    struct expansion *expansion;
    const char *p;
    unsigned depth;
    const char *error;                 /* first error message */
    char subject[64];                  /* a variable named in the message */
};

static int fail(struct arith *a, const char *message)
{
    if (a->error == NULL)
        a->error = message;
    return -1;
}

static void blanks(struct arith *a)
{
    while (*a->p == ' ' || *a->p == '\t' || *a->p == '\n')
        a->p++;
}

/* Operators, longest first so "<<=" is not read as "<<" or "<". */
static const char *const operators[] = {
    "<<=", ">>=", "&&", "||", "<<", ">>", "<=", ">=", "==", "!=", "+=", "-=", "*=",
    "/=", "%=", "&=", "^=", "|=", "++", "--", "+", "-", "*", "/", "%", "<", ">", "&",
    "|", "^", "!", "~", "?", ":", "=", "(", ")"
};

/* The operator at the cursor, or NULL. */
static const char *peek(struct arith *a)
{
    blanks(a);
    for (size_t i = 0; i < sizeof operators / sizeof operators[0]; i++) {
        size_t length = strlen(operators[i]);
        if (strncmp(a->p, operators[i], length) == 0)
            return operators[i];
    }
    return NULL;
}

static int is(const char *op, const char *text)
{
    return op != NULL && strcmp(op, text) == 0;
}

static int accept(struct arith *a, const char *text)
{
    if (!is(peek(a), text))
        return 0;
    a->p += strlen(text);
    return 1;
}

static int digit_value(char c, int base)
{
    int value = c >= '0' && c <= '9' ? c - '0'
        : c >= 'a' && c <= 'f' ? c - 'a' + 10
        : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
    return value < base ? value : -1;
}

/* An integer constant (decimal, 0 octal or 0x hexadecimal) whose magnitude is at
 * most `limit`. */
static int magnitude(const char **cursor, unsigned long limit, unsigned long *value)
{
    const char *p = *cursor;
    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (p[0] == '0') {
        base = 8;
    }
    const char *digits = p;
    unsigned long total = 0;
    for (; digit_value(*p, base) >= 0; p++) {
        if (total > limit / (unsigned long)base)
            return -1;
        total = total * (unsigned long)base + (unsigned long)digit_value(*p, base);
        if (total > limit)
            return -1;
    }
    if (p == digits || sh_name_char(*p))
        return -1;
    *value = total;
    *cursor = p;
    return 0;
}

/* A constant in an expression: 0..LONG_MAX (a minus sign is an operator). */
static int constant(const char **cursor, long *value)
{
    unsigned long total;
    if (magnitude(cursor, (unsigned long)LONG_MAX, &total) < 0)
        return -1;
    *value = (long)total;
    return 0;
}

static int set_subject(struct arith *a, const char *name, size_t length)
{
    (void)snprintf(a->subject, sizeof a->subject, "%.*s", (int)length, name);
    return -1;
}

/* A variable's value as an integer, optionally signed; empty or unset is 0. */
static int variable(struct arith *a, const char *name, size_t length, long *value)
{
    int set;
    char *text = sh_xp_value(a->expansion->shell, name, length, &set);
    if (text == NULL && set) {
        errno = ENOMEM;
        return fail(a, NULL);
    }
    if (!set && sh_option(SH_OPT_NOUNSET)) {
        set_subject(a, name, length);
        return fail(a, "parameter not set");
    }
    *value = 0;
    int status = 0;
    if (text != NULL) {
        const char *p = text;
        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
        int negative = *p == '-';
        if (*p == '-' || *p == '+')
            p++;
        if (*p != '\0' || p != text) {
            /* With a minus sign the magnitude may be LONG_MAX + 1: LONG_MIN, which
             * $((...)) itself produces (PR #35 review). */
            unsigned long total = 0;
            unsigned long limit = (unsigned long)LONG_MAX + (negative ? 1UL : 0UL);
            if (magnitude(&p, limit, &total) < 0)
                status = -1;
            while (*p == ' ' || *p == '\t' || *p == '\n')
                p++;
            if (*p != '\0')
                status = -1;
            if (status == 0)
                *value = !negative ? (long)total
                    : total > (unsigned long)LONG_MAX ? LONG_MIN : -(long)total;
        }
    }
    free(text);
    if (status < 0) {
        set_subject(a, name, length);
        return fail(a, "not a number");
    }
    return 0;
}

static int assignment(struct arith *a, long *value, int skip);

static int primary(struct arith *a, long *value, int skip)
{
    blanks(a);
    *value = 0;
    if (accept(a, "(")) {
        if (++a->depth > ARITH_DEPTH_MAX)
            return fail(a, "expression nested too deeply");
        if (assignment(a, value, skip) < 0)
            return -1;
        a->depth--;
        return accept(a, ")") ? 0 : fail(a, "expected ')'");
    }
    if (sh_xp_digit(*a->p))
        return constant(&a->p, value) < 0 ? fail(a, "invalid number") : 0;
    if (sh_name_start(*a->p)) {
        const char *name = a->p;
        while (sh_name_char(*a->p))
            a->p++;
        return skip ? 0 : variable(a, name, (size_t)(a->p - name), value);
    }
    return fail(a, *a->p == '\0' ? "expression ends early" : "expected a number or a name");
}

static int unary(struct arith *a, long *value, int skip)
{
    const char *op = peek(a);
    if (is(op, "++") || is(op, "--"))
        return fail(a, "++ and -- are not supported");
    if (!is(op, "+") && !is(op, "-") && !is(op, "~") && !is(op, "!"))
        return primary(a, value, skip);
    a->p++;
    if (*op == '-') {
        /* -9223372036854775808, as $((x)) prints LONG_MIN and $(($x)) reads it
         * back: the constant itself is one past LONG_MAX (PR #35 review). */
        blanks(a);
        const char *start = a->p;
        unsigned long total;
        if (sh_xp_digit(*a->p) &&
            magnitude(&a->p, (unsigned long)LONG_MAX + 1UL, &total) == 0 &&
            total == (unsigned long)LONG_MAX + 1UL) {
            *value = skip ? 0 : LONG_MIN;
            return 0;
        }
        a->p = start;
    }
    if (++a->depth > ARITH_DEPTH_MAX)
        return fail(a, "expression nested too deeply");
    if (unary(a, value, skip) < 0)
        return -1;
    a->depth--;
    if (skip)
        return 0;
    if (*op == '-') {
        if (*value == LONG_MIN)
            return fail(a, "overflow");
        *value = -*value;
    } else if (*op == '~') {
        *value = ~*value;
    } else if (*op == '!') {
        *value = *value == 0;
    }
    return 0;
}

static int precedence(const char *op)
{
    static const struct {
        const char *op;
        int level;
    } levels[] = {
        {"*", 10}, {"/", 10}, {"%", 10}, {"+", 9}, {"-", 9}, {"<<", 8}, {">>", 8},
        {"<", 7}, {"<=", 7}, {">", 7}, {">=", 7}, {"==", 6}, {"!=", 6}, {"&", 5},
        {"^", 4}, {"|", 3}, {"&&", 2}, {"||", 1}
    };
    for (size_t i = 0; op != NULL && i < sizeof levels / sizeof levels[0]; i++) {
        if (strcmp(levels[i].op, op) == 0)
            return levels[i].level;
    }
    return 0;
}

/* `left op right` for the binary and compound-assignment operators. */
static int apply(struct arith *a, const char *op, long *left, long right)
{
    long result = 0;
    switch (op[0]) {
    case '*':
        if (__builtin_mul_overflow(*left, right, &result))
            return fail(a, "overflow");
        break;
    case '/':
    case '%':
        if (right == 0)
            return fail(a, "division by zero");
        if (*left == LONG_MIN && right == -1) {
            if (op[0] == '/')
                return fail(a, "overflow");
            result = 0;
        } else {
            result = op[0] == '/' ? *left / right : *left % right;
        }
        break;
    case '+':
        if (__builtin_add_overflow(*left, right, &result))
            return fail(a, "overflow");
        break;
    case '-':
        if (__builtin_sub_overflow(*left, right, &result))
            return fail(a, "overflow");
        break;
    case '<':
    case '>':
        if (op[1] == op[0]) {          /* << and >> */
            if (right < 0 || right > 63)
                return fail(a, "shift count out of range");
            if (op[0] == '>') {
                result = *left >> right;   /* arithmetic: the sign is kept */
            } else {
                result = (long)((unsigned long)*left << right);
                if (result >> right != *left)
                    return fail(a, "overflow");
            }
        } else if (op[0] == '<') {
            result = op[1] == '=' ? *left <= right : *left < right;
        } else {
            result = op[1] == '=' ? *left >= right : *left > right;
        }
        break;
    case '=':
        result = *left == right;
        break;
    case '!':
        result = *left != right;
        break;
    case '&':
        result = *left & right;
        break;
    case '^':
        result = *left ^ right;
        break;
    case '|':
        result = *left | right;
        break;
    default:
        return fail(a, "unknown operator");
    }
    *left = result;
    return 0;
}

static int binary(struct arith *a, long *value, int skip, int minimum)
{
    if (unary(a, value, skip) < 0)
        return -1;
    for (;;) {
        const char *op = peek(a);
        int level = precedence(op);
        if (level == 0 || level < minimum)
            return 0;
        a->p += strlen(op);
        long right;
        if (is(op, "&&") || is(op, "||")) {
            int decided = is(op, "&&") ? *value == 0 : *value != 0;
            if (binary(a, &right, skip || decided, level + 1) < 0)
                return -1;
            if (!skip)
                *value = decided ? !is(op, "&&") : right != 0;
            continue;
        }
        if (binary(a, &right, skip, level + 1) < 0)
            return -1;
        if (!skip && apply(a, op, value, right) < 0)
            return -1;
    }
}

static int conditional(struct arith *a, long *value, int skip)
{
    if (binary(a, value, skip, 1) < 0)
        return -1;
    if (!accept(a, "?"))
        return 0;
    long then_value;
    long else_value;
    if (++a->depth > ARITH_DEPTH_MAX)
        return fail(a, "expression nested too deeply");
    if (assignment(a, &then_value, skip || *value == 0) < 0)
        return -1;
    if (!accept(a, ":"))
        return fail(a, "expected ':'");
    if (conditional(a, &else_value, skip || *value != 0) < 0)
        return -1;
    a->depth--;
    *value = *value != 0 ? then_value : else_value;
    return 0;
}

static int assignment(struct arith *a, long *value, int skip)
{
    blanks(a);
    const char *start = a->p;
    if (sh_name_start(*a->p)) {
        while (sh_name_char(*a->p))
            a->p++;
        size_t length = (size_t)(a->p - start);
        const char *op = peek(a);
        size_t op_length = op == NULL ? 0 : strlen(op);
        if (op != NULL && op[op_length - 1] == '=' && !is(op, "==") && !is(op, "!=") &&
            !is(op, "<=") && !is(op, ">=")) {
            a->p += op_length;
            if (++a->depth > ARITH_DEPTH_MAX)
                return fail(a, "expression nested too deeply");
            if (assignment(a, value, skip) < 0)
                return -1;
            a->depth--;
            if (skip)
                return 0;
            if (op_length > 1) {       /* x op= y is x = x op y */
                char binary_op[3] = {op[0], op_length == 3 ? op[1] : '\0', '\0'};
                long current;
                if (variable(a, start, length, &current) < 0 ||
                    apply(a, binary_op, &current, *value) < 0)
                    return -1;
                *value = current;
            }
            char name[256];
            char text[32];
            if (length >= sizeof name)
                return fail(a, "variable name too long");
            memcpy(name, start, length);
            name[length] = '\0';
            (void)snprintf(text, sizeof text, "%ld", *value);
            int result = sh_setvar(a->expansion->shell, name, text, 0);
            if (result == SH_VAR_READONLY) {
                a->error = "";         /* already reported */
                return -1;
            }
            return result < 0 ? fail(a, NULL) : 0;
        }
        a->p = start;
    }
    return conditional(a, value, skip);
}

/* Evaluates `text` (already expanded) into *value. */
static int evaluate(struct expansion *expansion, const char *text, long *value)
{
    struct arith a = {.expansion = expansion, .p = text};
    blanks(&a);
    if (*a.p == '\0') {                /* $(( )) is 0 */
        *value = 0;
        return 0;
    }
    if (assignment(&a, value, 0) == 0) {
        blanks(&a);
        if (*a.p == '\0')
            return 0;
        const char *op = peek(&a);
        (void)fail(&a, is(op, "++") || is(op, "--") ? "++ and -- are not supported"
                       : *a.p == ')' ? "unbalanced ')'" : "unexpected text after the expression");
    }
    if (a.error == NULL)
        a.error = strerror(errno);
    if (a.error[0] != '\0') {
        if (a.subject[0] != '\0')
            (void)fprintf(stderr, "slopsh: $((%s)): %s: %s\n", text, a.subject, a.error);
        else
            (void)fprintf(stderr, "slopsh: $((%s)): %s\n", text, a.error);
    }
    return sh_xp_fail(expansion);
}

int sh_xp_arithmetic(const char **cursor, struct expansion *expansion,
                     struct sh_syntax_error *error)
{
    const char *dollar = *cursor;
    const char *inner = dollar + 3;
    const char *end = inner;
    unsigned flags = XP_ARITH | XP_INACTIVE | XP_SQUOTE_LITERAL;

    if (sh_xp_walk(&end, NULL, error, flags) < 0)
        return -1;
    if (end[1] != ')')
        return sh_syntax_fail(error, end, "expected '))' to end $((", end[1] == '\0');
    *cursor = end + 2;
    if (expansion == NULL)
        return 0;

    char *text = sh_xp_expand_apart(expansion, inner, flags, 0);
    if (text == NULL)
        return -1;
    long value;
    int status = evaluate(expansion, text, &value);
    free(text);
    if (status < 0)
        return -1;
    char number[32];
    (void)snprintf(number, sizeof number, "%ld", value);
    expansion->other = 1;
    return sh_xp_append(expansion, number, strlen(number), 0);
}
