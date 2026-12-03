#ifndef SLOPSH_SHELL_H
#define SLOPSH_SHELL_H

#include <stddef.h>
#include <sys/types.h>

enum {
    SH_LINE_MAX = 16384,
    SH_WORDS_MAX = 256,
    SH_ARGUMENT_BYTES = 131072,
    SH_FD_MAX = 9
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
    size_t first_redirect;
    size_t redirect_count;
    int assignments_only;
};

enum sh_redirect_op {
    SH_READ, SH_WRITE, SH_APPEND, SH_DUP_IN, SH_DUP_OUT
};

struct sh_redirect {
    enum sh_redirect_op op;
    int fd;
    struct sh_word operand;
};

struct sh_pipeline {
    size_t first_command;
    size_t command_count;
};

/* The AST borrows the input line until evaluation finishes. */
struct sh_list {
    struct sh_word words[SH_WORDS_MAX];
    struct sh_redirect redirects[SH_WORDS_MAX];
    struct sh_command commands[SH_WORDS_MAX];
    struct sh_pipeline pipelines[SH_WORDS_MAX];
    size_t word_count;
    size_t redirect_count;
    size_t command_count;
    size_t pipeline_count;
};

struct sh_saved_fd {
    int backup;
    int flags;
};

enum sh_fd_restore {
    SH_FDS_RESTORED, SH_FDS_CLEANUP_ERROR, SH_FDS_STANDARD_LOST
};

struct sh_syntax_error {
    const char *message;
    size_t column;
};

int sh_name_start(char c);
int sh_name_char(char c);
int sh_scan_word(const char **cursor, struct sh_word *word, const char **error);
int sh_fd_number(const char *text, size_t length);
int sh_expand(const struct sh_word *word, const struct sh_state *shell,
              char **output, size_t *available);
int sh_parse(const char *line, struct sh_list *list, struct sh_syntax_error *error);
const char *sh_getvar(const struct sh_state *shell, const char *name);
int sh_setvar(struct sh_state *shell, const char *name, const char *value, int exported);
int sh_unsetvar(struct sh_state *shell, const char *name);
void sh_freevars(struct sh_state *shell);
int sh_execute(struct sh_state *shell, const struct sh_list *list, char *arguments);
int sh_execute_command(struct sh_state *shell, const struct sh_list *list,
                       const struct sh_command *command, char *arguments, int child);
int sh_execute_pipeline(struct sh_state *shell, const struct sh_list *list,
                        const struct sh_pipeline *pipeline, char *arguments);
int sh_exec(char **argv, const char *path);
int sh_wait(pid_t pid);
int sh_pipe(int pipefd[2]);
int sh_close(int fd);
int sh_move_fd(int fd, int minimum);
int sh_dup(int from, int to);
int sh_save_fds(const struct sh_redirect *redirects, size_t count,
                struct sh_saved_fd saved[SH_FD_MAX + 1]);
enum sh_fd_restore sh_restore_fds(const struct sh_saved_fd saved[SH_FD_MAX + 1]);
int sh_apply_redirect(const struct sh_redirect *redirect, const char *operand);
int sh_is_terminal(int fd);

#endif
