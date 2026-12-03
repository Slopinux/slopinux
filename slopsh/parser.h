#ifndef SLOPSH_PARSER_H
#define SLOPSH_PARSER_H

#include "shell.h"

/* Internal to parse.c and compound.c. Functions returning a cursor return NULL
 * after recording an error. */

struct sh_pending_heredoc {
    struct sh_redirect *redirect;
    const char *delimiter;             /* after quote removal */
    size_t delimiter_length;
};

struct sh_parser {
    struct sh_arena *arena;
    struct sh_syntax_error *error;
    struct sh_pending_heredoc pending[SH_WORDS_MAX];
    size_t pending_count;
};

const char *sh_p_fail(struct sh_parser *parser, const char *where, const char *message,
                      int incomplete);
void *sh_p_alloc(struct sh_parser *parser, size_t size, const char *where);
void *sh_p_scratch(struct sh_parser *parser, size_t size, const char *where);
const char *sh_p_gap(const char *cursor);
const char *sh_p_linebreaks(struct sh_parser *parser, const char *cursor);
const char *sh_p_keyword(const char *cursor, const char *keyword);
int sh_p_command_end(char c);
int sh_p_list_end(const char *cursor);
const char *sh_p_list(struct sh_parser *parser, const char *cursor,
                      struct sh_pipeline **list);
const char *sh_p_redirects(struct sh_parser *parser, const char *cursor,
                           struct sh_redirect **redirects, size_t *count);
const char *sh_p_compound(struct sh_parser *parser, const char *cursor,
                          struct sh_command **command);
const char *sh_p_function(struct sh_parser *parser, const char *cursor,
                          const struct sh_word *name, struct sh_command **command);

#endif
