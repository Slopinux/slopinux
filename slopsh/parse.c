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

int sh_parse(const char *line, struct sh_list *list, struct sh_syntax_error *error)
{
    const char *cursor = line;

    list->word_count = 0;
    list->command_count = 0;
    for (;;) {
        while (*cursor == ' ' || *cursor == '\t')
            cursor++;
        if (*cursor == '\0' || *cursor == '#')
            return 0;

        struct sh_command command = {
            .first_word = list->word_count,
            .assignments_only = 1
        };
        do {
            if (list->word_count == SH_WORDS_MAX)
                return syntax_error(error, "too many words", line, cursor);
            struct sh_word *word = &list->words[list->word_count];
            const char *message;
            if (sh_scan_word(&cursor, word, &message) < 0)
                return syntax_error(error, message, line, cursor);
            if (command.word_count == 0) {
                if (reserved(word))
                    return syntax_error(error, "reserved word is not supported",
                                        line, word->text);
                command.assignments_only = word->name_length != 0;
            } else if (command.assignments_only && word->name_length == 0) {
                return syntax_error(error, "assignment before a command is not supported",
                                    line, word->text);
            }
            list->word_count++;
            command.word_count++;
            while (*cursor == ' ' || *cursor == '\t')
                cursor++;
        } while (*cursor != '\0' && *cursor != ';' && *cursor != '#');

        list->commands[list->command_count++] = command;
        if (*cursor != ';')
            return 0;
        cursor++;
    }
}
