#include "shell.h"

#include <stdlib.h>
#include <string.h>

/*
 * Grammar of one complete command (it may span physical lines):
 *
 *   list     := linebreak [and_or (separator and_or)* [';']] linebreak
 *   and_or   := pipeline (('&&' | '||') linebreak pipeline)*
 *   pipeline := command ('|' linebreak command)*
 *   separator:= ';' | newline
 *
 * A command substitution body is a list ending at its closing ')'.
 */

static int reserved(const struct sh_word *word)
{
    static const char *const keywords[] = {
        "!", "{", "}", "if", "then", "elif", "else", "fi", "for", "while",
        "until", "do", "done", "case", "esac", "in", "function", "select",
        "let", "const", "fn", "try", "catch"
    };

    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (strlen(keywords[i]) == word->length &&
            memcmp(word->text, keywords[i], word->length) == 0)
            return 1;
    }
    return 0;
}

int sh_syntax_fail(struct sh_syntax_error *error, const char *where,
                   const char *message, int incomplete)
{
    error->message = message;
    error->where = where;
    error->incomplete = incomplete;
    return -1;
}

static const char *fail(struct sh_syntax_error *error, const char *where,
                        const char *message, int incomplete)
{
    (void)sh_syntax_fail(error, where, message, incomplete);
    return NULL;
}

int sh_fd_number(const char *text, size_t length)
{
    int number = 0;

    if (length == 0)
        return -1;
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        number = number * 10 + (text[i] - '0');
        if (number > SH_FD_MAX)
            return -1;
    }
    return number;
}

/* Blanks, plus backslash-newline line continuations. */
static const char *skip_blanks(const char *cursor)
{
    for (;;) {
        if (*cursor == ' ' || *cursor == '\t')
            cursor++;
        else if (cursor[0] == '\\' && cursor[1] == '\n')
            cursor += 2;
        else
            return cursor;
    }
}

/* A comment runs to the end of the physical line, leaving the newline. */
static const char *skip_comment(const char *cursor)
{
    if (*cursor == '#') {
        while (*cursor != '\0' && *cursor != '\n')
            cursor++;
    }
    return cursor;
}

static const char *skip_gap(const char *cursor)
{
    return skip_comment(skip_blanks(cursor));
}

static const char *skip_linebreaks(const char *cursor)
{
    for (;;) {
        cursor = skip_gap(cursor);
        if (*cursor != '\n')
            return cursor;
        cursor++;
    }
}

static int command_end(char c)
{
    return c == '\0' || strchr(";|&\n)", c) != NULL;
}

static const char *scan_redirect(const char *cursor, struct sh_redirect *redirect,
                                 struct sh_syntax_error *error)
{
    const char *start = cursor;
    const char *digits = cursor;
    while (*cursor >= '0' && *cursor <= '9')
        cursor++;
    if (*cursor != '<' && *cursor != '>')
        return digits;

    char op = *cursor++;
    int fd = cursor - 1 == digits ? (op == '<' ? 0 : 1)
                                 : sh_fd_number(digits, (size_t)(cursor - 1 - digits));
    if (fd < 0)
        return fail(error, start, "file descriptor outside 0..9", 0);

    redirect->fd = fd;
    redirect->op = op == '<' ? SH_READ : SH_WRITE;
    if (*cursor == '&') {
        redirect->op = op == '<' ? SH_DUP_IN : SH_DUP_OUT;
        cursor++;
    } else if (op == '>' && *cursor == '>') {
        redirect->op = SH_APPEND;
        cursor++;
    }
    cursor = skip_blanks(cursor);
    if (command_end(*cursor) || strchr("#<>(", *cursor) != NULL)
        return fail(error, start, "expected redirection operand", 0);
    if (sh_scan_word(&cursor, &redirect->operand, error) < 0)
        return NULL;
    return cursor;
}

static const char *parse_command(const char *cursor, struct sh_list *list,
                                 struct sh_syntax_error *error)
{
    struct sh_command command = {
        .first_word = list->word_count,
        .first_redirect = list->redirect_count,
        .assignments_only = 1
    };

    while (!command_end(*cursor)) {
        if (list->word_count + list->redirect_count == SH_WORDS_MAX)
            return fail(error, cursor, "too many words and redirections", 0);
        struct sh_redirect redirect;
        const char *next = scan_redirect(cursor, &redirect, error);
        if (next == NULL)
            return NULL;
        if (next != cursor) {
            list->redirects[list->redirect_count++] = redirect;
            command.redirect_count++;
            cursor = skip_gap(next);
            continue;
        }

        struct sh_word *word = &list->words[list->word_count];
        if (sh_scan_word(&cursor, word, error) < 0)
            return NULL;
        if (command.word_count == 0) {
            if (reserved(word))
                return fail(error, word->text, "reserved word is not supported", 0);
            command.assignments_only = word->name_length != 0;
        } else if (command.assignments_only && word->name_length == 0) {
            return fail(error, word->text,
                        "assignment before a command is not supported", 0);
        }
        list->word_count++;
        command.word_count++;
        cursor = skip_gap(cursor);
    }
    if (command.word_count == 0 && command.redirect_count == 0)
        return fail(error, cursor, "expected command", 0);
    list->commands[list->command_count++] = command;
    return cursor;
}

static const char *parse_pipeline(const char *cursor, struct sh_list *list,
                                  enum sh_connector connector,
                                  struct sh_syntax_error *error)
{
    size_t first = list->command_count;

    for (;;) {
        cursor = parse_command(cursor, list, error);
        if (cursor == NULL)
            return NULL;
        if (cursor[0] != '|' || cursor[1] == '|')
            break;
        if (cursor[1] == '>' || cursor[1] == '&')
            return fail(error, cursor, "unsupported pipeline operator", 0);
        cursor = skip_linebreaks(cursor + 1);
        if (*cursor == '\0')
            return fail(error, cursor, "expected command after '|'", 1);
    }
    /* Each command holds a word or redirection, so the arrays cannot overflow. */
    list->pipelines[list->pipeline_count++] = (struct sh_pipeline){
        .first_command = first,
        .command_count = list->command_count - first,
        .connector = connector
    };
    return cursor;
}

/* Returns the end of the list: its NUL, or its ')' when nested. */
static const char *parse_list(const char *cursor, struct sh_list *list, int nested,
                              struct sh_syntax_error *error)
{
    enum sh_connector connector = SH_THEN;
    const char *start = cursor;

    list->word_count = 0;
    list->redirect_count = 0;
    list->command_count = 0;
    list->pipeline_count = 0;
    cursor = skip_linebreaks(cursor);
    for (;;) {
        if (connector == SH_THEN && *cursor == '\0') {
            if (nested)
                return fail(error, start - 2, "unclosed command substitution", 1);
            return cursor;
        }
        if (connector == SH_THEN && *cursor == ')') {
            if (nested)
                return cursor;
            return fail(error, cursor, "unexpected ')'", 0);
        }
        cursor = parse_pipeline(cursor, list, connector, error);
        if (cursor == NULL)
            return NULL;

        if ((cursor[0] == '&' && cursor[1] == '&') || (cursor[0] == '|' && cursor[1] == '|')) {
            connector = cursor[0] == '&' ? SH_AND : SH_OR;
            cursor = skip_linebreaks(cursor + 2);
            if (*cursor == '\0')
                return fail(error, cursor, connector == SH_AND
                            ? "expected command after '&&'"
                            : "expected command after '||'", 1);
            continue;
        }
        connector = SH_THEN;
        if (*cursor == ';') {
            cursor = skip_gap(cursor + 1);
            if (*cursor == ';')
                return fail(error, cursor, "expected command", 0);
            cursor = skip_linebreaks(cursor);
        } else if (*cursor == '\n') {
            cursor = skip_linebreaks(cursor);
        } else if (*cursor == '&') {
            return fail(error, cursor, "background jobs are not supported", 0);
        } else if (*cursor != '\0' && *cursor != ')') {
            return fail(error, cursor, "unsupported operator", 0);
        }
    }
}

int sh_parse(const char *text, struct sh_list *list, struct sh_syntax_error *error)
{
    return parse_list(text, list, 0, error) == NULL ? -1 : 0;
}

int sh_parse_substitution(const char *inner, struct sh_list *list,
                          struct sh_syntax_error *error)
{
    return parse_list(inner, list, 1, error) == NULL ? -1 : 0;
}

/* Validates the body after `$(` and moves the cursor past its `)`. */
int sh_skip_substitution(const char **cursor, struct sh_syntax_error *error)
{
    static int depth;

    if (depth == SH_NESTING_MAX)
        return sh_syntax_fail(error, *cursor, "command substitution nested too deeply", 0);
    struct sh_list *list = malloc(sizeof *list);
    if (list == NULL)
        return sh_syntax_fail(error, *cursor, "out of memory", 0);
    depth++;
    const char *end = parse_list(*cursor, list, 1, error);
    depth--;
    free(list);
    if (end == NULL)
        return -1;
    *cursor = end + 1;
    return 0;
}
