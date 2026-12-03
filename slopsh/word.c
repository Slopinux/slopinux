#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

struct expansion {
    const struct sh_state *shell;
    char *output;
    size_t remaining;
};

int sh_name_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int digit(char c)
{
    return c >= '0' && c <= '9';
}

int sh_name_char(char c)
{
    return sh_name_start(c) || digit(c);
}

static int append(struct expansion *expansion, const char *text, size_t length)
{
    if (expansion == NULL)
        return 0;
    if (length > expansion->remaining) {
        errno = E2BIG;
        return -1;
    }
    memcpy(expansion->output, text, length);
    expansion->output += length;
    expansion->remaining -= length;
    return 0;
}

static const char *expansion_value(const struct sh_state *shell, const char *name,
                                   size_t length, char *buffer)
{
    if (name[0] == '?') {
        (void)snprintf(buffer, 32, "%d", shell->status);
    } else if (name[0] == '#') {
        (void)snprintf(buffer, 32, "%zu", shell->positional_count);
    } else if (name[0] == '$') {
        (void)snprintf(buffer, 32, "%d", shell->pid);
    } else if (digit(name[0])) {
        size_t position = 0;

        for (size_t i = 0; i < length; i++) {
            size_t value = (size_t)(name[i] - '0');
            if (position > (size_t)-1 / 10 ||
                value > (size_t)-1 - position * 10)
                return "";
            position = position * 10 + value;
        }
        if (position == 0)
            return shell->name;
        if (position <= shell->positional_count)
            return shell->positionals[position - 1];
        return "";
    } else {
        memcpy(buffer, name, length);
        buffer[length] = '\0';
        return sh_getvar(shell, buffer);
    }
    return buffer;
}

static int parameter(const char **cursor, struct expansion *expansion,
                     const char **error)
{
    const char *dollar = (*cursor)++;
    const char *name = *cursor;
    const char *end;
    int braced = *name == '{';

    if (braced)
        name++;
    end = name;
    if (sh_name_start(*end)) {
        do {
            end++;
        } while (sh_name_char(*end));
    } else if (digit(*end)) {
        end++;
        while (braced && digit(*end))
            end++;
    } else if (*end == '?' || *end == '#' || *end == '$') {
        end++;
    } else if (braced || (*end != '\0' && strchr("(@*!-", *end) != NULL)) {
        *error = "unsupported parameter or command substitution";
        return -1;
    } else {
        return append(expansion, dollar, 1);
    }
    if (braced && *end != '}') {
        *error = "expected '}' after parameter";
        return -1;
    }
    *cursor = end + braced;
    if (expansion != NULL) {
        char buffer[SH_LINE_MAX + 1];
        const char *value = expansion_value(expansion->shell, name,
                                            (size_t)(end - name), buffer);
        if (value != NULL)
            return append(expansion, value, strlen(value));
    }
    return 0;
}

static int word_end(char c)
{
    return c == '\0' || strchr(" \t;|&<>()", c) != NULL;
}

/* A null expansion validates syntax using the same quoting rules as evaluation. */
static int walk_word(const char **cursor, struct expansion *expansion, const char **error)
{
    char quote = '\0';

    while (**cursor != '\0' && (quote != '\0' || !word_end(**cursor))) {
        const char *literal = (*cursor)++;
        char c = *literal;

        if (c == quote) {
            quote = '\0';
            continue;
        }
        if (quote == '\0' && (c == '\'' || c == '"')) {
            quote = c;
            continue;
        }
        if (quote != '\'' && c == '`') {
            *error = "command substitution is not supported";
            return -1;
        }
        if (quote != '\'' && c == '$') {
            *cursor = literal;
            if (parameter(cursor, expansion, error) < 0)
                return -1;
            continue;
        }
        if (quote != '\'' && c == '\\') {
            char next = **cursor;
            if (next == '\0') {
                *error = "unfinished escape";
                return -1;
            }
            if (quote == '\0' || strchr("$`\"\\", next) != NULL)
                literal = (*cursor)++;
        }
        if (append(expansion, literal, 1) < 0)
            return -1;
    }
    if (quote != '\0') {
        *error = "unclosed quote";
        return -1;
    }
    return 0;
}

int sh_scan_word(const char **cursor, struct sh_word *word, const char **error)
{
    const char *start = *cursor;
    const char *name_end = start;

    if (word_end(*start)) {
        *error = "unsupported operator";
        return -1;
    }
    if (walk_word(cursor, NULL, error) < 0)
        return -1;
    if (sh_name_start(*name_end)) {
        do {
            name_end++;
        } while (sh_name_char(*name_end));
    }
    *word = (struct sh_word){
        .text = start,
        .length = (size_t)(*cursor - start),
        .name_length = *name_end == '=' ? (size_t)(name_end - start) : 0
    };
    return 0;
}

int sh_expand(const struct sh_word *word, const struct sh_state *shell,
              char **output, size_t *available)
{
    const char *cursor = word->text;
    const char *error = NULL;
    struct expansion expansion = {shell, *output, *available};

    if (walk_word(&cursor, &expansion, &error) < 0 ||
        append(&expansion, "", 1) < 0)
        return -1;
    *output = expansion.output;
    *available = expansion.remaining;
    return 0;
}
