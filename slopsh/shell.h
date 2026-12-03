#ifndef SLOPSH_SHELL_H
#define SLOPSH_SHELL_H

#include <stddef.h>

enum {
    SH_LINE_MAX = 16384,
    SH_WORDS_MAX = 256,
    SH_ARGUMENT_BYTES = 131072
};

struct sh_variable;

struct sh_state {
    struct sh_variable *locals;
    const char *name;                  /* $0 */
    char **positionals;                /* $1 onward */
    size_t positional_count;
    int pid;
    int status;
    int interactive;
    int exiting;
};

struct sh_word {
    const char *text;
    size_t length;
    size_t name_length;                /* nonzero for a literal NAME= prefix */
};

struct sh_command {
    size_t first_word;
    size_t word_count;
    int assignments_only;
};

/* The AST borrows the input line until evaluation finishes. */
struct sh_list {
    struct sh_word words[SH_WORDS_MAX];
    struct sh_command commands[SH_WORDS_MAX];
    size_t word_count;
    size_t command_count;
};

struct sh_syntax_error {
    const char *message;
    size_t column;
};

int sh_name_start(char c);
int sh_name_char(char c);
int sh_scan_word(const char **cursor, struct sh_word *word, const char **error);
int sh_expand(const struct sh_word *word, const struct sh_state *shell,
              char **output, size_t *available);
int sh_parse(const char *line, struct sh_list *list, struct sh_syntax_error *error);
const char *sh_getvar(const struct sh_state *shell, const char *name);
int sh_setvar(struct sh_state *shell, const char *name, const char *value, int exported);
int sh_unsetvar(struct sh_state *shell, const char *name);
void sh_freevars(struct sh_state *shell);
int sh_execute(struct sh_state *shell, const struct sh_list *list, char *arguments);
int sh_run(char **argv, const char *path);
int sh_is_terminal(int fd);

#endif
