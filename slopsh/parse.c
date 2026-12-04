#include "parser.h"

#include <stdlib.h>
#include <string.h>

/*
 * Grammar of one complete command (it may span physical lines):
 *
 *   list     := linebreak [and_or (separator and_or)* [';']] linebreak
 *   and_or   := pipeline (('&&' | '||') linebreak pipeline)*
 *   pipeline := ['!'] command ('|' linebreak command)*
 *   command  := simple | compound redirect* | NAME '(' ')' linebreak compound
 *   separator:= ';' | newline
 *
 * A list ends at NUL, ')', ';;' or a reserved word that closes a compound
 * command; the caller decides which of those it accepts. Here-document bodies
 * are read at the newline that follows their command.
 */

static const char *const terminators[] = {
    "then", "elif", "else", "fi", "do", "done", "esac", "}"
};

static const char *const unsupported_words[] = {
    "in", "function", "select", "let", "const", "fn", "try", "catch"
};

int sh_syntax_fail(struct sh_syntax_error *error, const char *where,
                   const char *message, int incomplete)
{
    error->message = message;
    error->where = where;
    error->incomplete = incomplete;
    return -1;
}

const char *sh_p_fail(struct sh_parser *parser, const char *where, const char *message,
                      int incomplete)
{
    (void)sh_syntax_fail(parser->error, where, message, incomplete);
    return NULL;
}

void *sh_p_alloc(struct sh_parser *parser, size_t size, const char *where)
{
    void *memory = sh_arena_alloc(parser->arena, size);
    if (memory == NULL)
        (void)sh_p_fail(parser, where, "out of memory", 0);
    return memory;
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

/* Blanks and a comment, which runs to the end of the physical line. */
const char *sh_p_gap(const char *cursor)
{
    cursor = skip_blanks(cursor);
    if (*cursor == '#') {
        while (*cursor != '\0' && *cursor != '\n')
            cursor++;
    }
    return cursor;
}

/* Returns the end of `keyword` if it stands as an unquoted word at cursor. */
const char *sh_p_keyword(const char *cursor, const char *keyword)
{
    size_t length = strlen(keyword);
    if (strncmp(cursor, keyword, length) != 0 || !sh_word_end(cursor[length]))
        return NULL;
    return cursor + length;
}

static const char *any_keyword(const char *cursor, const char *const *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (sh_p_keyword(cursor, words[i]) != NULL)
            return words[i];
    }
    return NULL;
}

int sh_p_command_end(char c)
{
    return c == '\0' || strchr(";|&\n)", c) != NULL;
}

int sh_p_list_end(const char *cursor)
{
    return *cursor == '\0' || *cursor == ')' || (cursor[0] == ';' && cursor[1] == ';') ||
        any_keyword(cursor, terminators, sizeof terminators / sizeof terminators[0]) != NULL;
}

static int read_heredoc(struct sh_parser *parser, const char **cursor,
                        const struct sh_pending_heredoc *pending)
{
    struct sh_redirect *redirect = pending->redirect;
    const char *start = *cursor;
    const char *line = start;

    for (;;) {
        const char *compare = line;
        if (redirect->strip_tabs) {
            while (*compare == '\t')
                compare++;
        }
        const char *end = strchr(line, '\n');
        if (end == NULL)
            end = line + strlen(line);
        if ((size_t)(end - compare) == pending->delimiter_length &&
            memcmp(compare, pending->delimiter, pending->delimiter_length) == 0) {
            redirect->body = start;
            redirect->body_length = (size_t)(line - start);
            *cursor = *end == '\n' ? end + 1 : end;
            break;
        }
        if (*end == '\0') {
            (void)sh_p_fail(parser, redirect->operand.text, "unterminated here-document", 1);
            return -1;
        }
        line = end + 1;
    }
    if (redirect->body_literal)
        return 0;
    /* Expansions in the body are checked now, like those in words. */
    struct sh_word body = {redirect->body, redirect->body_length, 0};
    const char *where = NULL;
    const char *message = sh_check_heredoc(&body, &where);
    if (message != NULL) {
        (void)sh_p_fail(parser, where, message, 0);
        return -1;
    }
    return 0;
}

/* Consumes the newline at cursor and the bodies of pending here-documents. */
static const char *newline(struct sh_parser *parser, const char *cursor)
{
    cursor++;
    for (size_t i = 0; i < parser->pending_count; i++) {
        if (read_heredoc(parser, &cursor, &parser->pending[i]) < 0)
            return NULL;
    }
    parser->pending_count = 0;
    return cursor;
}

const char *sh_p_linebreaks(struct sh_parser *parser, const char *cursor)
{
    for (;;) {
        cursor = sh_p_gap(cursor);
        if (*cursor != '\n')
            return cursor;
        cursor = newline(parser, cursor);
        if (cursor == NULL)
            return NULL;
    }
}

/* The delimiter is the operand word after quote removal, without expansion. */
static int queue_heredoc(struct sh_parser *parser, struct sh_redirect *redirect)
{
    const struct sh_word *word = &redirect->operand;
    char *delimiter = sh_p_alloc(parser, word->length + 1, word->text);
    size_t length = 0;
    char quote = '\0';

    if (delimiter == NULL)
        return -1;
    if (parser->pending_count == SH_WORDS_MAX) {
        (void)sh_p_fail(parser, word->text, "too many here-documents", 0);
        return -1;
    }
    for (size_t i = 0; i < word->length; i++) {
        char c = word->text[i];
        if (c == quote) {
            quote = '\0';
            continue;
        }
        if (quote == '\0' && (c == '\'' || c == '"')) {
            quote = c;
            redirect->body_literal = 1;
            continue;
        }
        if (quote != '\'' && c == '\\' && i + 1 < word->length) {
            redirect->body_literal = 1;
            c = word->text[++i];
        }
        delimiter[length++] = c;
    }
    parser->pending[parser->pending_count++] = (struct sh_pending_heredoc){
        redirect, delimiter, length
    };
    return 0;
}

static const char *scan_redirect(struct sh_parser *parser, const char *cursor,
                                 struct sh_redirect *redirect)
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
        return sh_p_fail(parser, start, "file descriptor outside 0..9", 0);

    *redirect = (struct sh_redirect){.fd = fd, .op = op == '<' ? SH_READ : SH_WRITE};
    if (*cursor == '&') {
        redirect->op = op == '<' ? SH_DUP_IN : SH_DUP_OUT;
        cursor++;
    } else if (op == '>' && *cursor == '>') {
        redirect->op = SH_APPEND;
        cursor++;
    } else if (op == '>' && *cursor == '|') {
        redirect->op = SH_CLOBBER;     /* `>|`: overwrite even with `set -C` */
        cursor++;
    } else if (op == '<' && *cursor == '<') {
        redirect->op = SH_HEREDOC;
        cursor++;
        if (*cursor == '-') {
            redirect->strip_tabs = 1;
            cursor++;
        }
    }
    cursor = skip_blanks(cursor);
    if (sh_p_command_end(*cursor) || strchr("#<>(", *cursor) != NULL)
        return sh_p_fail(parser, start, "expected redirection operand", 0);
    if (sh_scan_word(&cursor, &redirect->operand, parser->error) < 0)
        return NULL;
    return cursor;
}

/* Copies redirections into the arena and queues their here-documents. */
static int store_redirects(struct sh_parser *parser, const struct sh_redirect *scanned,
                           size_t count, struct sh_redirect **stored, const char *where)
{
    *stored = NULL;
    if (count == 0)
        return 0;
    *stored = sh_p_alloc(parser, count * sizeof **stored, where);
    if (*stored == NULL)
        return -1;
    memcpy(*stored, scanned, count * sizeof **stored);
    for (size_t i = 0; i < count; i++) {
        if ((*stored)[i].op == SH_HEREDOC && queue_heredoc(parser, &(*stored)[i]) < 0)
            return -1;
    }
    return 0;
}

/* Redirections after a compound command. */
/* Scratch arrays live on the heap: parsing recurses through command
 * substitutions and compound commands, and the stack must stay small. */
void *sh_p_scratch(struct sh_parser *parser, size_t size, const char *where)
{
    void *memory = malloc(size);
    if (memory == NULL)
        (void)sh_p_fail(parser, where, "out of memory", 0);
    return memory;
}

static const char *scan_redirects(struct sh_parser *parser, const char *cursor,
                                  struct sh_redirect *scanned, size_t *count)
{
    *count = 0;
    for (;;) {
        cursor = sh_p_gap(cursor);
        if (*count == SH_WORDS_MAX)
            return sh_p_fail(parser, cursor, "too many words and redirections", 0);
        const char *next = scan_redirect(parser, cursor, &scanned[*count]);
        if (next == NULL || next == cursor)
            return next;
        (*count)++;
        cursor = next;
    }
}

const char *sh_p_redirects(struct sh_parser *parser, const char *cursor,
                           struct sh_redirect **redirects, size_t *count)
{
    struct sh_redirect *scanned = sh_p_scratch(parser, SH_WORDS_MAX * sizeof *scanned,
                                               cursor);
    const char *start = cursor;

    if (scanned == NULL)
        return NULL;
    cursor = scan_redirects(parser, cursor, scanned, count);
    if (cursor != NULL && store_redirects(parser, scanned, *count, redirects, start) < 0)
        cursor = NULL;
    free(scanned);
    if (cursor != NULL && !sh_p_command_end(*cursor) && !sh_p_list_end(cursor))
        return sh_p_fail(parser, cursor, "expected a separator after a compound command", 0);
    return cursor;
}

struct simple_scratch {
    struct sh_word words[SH_WORDS_MAX];
    struct sh_redirect redirects[SH_WORDS_MAX];
};

static const char *scan_simple(struct sh_parser *parser, const char *cursor,
                               struct sh_command *command, struct sh_word *words,
                               struct sh_redirect *redirects)
{
    const char *start = cursor;

    command->kind = SH_SIMPLE;
    int naming = 1;                    /* still in the leading NAME=VALUE words */
    while (!sh_p_command_end(*cursor)) {
        if (command->word_count + command->redirect_count == SH_WORDS_MAX)
            return sh_p_fail(parser, cursor, "too many words and redirections", 0);
        const char *next = scan_redirect(parser, cursor, &redirects[command->redirect_count]);
        if (next == NULL)
            return NULL;
        if (next != cursor) {
            command->redirect_count++;
            cursor = sh_p_gap(next);
            continue;
        }

        struct sh_word *word = &words[command->word_count];
        if (sh_scan_word(&cursor, word, parser->error) < 0)
            return NULL;
        /* After the command name, NAME=VALUE is an ordinary argument. */
        if (naming && word->name_length != 0)
            command->assignment_count++;
        else
            naming = 0;
        command->word_count++;
        cursor = sh_p_gap(cursor);
    }
    if (command->word_count == 0 && command->redirect_count == 0)
        return sh_p_fail(parser, cursor, "expected command", *cursor == '\0');
    if (command->word_count != 0) {
        command->words = sh_p_alloc(parser, command->word_count * sizeof *words, start);
        if (command->words == NULL)
            return NULL;
        memcpy(command->words, words, command->word_count * sizeof *words);
    }
    if (store_redirects(parser, redirects, command->redirect_count,
                        &command->redirects, start) < 0)
        return NULL;
    return cursor;
}

static const char *parse_simple(struct sh_parser *parser, const char *cursor,
                                struct sh_command *command)
{
    struct simple_scratch *scratch = sh_p_scratch(parser, sizeof *scratch, cursor);
    if (scratch == NULL)
        return NULL;
    cursor = scan_simple(parser, cursor, command, scratch->words, scratch->redirects);
    free(scratch);
    return cursor;
}

static int plain_name(const struct sh_word *word)
{
    if (!sh_name_start(word->text[0]))
        return 0;
    for (size_t i = 1; i < word->length; i++) {
        if (!sh_name_char(word->text[i]))
            return 0;
    }
    return 1;
}

static const char *parse_command(struct sh_parser *parser, const char *cursor,
                                 struct sh_command **out)
{
    const char *next = sh_p_compound(parser, cursor, out);
    if (next == NULL || *out != NULL)
        return next;

    const char *word = any_keyword(cursor, terminators,
                                   sizeof terminators / sizeof terminators[0]);
    if (word != NULL || sh_p_keyword(cursor, "!") != NULL ||
        any_keyword(cursor, unsupported_words,
                    sizeof unsupported_words / sizeof unsupported_words[0]) != NULL)
        return sh_p_fail(parser, cursor, word != NULL ? "unexpected reserved word"
                                                     : "reserved word is not supported", 0);

    /* NAME() starts a function definition. */
    if (!sh_word_end(*cursor)) {
        const char *after = cursor;
        struct sh_word name;
        struct sh_syntax_error ignored;
        if (sh_scan_word(&after, &name, &ignored) == 0 && plain_name(&name) &&
            *sh_p_gap(after) == '(')
            return sh_p_function(parser, sh_p_gap(after), &name, out);
    }

    struct sh_command *command = sh_p_alloc(parser, sizeof *command, cursor);
    if (command == NULL)
        return NULL;
    command->text = cursor;
    *out = command;
    return parse_simple(parser, cursor, command);
}

static const char *parse_pipeline(struct sh_parser *parser, const char *cursor,
                                  enum sh_connector connector, struct sh_pipeline **out)
{
    struct sh_pipeline *pipeline = sh_p_alloc(parser, sizeof *pipeline, cursor);
    struct sh_command **tail;

    if (pipeline == NULL)
        return NULL;
    pipeline->connector = connector;
    pipeline->text = cursor;
    const char *bang = sh_p_keyword(cursor, "!");
    if (bang != NULL) {
        pipeline->negated = 1;
        cursor = sh_p_gap(bang);
    }
    tail = &pipeline->first;
    for (;;) {
        cursor = parse_command(parser, cursor, tail);
        if (cursor == NULL)
            return NULL;
        pipeline->command_count++;
        tail = &(*tail)->next;
        pipeline->text_end = cursor;
        cursor = sh_p_gap(cursor);
        if (cursor[0] != '|' || cursor[1] == '|')
            break;
        if (cursor[1] == '>' || cursor[1] == '&')
            return sh_p_fail(parser, cursor, "unsupported pipeline operator", 0);
        if (pipeline->command_count == SH_WORDS_MAX)
            return sh_p_fail(parser, cursor, "too many pipeline stages", 0);
        cursor = sh_p_linebreaks(parser, cursor + 1);
        if (cursor == NULL)
            return NULL;
        if (*cursor == '\0')
            return sh_p_fail(parser, cursor, "expected command after '|'", 1);
    }
    *out = pipeline;
    return cursor;
}

const char *sh_p_list(struct sh_parser *parser, const char *cursor,
                      struct sh_pipeline **list)
{
    enum sh_connector connector = SH_THEN;
    struct sh_pipeline **tail = list;

    *list = NULL;
    cursor = sh_p_linebreaks(parser, cursor);
    for (;;) {
        if (cursor == NULL)
            return NULL;
        if (connector == SH_THEN && sh_p_list_end(cursor))
            return cursor;
        cursor = parse_pipeline(parser, cursor, connector, tail);
        if (cursor == NULL)
            return NULL;
        struct sh_pipeline *last = *tail;
        tail = &(*tail)->next;

        if ((cursor[0] == '&' && cursor[1] == '&') || (cursor[0] == '|' && cursor[1] == '|')) {
            connector = cursor[0] == '&' ? SH_AND : SH_OR;
            cursor = sh_p_linebreaks(parser, cursor + 2);
            if (cursor != NULL && *cursor == '\0')
                return sh_p_fail(parser, cursor, connector == SH_AND
                                 ? "expected command after '&&'"
                                 : "expected command after '||'", 1);
            continue;
        }
        connector = SH_THEN;
        /* `&` ends an and-or list like `;` and runs the whole list in the background. */
        if (cursor[0] == '&')
            last->background = 1;
        if ((cursor[0] == ';' && cursor[1] != ';') || cursor[0] == '&') {
            cursor = sh_p_gap(cursor + 1);
            if (cursor[0] == ';' && cursor[1] != ';')
                return sh_p_fail(parser, cursor, "expected command", 0);
            cursor = sh_p_linebreaks(parser, cursor);
        } else if (*cursor == '\n') {
            cursor = sh_p_linebreaks(parser, cursor);
        } else if (!sh_p_list_end(cursor)) {
            return sh_p_fail(parser, cursor, "unsupported operator", 0);
        }
    }
}

static int parse_top(const char *text, struct sh_arena *arena, struct sh_pipeline **list,
                     struct sh_syntax_error *error, int nested, const char **end)
{
    static struct sh_parser parsers[SH_NESTING_MAX + 1];
    static size_t depth;

    if (depth > SH_NESTING_MAX)
        return sh_syntax_fail(error, text, "command substitution nested too deeply", 0);
    struct sh_parser *parser = &parsers[depth++];
    *parser = (struct sh_parser){.arena = arena, .error = error};
    const char *cursor = sh_p_list(parser, text, list);
    depth--;
    if (cursor == NULL)
        return -1;
    if (*cursor == '\0' && parser->pending_count != 0)
        return sh_syntax_fail(error, parser->pending[0].redirect->operand.text,
                              "unterminated here-document", 1);
    if (nested) {
        if (*cursor == '\0')
            return sh_syntax_fail(error, text - 2, "unclosed command substitution", 1);
        if (*cursor == ')' && parser->pending_count != 0)
            return sh_syntax_fail(error, parser->pending[0].redirect->operand.text,
                                  "a here-document in $(...) must have its body "
                                  "before the closing ')'", 0);
        if (*cursor == ')') {
            *end = cursor;
            return 0;
        }
    } else if (*cursor == '\0') {
        return 0;
    }
    if (*cursor == ')')
        return sh_syntax_fail(error, cursor, "unexpected ')'", 0);
    if (*cursor == ';')
        return sh_syntax_fail(error, cursor, "unexpected ';;'", 0);
    return sh_syntax_fail(error, cursor, "unexpected reserved word", 0);
}

int sh_parse(const char *text, struct sh_arena *arena, struct sh_pipeline **list,
             struct sh_syntax_error *error)
{
    return parse_top(text, arena, list, error, 0, NULL);
}

int sh_parse_substitution(const char *inner, struct sh_arena *arena,
                          struct sh_pipeline **list, struct sh_syntax_error *error)
{
    const char *end;
    return parse_top(inner, arena, list, error, 1, &end);
}

/* Validates the body after `$(` and moves the cursor past its `)`. */
int sh_skip_substitution(const char **cursor, struct sh_syntax_error *error)
{
    struct sh_arena arena = {NULL};
    struct sh_pipeline *list;
    const char *end;

    int result = parse_top(*cursor, &arena, &list, error, 1, &end);
    sh_arena_free(&arena);
    if (result < 0)
        return -1;
    *cursor = end + 1;
    return 0;
}
