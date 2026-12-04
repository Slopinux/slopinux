#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/*
 * One scanner both validates a word (expansion == NULL) and expands it.
 * When the word may be globbed, a parallel pattern is built in which every
 * quoted, escaped or expanded byte that is special to sh_match is preceded by
 * a backslash, so only pattern characters written unquoted in the script act.
 */
struct expansion {
    struct sh_state *shell;
    struct sh_space *space;
    char *pattern;                     /* NULL when the word is not globbed */
    size_t pattern_remaining;
    int glob;                          /* an unquoted '*', '?' or '[' was seen */
    int reported;                      /* a diagnostic was already printed */
    int fields;                        /* "$@" may split the word into several fields */
    size_t breaks;                     /* field boundaries ('\0') written so far */
    int saw_list;                      /* "$@" or unquoted $* was expanded */
    int listed;                        /* ... with at least one parameter */
    int other;                         /* anything else contributed to the word */
};

static char pattern_buffer[2 * SH_ARGUMENT_BYTES + 1];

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

static int pattern_append(struct expansion *expansion, const char *text, size_t length,
                          int active)
{
    if (expansion->pattern == NULL)
        return 0;
    for (size_t i = 0; i < length; i++) {
        char c = text[i];
        int special = c != '\0' && strchr("*?[]!-:\\", c) != NULL;
        size_t need = special && !active ? 2 : 1;

        if (active && (c == '*' || c == '?' || c == '['))
            expansion->glob = 1;
        if (need > expansion->pattern_remaining) {
            errno = E2BIG;
            return -1;
        }
        if (need == 2)
            *expansion->pattern++ = '\\';
        *expansion->pattern++ = c;
        expansion->pattern_remaining -= need;
    }
    return 0;
}

static int append(struct expansion *expansion, const char *text, size_t length, int active)
{
    if (expansion == NULL)
        return 0;
    struct sh_space *space = expansion->space;
    if (length > space->remaining) {
        errno = E2BIG;
        return -1;
    }
    memcpy(space->next, text, length);
    space->next += length;
    space->remaining -= length;
    return pattern_append(expansion, text, length, active);
}

/* Not inlined: its buffer must not sit in parameter()'s frame, which stays
 * live while command substitutions are parsed recursively. */
static const char *expansion_value(const struct sh_state *shell, const char *name,
                                   size_t length, char *buffer);

/* `set -u`: expanding an unset parameter is an expansion error, which ends a
 * non-interactive shell (XCU 2.8.1). */
static int unset_parameter(struct expansion *expansion, const char *name, size_t length)
{
    (void)fprintf(stderr, "slopsh: %.*s: parameter not set\n", (int)length, name);
    expansion->reported = 1;
    if (!expansion->shell->interactive)
        expansion->shell->exiting = 1;
    return -1;
}

__attribute__((noinline))
static int append_value(struct expansion *expansion, const char *name, size_t length)
{
    char buffer[SH_LINE_MAX + 1];
    const char *value = expansion_value(expansion->shell, name, length, buffer);
    if (value == NULL)
        return sh_option(SH_OPT_NOUNSET) ? unset_parameter(expansion, name, length) : 0;
    return append(expansion, value, strlen(value), 0);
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
    } else if (name[0] == '-') {
        sh_option_dash(shell, buffer);
    } else if (name[0] == '!') {       /* unset until a background job starts */
        if (shell->last_background == 0)
            return NULL;
        (void)snprintf(buffer, 32, "%d", (int)shell->last_background);
    } else if (digit(name[0])) {
        size_t position = 0;

        for (size_t i = 0; i < length; i++) {
            size_t value = (size_t)(name[i] - '0');
            if (position > (size_t)-1 / 10 ||
                value > (size_t)-1 - position * 10)
                return NULL;
            position = position * 10 + value;
        }
        if (position == 0)
            return shell->name;
        if (position <= shell->positional_count)
            return shell->positionals[position - 1];
        return NULL;
    } else {
        memcpy(buffer, name, length);
        buffer[length] = '\0';
        return sh_getvar(shell, buffer);
    }
    return buffer;
}

/*
 * $@ and $* (POSIX XCU 2.5.2). With `separate` ($@, or $* unquoted, since Slopsh never
 * splits fields), each positional parameter becomes its own field where fields are
 * being produced; otherwise (quoted $*, or a context that needs one string, such as
 * an assignment) they are joined with spaces. Slopsh has no IFS: the separator is
 * always a space.
 */
static int append_positionals(struct expansion *expansion, int separate)
{
    const struct sh_state *shell = expansion->shell;
    int split = separate && expansion->fields;

    if (separate) {
        expansion->saw_list = 1;
        if (shell->positional_count > 0)
            expansion->listed = 1;
    } else
        expansion->other = 1;
    for (size_t i = 0; i < shell->positional_count; i++) {
        if (i > 0) {
            if (append(expansion, split ? "" : " ", 1, 0) < 0)
                return -1;
            expansion->breaks += split;
        }
        const char *value = shell->positionals[i];
        if (append(expansion, value, strlen(value), 0) < 0)
            return -1;
    }
    return 0;
}

static int substitution(const char **cursor, struct expansion *expansion,
                        struct sh_syntax_error *error)
{
    const char *dollar = *cursor - 2;
    const char *inner = *cursor;

    if (*inner == '(')
        return sh_syntax_fail(error, dollar, "arithmetic expansion is not supported", 0);
    if (sh_skip_substitution(cursor, error) < 0)
        return -1;
    if (expansion == NULL)
        return 0;

    expansion->other = 1;
    char *start = expansion->space->next;
    if (sh_substitute(expansion->shell, inner, expansion->space) < 0) {
        expansion->reported = 1;
        return -1;
    }
    return pattern_append(expansion, start, (size_t)(expansion->space->next - start), 0);
}

static int parameter(const char **cursor, struct expansion *expansion,
                     struct sh_syntax_error *error, int quoted)
{
    const char *dollar = (*cursor)++;
    const char *name = *cursor;
    const char *end;
    int braced = *name == '{';

    if (*name == '(') {
        (*cursor)++;
        return substitution(cursor, expansion, error);
    }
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
    } else if (*end != '\0' && strchr("?#$!@*-", *end) != NULL) {
        end++;
    } else if (braced) {
        return sh_syntax_fail(error, dollar, "unsupported parameter", 0);
    } else {
        return append(expansion, dollar, 1, 0);
    }
    if (braced && *end != '}')
        return sh_syntax_fail(error, end, "expected '}' after parameter", 0);
    *cursor = end + braced;
    if (expansion == NULL)
        return 0;
    if (*name == '@' || *name == '*')
        return append_positionals(expansion, *name == '@' || !quoted);
    expansion->other = 1;
    return append_value(expansion, name, (size_t)(end - name));
}

int sh_word_end(char c)
{
    return c == '\0' || strchr(" \t\n;|&<>()", c) != NULL;
}

int sh_valid_name(const char *name)
{
    if (!sh_name_start(*name++))
        return 0;
    while (*name != '\0') {
        if (!sh_name_char(*name++))
            return 0;
    }
    return 1;
}

static int walk_word(const char **cursor, struct expansion *expansion,
                     struct sh_syntax_error *error)
{
    char quote = '\0';
    const char *quote_start = *cursor;
    int list_before_quote = 0;

    while (**cursor != '\0' && (quote != '\0' || !sh_word_end(**cursor))) {
        const char *literal = (*cursor)++;
        char c = *literal;
        int active = quote == '\0';

        if (c == quote) {
            /* "" without "$@" inside is an empty field of its own, like ''. */
            if (quote == '"' && expansion != NULL && expansion->saw_list == list_before_quote)
                expansion->other = 1;
            quote = '\0';
            continue;
        }
        if (quote == '\0' && (c == '\'' || c == '"')) {
            quote = c;
            quote_start = literal;
            if (expansion != NULL)
                list_before_quote = expansion->saw_list;
            if (c == '\'' && expansion != NULL)
                expansion->other = 1;  /* '' is an empty field of its own */
            continue;
        }
        if (quote != '\'' && c == '`')
            return sh_syntax_fail(error, literal,
                                  "backquote substitution is not supported; use $(...)", 0);
        if (quote != '\'' && c == '$') {
            *cursor = literal;
            if (parameter(cursor, expansion, error, quote == '"') < 0)
                return -1;
            continue;
        }
        if (quote != '\'' && c == '\\') {
            char next = **cursor;
            if (next == '\0')
                return sh_syntax_fail(error, literal, "unfinished escape", 1);
            if (next == '\n') {        /* line continuation */
                (*cursor)++;
                continue;
            }
            if (quote == '\0' || strchr("$`\"\\", next) != NULL) {
                literal = (*cursor)++;
                active = 0;
            }
        }
        if (expansion != NULL)
            expansion->other = 1;
        if (append(expansion, literal, 1, active) < 0)
            return -1;
    }
    if (quote != '\0')
        return sh_syntax_fail(error, quote_start, "unclosed quote", 1);
    return 0;
}

int sh_scan_word(const char **cursor, struct sh_word *word, struct sh_syntax_error *error)
{
    const char *start = *cursor;
    const char *name_end = start;

    if (sh_word_end(*start))
        return sh_syntax_fail(error, start, "unsupported operator", 0);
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

/* Expansion errors are reported here; the caller only sees the failure. */
static int expand(const struct sh_word *word, struct expansion *expansion)
{
    const char *cursor = word->text;
    struct sh_syntax_error ignored;

    if (walk_word(&cursor, expansion, &ignored) == 0 && append(expansion, "", 1, 0) == 0)
        return 0;
    if (!expansion->reported)
        (void)fprintf(stderr, "slopsh: word expansion: %s\n", strerror(errno));
    return -1;
}

char *sh_expand(const struct sh_word *word, struct sh_state *shell, struct sh_space *space)
{
    char *start = space->next;
    struct expansion expansion = {.shell = shell, .space = space};

    return expand(word, &expansion) == 0 ? start : NULL;
}

int sh_expand_fields(const struct sh_word *word, struct sh_state *shell,
                     struct sh_space *space, char **argv, size_t *argc, size_t capacity)
{
    char *start = space->next;
    struct expansion expansion = {
        .shell = shell,
        .space = space,
        .pattern = pattern_buffer,
        .pattern_remaining = sizeof pattern_buffer - 1,
        .fields = 1
    };

    if (expand(word, &expansion) < 0)
        return -1;
    /* A word that is nothing but "$@" gives no field when there are no parameters.
     * Count parameters, not text: an empty first parameter also starts with '\0'. */
    if (expansion.saw_list && !expansion.other && !expansion.listed) {
        space->remaining += (size_t)(space->next - start);
        space->next = start;
        return 0;
    }
    /* Several fields from "$@": each is one argument; they are not globbed. */
    if (expansion.breaks > 0) {
        char *field = start;
        for (size_t i = 0; i <= expansion.breaks; i++) {
            if (*argc == capacity) {
                (void)fputs("slopsh: word expansion: too many arguments\n", stderr);
                return -1;
            }
            argv[(*argc)++] = field;
            field += strlen(field) + 1;
        }
        return 0;
    }
    if (expansion.glob && !sh_option(SH_OPT_NOGLOB)) {
        struct sh_space saved = *space;
        *expansion.pattern = '\0';
        *space = (struct sh_space){start, saved.remaining + (size_t)(saved.next - start)};
        int matches = sh_glob(pattern_buffer, space, argv, argc, capacity);
        if (matches != 0)
            return matches < 0 ? -1 : 0;
        *space = saved;                /* no match: the word stays as written */
    }
    if (*argc == capacity) {
        (void)fputs("slopsh: word expansion: too many arguments\n", stderr);
        return -1;
    }
    argv[(*argc)++] = start;
    return 0;
}

/* Case patterns: unquoted pattern characters act, everything else is literal. */
char *sh_expand_pattern(const struct sh_word *word, struct sh_state *shell,
                        struct sh_space *space)
{
    char *mark = space->next;
    struct expansion expansion = {
        .shell = shell,
        .space = space,
        .pattern = pattern_buffer,
        .pattern_remaining = sizeof pattern_buffer - 1
    };

    if (expand(word, &expansion) < 0)
        return NULL;
    size_t length = strlen(pattern_buffer) + 1;  /* expand() ended it with NUL */
    /* Reuse the space taken by the plain expansion for the pattern. */
    space->remaining += (size_t)(space->next - mark);
    space->next = mark;
    if (length > space->remaining) {
        (void)fprintf(stderr, "slopsh: word expansion: %s\n", strerror(E2BIG));
        return NULL;
    }
    memcpy(mark, pattern_buffer, length);
    space->next += length;
    space->remaining -= length;
    return mark;
}

/*
 * A here-document body with an unquoted delimiter: `$` expansions and
 * command substitution apply, and a backslash escapes only `$`, backquote,
 * backslash and newline. Quotes are ordinary characters. With `<<-`, leading
 * tabs are removed from each line.
 */
static int walk_heredoc(const char *text, size_t length, int literal, int strip_tabs,
                        struct expansion *expansion, struct sh_syntax_error *error)
{
    const char *end = text + length;
    const char *cursor = text;
    int line_start = 1;

    while (cursor < end) {
        const char *literal_byte = cursor++;
        char c = *literal_byte;

        if (line_start && strip_tabs && c == '\t')
            continue;
        line_start = c == '\n';
        if (!literal && c == '`')
            return sh_syntax_fail(error, literal_byte,
                                  "backquote substitution is not supported; use $(...)", 0);
        if (!literal && c == '$') {
            cursor = literal_byte;
            if (parameter(&cursor, expansion, error, 1) < 0)
                return -1;
            if (cursor > end)
                return sh_syntax_fail(error, literal_byte,
                                      "expansion runs past the end of the here-document", 0);
            continue;
        }
        if (!literal && c == '\\' && cursor < end) {
            if (*cursor == '\n') {
                cursor++;
                line_start = 1;
                continue;
            }
            if (strchr("$`\\", *cursor) != NULL)
                literal_byte = cursor++;
        }
        if (append(expansion, literal_byte, 1, 0) < 0)
            return -1;
    }
    return 0;
}

const char *sh_check_heredoc(const struct sh_word *body, const char **where)
{
    struct sh_syntax_error error = {0};
    if (walk_heredoc(body->text, body->length, 0, 0, NULL, &error) == 0)
        return NULL;
    *where = error.where;
    return error.message;
}

char *sh_expand_heredoc(const struct sh_redirect *redirect, struct sh_state *shell,
                        struct sh_space *space, size_t *length)
{
    char *start = space->next;
    struct expansion expansion = {.shell = shell, .space = space};
    struct sh_syntax_error error = {0};

    if (walk_heredoc(redirect->body, redirect->body_length, redirect->body_literal,
                     redirect->strip_tabs, &expansion, &error) < 0) {
        if (error.message != NULL)
            (void)fprintf(stderr, "slopsh: here-document: %s\n", error.message);
        else if (!expansion.reported)
            (void)fprintf(stderr, "slopsh: here-document: %s\n", strerror(errno));
        return NULL;
    }
    *length = (size_t)(space->next - start);
    return start;
}
