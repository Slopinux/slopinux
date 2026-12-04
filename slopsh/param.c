#include "expansion.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * ${NAME}, ${#NAME} and the operators of XCU 2.6.2 (D-037):
 *   ${NAME:-word} ${NAME-word}   the value, or word if unset (or null, with ':')
 *   ${NAME:=word} ${NAME=word}   the same, also assigning word to the variable
 *   ${NAME:?word} ${NAME?word}   the value, or an error with word as the message
 *   ${NAME:+word} ${NAME+word}   word if set (and not null, with ':'), else nothing
 *   ${NAME%pat} ${NAME%%pat}     the value without the shortest/longest suffix
 *   ${NAME#pat} ${NAME##pat}     ... prefix matching the pattern
 * Only the word that is needed is expanded. Lengths and patterns count bytes
 * (the C locale, D-014).
 */

enum operation {
    OP_NONE, OP_DEFAULT, OP_ASSIGN, OP_ERROR, OP_ALTERNATIVE,
    OP_SHORT_SUFFIX, OP_LONG_SUFFIX, OP_SHORT_PREFIX, OP_LONG_PREFIX
};

static const char *name_end(const char *name)
{
    if (sh_name_start(*name)) {
        do {
            name++;
        } while (sh_name_char(*name));
        return name;
    }
    if (sh_xp_digit(*name)) {
        while (sh_xp_digit(*name))
            name++;
        return name;
    }
    if (*name != '\0' && strchr("?#$!@*-", *name) != NULL)
        return name + 1;
    return NULL;
}

static int is_pattern(enum operation operation)
{
    return operation >= OP_SHORT_SUFFIX;
}

/* Expands `word` into the current word. */
static int expand_word(struct expansion *expansion, const char *word, unsigned flags)
{
    struct sh_syntax_error ignored;
    expansion->other = 1;
    return sh_xp_walk(&word, expansion, &ignored, flags);
}

/* Expands `word` on its own and returns a malloc'd copy; the current word keeps it
 * only if `keep`. */
char *sh_xp_expand_apart(struct expansion *expansion, const char *word, unsigned flags,
                         int keep)
{
    struct sh_space *space = expansion->space;
    char *mark = space->next;
    char *pattern_mark = expansion->pattern;
    size_t pattern_remaining = expansion->pattern_remaining;
    int fields = expansion->fields;

    expansion->fields = 0;             /* "$@" joins: one string is needed */
    int result = expand_word(expansion, word, flags);
    expansion->fields = fields;
    if (result < 0)
        return NULL;
    size_t length = (size_t)(space->next - mark);
    char *copy = malloc(length + 1);
    if (copy == NULL)
        return NULL;
    memcpy(copy, mark, length);
    copy[length] = '\0';
    if (!keep) {
        space->remaining += length;
        space->next = mark;
        expansion->pattern = pattern_mark;
        expansion->pattern_remaining = pattern_remaining;
    }
    return copy;
}

static int append_text(struct expansion *expansion, const char *text, size_t length)
{
    expansion->other = 1;
    return sh_xp_append(expansion, text, length, 0);
}

/* The pattern of %, %%, # and ##: written pattern characters act, quoted and
 * expanded ones are literal, also inside double quotes (XCU 2.6.2). */
static char *expand_pattern(struct expansion *expansion, const char *word)
{
    struct sh_space *space = expansion->space;
    size_t size = 2 * space->remaining + 1;
    char *pattern = malloc(size);
    if (pattern == NULL)
        return NULL;
    struct expansion inner = {
        .shell = expansion->shell,
        .space = space,
        .pattern = pattern,
        .pattern_remaining = size - 1
    };
    char *mark = space->next;
    struct sh_syntax_error ignored;
    int result = sh_xp_walk(&word, &inner, &ignored, XP_BRACED);
    *inner.pattern = '\0';
    space->remaining += (size_t)(space->next - mark);
    space->next = mark;
    if (result < 0) {
        expansion->reported = inner.reported;
        free(pattern);
        return NULL;
    }
    return pattern;
}

/* The part of `value` left after removing the matching prefix or suffix. */
static void remove_match(char *value, const char *pattern, enum operation operation,
                         size_t *start, size_t *length)
{
    size_t total = strlen(value);
    *start = 0;
    *length = total;
    for (size_t step = 0; step <= total; step++) {
        size_t i;
        int matched;
        if (operation == OP_SHORT_PREFIX || operation == OP_LONG_PREFIX) {
            i = operation == OP_SHORT_PREFIX ? step : total - step;
            char saved = value[i];
            value[i] = '\0';
            matched = sh_match(pattern, value);
            value[i] = saved;
            if (matched) {
                *start = i;
                *length = total - i;
                return;
            }
        } else {
            i = operation == OP_SHORT_SUFFIX ? total - step : step;
            if (sh_match(pattern, value + i)) {
                *length = i;
                return;
            }
        }
    }
}

static int report(struct expansion *expansion, const char *name, size_t name_length,
                  const char *message)
{
    (void)fprintf(stderr, "slopsh: %.*s: %s\n", (int)name_length, name, message);
    return sh_xp_fail(expansion);
}

static int evaluate(struct expansion *expansion, const char *name, size_t name_length,
                    int colon, enum operation operation, const char *word, unsigned flags)
{
    int set;
    char *value = sh_xp_value(expansion->shell, name, name_length, &set);
    if (value == NULL && set) {
        errno = ENOMEM;
        return -1;
    }
    int use_word = !set || (colon && value[0] == '\0');
    int status = 0;

    if (operation == OP_DEFAULT) {
        status = use_word ? expand_word(expansion, word, flags)
                          : append_text(expansion, value, strlen(value));
    } else if (operation == OP_ALTERNATIVE) {
        status = use_word ? (expansion->other = 1, 0) : expand_word(expansion, word, flags);
    } else if (operation == OP_ERROR && use_word) {
        char *message = sh_xp_expand_apart(expansion, word, flags, 0);
        if (message == NULL)
            status = -1;
        else
            status = report(expansion, name, name_length,
                            message[0] != '\0' ? message : "parameter null or not set");
        free(message);
    } else if (operation == OP_ASSIGN && use_word) {
        if (!sh_name_start(*name)) {
            status = report(expansion, name, name_length, "cannot assign in this way");
        } else {
            char *assigned = sh_xp_expand_apart(expansion, word, flags, 1);
            char *variable = malloc(name_length + 1);
            if (variable != NULL) {
                memcpy(variable, name, name_length);
                variable[name_length] = '\0';
            }
            int result = assigned == NULL || variable == NULL ? -1
                : sh_setvar(expansion->shell, variable, assigned, 0);
            if (result == SH_VAR_READONLY)
                status = sh_xp_fail(expansion);
            else if (result < 0)
                status = -1;
            free(assigned);
            free(variable);
        }
    } else if (operation == OP_ERROR || operation == OP_ASSIGN) {
        status = append_text(expansion, value, strlen(value));
    } else if (!set && sh_option(SH_OPT_NOUNSET)) {
        status = sh_xp_unset(expansion, name, name_length);
    } else if (!set) {
        expansion->other = 1;
    } else {
        char *pattern = expand_pattern(expansion, word);
        if (pattern == NULL) {
            status = -1;
        } else {
            size_t start;
            size_t length;
            remove_match(value, pattern, operation, &start, &length);
            status = append_text(expansion, value + start, length);
            free(pattern);
        }
    }
    free(value);
    return status;
}

static int append_length(struct expansion *expansion, const char *name, size_t name_length)
{
    char number[32];
    if (*name == '@' || *name == '*') {
        (void)snprintf(number, sizeof number, "%zu", expansion->shell->positional_count);
    } else {
        int set;
        char *value = sh_xp_value(expansion->shell, name, name_length, &set);
        if (!set && sh_option(SH_OPT_NOUNSET))
            return sh_xp_unset(expansion, name, name_length);
        if (value == NULL && set) {
            errno = ENOMEM;
            return -1;
        }
        (void)snprintf(number, sizeof number, "%zu", value == NULL ? (size_t)0 : strlen(value));
        free(value);
    }
    return append_text(expansion, number, strlen(number));
}

int sh_xp_braced(const char **cursor, struct expansion *expansion,
                 struct sh_syntax_error *error, int quoted)
{
    const char *dollar = *cursor;
    const char *name = dollar + 2;
    int length = 0;

    if (*name == '#' && name[1] != '}') {  /* ${#NAME}; ${#} is $# */
        const char *after = name_end(name + 1);
        if (after != NULL && *after == '}') {
            length = 1;
            name++;
        }
    }
    const char *end = name_end(name);
    if (end == NULL)
        return sh_syntax_fail(error, dollar, *name == '\0' ? "expected '}' to end ${"
                                                           : "unsupported parameter",
                              *name == '\0');
    size_t name_length = (size_t)(end - name);

    if (length || *end == '}') {
        if (*end != '}')
            return sh_syntax_fail(error, end, "expected '}' after parameter", 0);
        *cursor = end + 1;
        if (expansion == NULL)
            return 0;
        if (length)
            return append_length(expansion, name, name_length);
        if (*name == '@' || *name == '*')
            return sh_xp_positionals(expansion, *name == '@' || !quoted);
        expansion->other = 1;
        return sh_xp_append_value(expansion, name, name_length);
    }

    int colon = *end == ':';
    const char *op = end + colon;
    enum operation operation = OP_NONE;
    if (*op == '-')
        operation = OP_DEFAULT;
    else if (*op == '=')
        operation = OP_ASSIGN;
    else if (*op == '?')
        operation = OP_ERROR;
    else if (*op == '+')
        operation = OP_ALTERNATIVE;
    else if (!colon && *op == '%')
        operation = op[1] == '%' ? OP_LONG_SUFFIX : OP_SHORT_SUFFIX;
    else if (!colon && *op == '#')
        operation = op[1] == '#' ? OP_LONG_PREFIX : OP_SHORT_PREFIX;
    if (operation == OP_NONE)
        return sh_syntax_fail(error, end, "expected '}' after parameter", 0);
    const char *word = op + 1 + (operation == OP_LONG_SUFFIX || operation == OP_LONG_PREFIX);

    /* Inside double quotes the word is quoted too, and ' is an ordinary character,
     * except in a pattern, whose quoting is its own. */
    unsigned flags = XP_BRACED;
    if (quoted && !is_pattern(operation))
        flags |= XP_INACTIVE | XP_SQUOTE_LITERAL;
    const char *word_end = word;
    if (sh_xp_walk(&word_end, NULL, error, flags) < 0)
        return -1;
    *cursor = word_end + 1;
    if (expansion == NULL)
        return 0;
    return evaluate(expansion, name, name_length, colon, operation, word, flags);
}
