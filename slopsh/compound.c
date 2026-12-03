#include "parser.h"

#include <stdlib.h>
#include <string.h>

/*
 * Compound commands (POSIX XCU 2.9.4) and function definitions (2.9.5):
 *
 *   { list }   ( list )   if list then list [elif list then list]... [else list] fi
 *   while list do list done   until list do list done
 *   for NAME [in word...] do list done
 *   case word in [(]pattern[|pattern]...) list ;; ... esac
 *   NAME ( ) compound-command
 */

static unsigned depth;

static const char *expected(const char *keyword)
{
    static const struct {
        const char *keyword;
        const char *message;
    } messages[] = {
        {"}", "expected '}'"}, {")", "expected ')'"}, {"then", "expected 'then'"},
        {"fi", "expected 'fi'"}, {"do", "expected 'do'"}, {"done", "expected 'done'"},
        {"in", "expected 'in'"}, {"esac", "expected 'esac'"}
    };
    for (size_t i = 0; i < sizeof messages / sizeof messages[0]; i++) {
        if (strcmp(messages[i].keyword, keyword) == 0)
            return messages[i].message;
    }
    return "syntax error";
}

/* Input ending where more is required is incomplete: the caller may read on. */
static const char *missing(struct sh_parser *parser, const char *cursor, const char *message)
{
    return sh_p_fail(parser, cursor, message, *cursor == '\0');
}

static const char *expect(struct sh_parser *parser, const char *cursor, const char *keyword)
{
    const char *end = strcmp(keyword, ")") == 0
        ? (*cursor == ')' ? cursor + 1 : NULL)
        : sh_p_keyword(cursor, keyword);
    if (end == NULL)
        return missing(parser, cursor, expected(keyword));
    return sh_p_gap(end);
}

/* A list that must contain at least one command. */
static const char *body(struct sh_parser *parser, const char *cursor,
                        struct sh_pipeline **list)
{
    cursor = sh_p_list(parser, cursor, list);
    if (cursor != NULL && *list == NULL)
        return missing(parser, cursor, "expected command");
    return cursor;
}

static const char *parse_if(struct sh_parser *parser, const char *cursor,
                            struct sh_command *command)
{
    command->kind = SH_IF;
    cursor = body(parser, cursor, &command->condition);
    if (cursor == NULL || (cursor = expect(parser, cursor, "then")) == NULL)
        return NULL;
    cursor = body(parser, cursor, &command->body);
    if (cursor == NULL)
        return NULL;

    const char *next = sh_p_keyword(cursor, "elif");
    if (next != NULL) {
        /* elif becomes an `if` nested as the else branch. */
        struct sh_pipeline *branch = sh_p_alloc(parser, sizeof *branch, cursor);
        struct sh_command *nested = sh_p_alloc(parser, sizeof *nested, cursor);
        if (branch == NULL || nested == NULL)
            return NULL;
        nested->text = cursor;
        branch->first = nested;
        branch->command_count = 1;
        command->else_body = branch;
        return parse_if(parser, next, nested);
    }
    next = sh_p_keyword(cursor, "else");
    if (next != NULL) {
        cursor = body(parser, next, &command->else_body);
        if (cursor == NULL)
            return NULL;
    }
    return expect(parser, cursor, "fi");
}

static const char *parse_loop(struct sh_parser *parser, const char *cursor,
                              struct sh_command *command, enum sh_command_kind kind)
{
    command->kind = kind;
    if (kind != SH_FOR) {
        cursor = body(parser, cursor, &command->condition);
        if (cursor == NULL)
            return NULL;
    }
    if ((cursor = expect(parser, cursor, "do")) == NULL)
        return NULL;
    cursor = body(parser, cursor, &command->body);
    if (cursor == NULL)
        return NULL;
    return expect(parser, cursor, "done");
}

static const char *scan_for(struct sh_parser *parser, const char *cursor,
                            struct sh_command *command, struct sh_word *words)
{
    size_t count = 0;

    cursor = sh_p_gap(cursor);
    if (*cursor == '\0')
        return missing(parser, cursor, "expected a variable name after 'for'");
    if (sh_word_end(*cursor) || sh_scan_word(&cursor, &words[count], parser->error) < 0 ||
        words[0].name_length != 0)
        return sh_p_fail(parser, cursor, "expected a variable name after 'for'", 0);
    for (size_t i = 0; i < words[0].length; i++) {
        char c = words[0].text[i];
        if (i == 0 ? !sh_name_start(c) : !sh_name_char(c))
            return sh_p_fail(parser, words[0].text, "invalid variable name after 'for'", 0);
    }
    count++;

    cursor = sh_p_linebreaks(parser, cursor);
    if (cursor == NULL)
        return NULL;
    const char *in = sh_p_keyword(cursor, "in");
    if (in != NULL) {
        command->has_in = 1;
        cursor = sh_p_gap(in);
        while (!sh_p_command_end(*cursor)) {
            if (count == SH_WORDS_MAX)
                return sh_p_fail(parser, cursor, "too many words and redirections", 0);
            if (sh_scan_word(&cursor, &words[count++], parser->error) < 0)
                return NULL;
            cursor = sh_p_gap(cursor);
        }
        if (*cursor != ';' && *cursor != '\n')
            return missing(parser, cursor, "expected ';' or newline before 'do'");
    }
    if (*cursor == ';' && cursor[1] != ';')
        cursor++;
    cursor = sh_p_linebreaks(parser, cursor);
    if (cursor == NULL)
        return NULL;

    command->words = sh_p_alloc(parser, count * sizeof *words, words[0].text);
    if (command->words == NULL)
        return NULL;
    memcpy(command->words, words, count * sizeof *words);
    command->word_count = count;
    return cursor;
}

static const char *parse_for(struct sh_parser *parser, const char *cursor,
                             struct sh_command *command)
{
    struct sh_word *words = sh_p_scratch(parser, SH_WORDS_MAX * sizeof *words, cursor);
    if (words == NULL)
        return NULL;
    cursor = scan_for(parser, cursor, command, words);
    free(words);
    if (cursor == NULL)
        return NULL;
    return parse_loop(parser, cursor, command, SH_FOR);
}

static const char *scan_patterns_into(struct sh_parser *parser, const char *cursor,
                                      struct sh_case_item *item, struct sh_word *patterns)
{
    if (*cursor == '(')
        cursor = sh_p_gap(cursor + 1);
    for (;;) {
        if (item->pattern_count == SH_WORDS_MAX)
            return sh_p_fail(parser, cursor, "too many words and redirections", 0);
        if (*cursor == '\0')
            return missing(parser, cursor, "expected a case pattern");
        if (sh_word_end(*cursor))
            return sh_p_fail(parser, cursor, "expected a case pattern", 0);
        if (sh_scan_word(&cursor, &patterns[item->pattern_count++], parser->error) < 0)
            return NULL;
        cursor = sh_p_gap(cursor);
        if (*cursor != '|')
            break;
        cursor = sh_p_gap(cursor + 1);
    }
    if ((cursor = expect(parser, cursor, ")")) == NULL)
        return NULL;
    item->patterns = sh_p_alloc(parser, item->pattern_count * sizeof *patterns, cursor);
    if (item->patterns == NULL)
        return NULL;
    memcpy(item->patterns, patterns, item->pattern_count * sizeof *patterns);
    return cursor;
}

/* `( pattern | ... )`; the scratch array is freed before the item's body is parsed. */
static const char *scan_patterns(struct sh_parser *parser, const char *cursor,
                                 struct sh_case_item *item)
{
    struct sh_word *patterns = sh_p_scratch(parser, SH_WORDS_MAX * sizeof *patterns, cursor);
    if (patterns == NULL)
        return NULL;
    cursor = scan_patterns_into(parser, cursor, item, patterns);
    free(patterns);
    return cursor;
}

static const char *parse_case(struct sh_parser *parser, const char *cursor,
                              struct sh_command *command)
{
    struct sh_case_item **tail = &command->items;

    command->kind = SH_CASE;
    command->words = sh_p_alloc(parser, sizeof *command->words, cursor);
    if (command->words == NULL)
        return NULL;
    cursor = sh_p_gap(cursor);
    if (*cursor == '\0')
        return missing(parser, cursor, "expected a word after 'case'");
    if (sh_word_end(*cursor) || sh_scan_word(&cursor, command->words, parser->error) < 0)
        return sh_p_fail(parser, cursor, "expected a word after 'case'", 0);
    command->word_count = 1;
    cursor = sh_p_linebreaks(parser, cursor);
    if (cursor == NULL || (cursor = expect(parser, cursor, "in")) == NULL)
        return NULL;

    for (;;) {
        cursor = sh_p_linebreaks(parser, cursor);
        if (cursor == NULL)
            return NULL;
        const char *end = sh_p_keyword(cursor, "esac");
        if (end != NULL)
            return sh_p_gap(end);
        if (*cursor == '\0')
            return missing(parser, cursor, "expected 'esac'");

        struct sh_case_item *item = sh_p_alloc(parser, sizeof *item, cursor);
        if (item == NULL || (cursor = scan_patterns(parser, cursor, item)) == NULL)
            return NULL;
        *tail = item;
        tail = &item->next;

        cursor = sh_p_list(parser, cursor, &item->body);
        if (cursor == NULL)
            return NULL;
        if (cursor[0] == ';' && cursor[1] == ';') {
            cursor += 2;
            continue;
        }
        end = sh_p_keyword(cursor, "esac");
        if (end != NULL)
            return sh_p_gap(end);
        return missing(parser, cursor, "expected ';;' or 'esac'");
    }
}

static const char *parse_group(struct sh_parser *parser, const char *cursor,
                               struct sh_command *command, enum sh_command_kind kind)
{
    command->kind = kind;
    cursor = body(parser, cursor, &command->body);
    if (cursor == NULL)
        return NULL;
    return expect(parser, cursor, kind == SH_GROUP ? "}" : ")");
}

/* Sets *out to NULL and returns cursor when no compound command starts here. */
const char *sh_p_compound(struct sh_parser *parser, const char *cursor,
                          struct sh_command **out)
{
    const char *next;
    struct sh_command *command;
    const char *start = cursor;

    *out = NULL;
    if (*cursor != '(' && *cursor != '{' && *cursor != 'i' && *cursor != 'w' &&
        *cursor != 'u' && *cursor != 'f' && *cursor != 'c')
        return cursor;
    if (depth == SH_PARSE_DEPTH_MAX)
        return sh_p_fail(parser, cursor, "compound commands nested too deeply", 0);
    command = sh_p_alloc(parser, sizeof *command, cursor);
    if (command == NULL)
        return NULL;
    command->text = cursor;

    depth++;
    if (*cursor == '(')
        next = parse_group(parser, cursor + 1, command, SH_SUBSHELL);
    else if ((next = sh_p_keyword(cursor, "{")) != NULL)
        next = parse_group(parser, next, command, SH_GROUP);
    else if ((next = sh_p_keyword(cursor, "if")) != NULL)
        next = parse_if(parser, next, command);
    else if ((next = sh_p_keyword(cursor, "while")) != NULL)
        next = parse_loop(parser, next, command, SH_WHILE);
    else if ((next = sh_p_keyword(cursor, "until")) != NULL)
        next = parse_loop(parser, next, command, SH_UNTIL);
    else if ((next = sh_p_keyword(cursor, "for")) != NULL)
        next = parse_for(parser, next, command);
    else if ((next = sh_p_keyword(cursor, "case")) != NULL)
        next = parse_case(parser, next, command);
    else
        next = start;
    depth--;

    if (next == NULL)
        return NULL;
    if (next == start)
        return cursor;                 /* a simple command starting with i, w, ... */
    next = sh_p_redirects(parser, next, &command->redirects, &command->redirect_count);
    if (next != NULL)
        *out = command;
    return next;
}

const char *sh_p_function(struct sh_parser *parser, const char *cursor,
                          const struct sh_word *name, struct sh_command **out)
{
    struct sh_command *command = sh_p_alloc(parser, sizeof *command, name->text);

    if (command == NULL)
        return NULL;
    command->kind = SH_FUNCTION;
    command->text = name->text;
    command->words = sh_p_alloc(parser, sizeof *command->words, name->text);
    if (command->words == NULL)
        return NULL;
    command->words[0] = *name;
    command->word_count = 1;
    cursor = sh_p_gap(cursor + 1);     /* past '(' */
    if (*cursor != ')')
        return missing(parser, cursor, "expected ')' in function definition");
    cursor = sh_p_linebreaks(parser, cursor + 1);
    if (cursor == NULL)
        return NULL;
    if (*cursor == '\0')
        return missing(parser, cursor, "expected a function body");
    cursor = sh_p_compound(parser, cursor, &command->function_body);
    if (cursor == NULL)
        return NULL;
    if (command->function_body == NULL)
        return sh_p_fail(parser, cursor, "a function body must be a compound command", 0);
    *out = command;
    return cursor;
}
