#include "shell.h"

#include <string.h>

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

static int syntax_error(struct sh_syntax_error *error, const char *message,
                        const char *line, const char *cursor)
{
    error->message = message;
    error->column = (size_t)(cursor - line) + 1;
    return -1;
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

static const char *skip_spaces(const char *cursor)
{
    while (*cursor == ' ' || *cursor == '\t')
        cursor++;
    return cursor;
}

static int redirect_start(char c)
{
    return c == '<' || c == '>';
}

static int line_end(char c)
{
    return c == '\0' || c == '#';
}

static const char *scan_redirect(const char *cursor, struct sh_redirect *redirect,
                                 const char **error)
{
    const char *digits = cursor;
    while (*cursor >= '0' && *cursor <= '9')
        cursor++;
    if (!redirect_start(*cursor))
        return digits;

    char op = *cursor++;
    int fd = cursor - 1 == digits ? (op == '<' ? 0 : 1)
                                 : sh_fd_number(digits, (size_t)(cursor - 1 - digits));
    if (fd < 0) {
        *error = "file descriptor outside 0..9";
        return NULL;
    }

    redirect->fd = fd;
    redirect->op = op == '<' ? SH_READ : SH_WRITE;
    if (*cursor == '&') {
        redirect->op = op == '<' ? SH_DUP_IN : SH_DUP_OUT;
        cursor++;
    } else if (op == '>' && *cursor == '>') {
        redirect->op = SH_APPEND;
        cursor++;
    }
    cursor = skip_spaces(cursor);
    if (line_end(*cursor) || strchr(";|&<>()", *cursor) != NULL) {
        *error = "expected redirection operand";
        return NULL;
    }
    if (sh_scan_word(&cursor, &redirect->operand, error) < 0)
        return NULL;
    return cursor;
}

static const char *parse_command(const char *line, const char *cursor, struct sh_list *list,
                                 struct sh_syntax_error *error)
{
    struct sh_command command = {
        .first_word = list->word_count,
        .first_redirect = list->redirect_count,
        .assignments_only = 1
    };

    while (!line_end(*cursor) && *cursor != ';' && *cursor != '|') {
        if (list->word_count + list->redirect_count == SH_WORDS_MAX) {
            syntax_error(error, "too many words and redirections", line, cursor);
            return NULL;
        }
        struct sh_redirect redirect;
        const char *message;
        const char *next = scan_redirect(cursor, &redirect, &message);
        if (next == NULL) {
            syntax_error(error, message, line, cursor);
            return NULL;
        }
        if (next != cursor) {
            list->redirects[list->redirect_count++] = redirect;
            command.redirect_count++;
            cursor = skip_spaces(next);
            continue;
        }

        struct sh_word *word = &list->words[list->word_count];
        if (sh_scan_word(&cursor, word, &message) < 0) {
            syntax_error(error, message, line, cursor);
            return NULL;
        }
        if (command.word_count == 0) {
            if (reserved(word)) {
                syntax_error(error, "reserved word is not supported", line, word->text);
                return NULL;
            }
            command.assignments_only = word->name_length != 0;
        } else if (command.assignments_only && word->name_length == 0) {
            syntax_error(error, "assignment before a command is not supported",
                         line, word->text);
            return NULL;
        }
        list->word_count++;
        command.word_count++;
        cursor = skip_spaces(cursor);
    }
    if (command.word_count == 0 && command.redirect_count == 0) {
        syntax_error(error, "expected command", line, cursor);
        return NULL;
    }
    list->commands[list->command_count++] = command;
    return cursor;
}

int sh_parse(const char *line, struct sh_list *list, struct sh_syntax_error *error)
{
    const char *cursor = skip_spaces(line);

    list->word_count = 0;
    list->redirect_count = 0;
    list->command_count = 0;
    list->pipeline_count = 0;
    while (!line_end(*cursor)) {
        size_t first = list->command_count;
        for (;;) {
            cursor = parse_command(line, cursor, list, error);
            if (cursor == NULL)
                return -1;
            if (*cursor != '|')
                break;
            if (cursor[1] == '>' || cursor[1] == '&' || cursor[1] == '|')
                return syntax_error(error, "unsupported pipeline or list operator", line, cursor);
            cursor = skip_spaces(cursor + 1);
        }
        list->pipelines[list->pipeline_count++] = (struct sh_pipeline){
            .first_command = first,
            .command_count = list->command_count - first
        };
        if (*cursor != ';')
            break;
        cursor = skip_spaces(cursor + 1);
    }
    return 0;
}
