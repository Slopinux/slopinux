#ifndef SLOPSH_SHELL_H
#define SLOPSH_SHELL_H

#include <stddef.h>
#include <sys/types.h>

enum {
    SH_LINE_MAX = 16384,               /* one physical line */
    SH_INPUT_MAX = 65536,              /* one command spanning physical lines */
    SH_WORDS_MAX = 256,                /* words and redirections of one simple command */
    SH_ARGS_MAX = 4096,                /* arguments after pathname expansion */
    SH_ARGUMENT_BYTES = 131072,
    SH_NESTING_MAX = 16,               /* nested command substitutions */
    SH_PARSE_DEPTH_MAX = 100,          /* nested compound commands */
    SH_CALL_DEPTH_MAX = 256,           /* nested function calls */
    SH_EXEC_DEPTH_MAX = 1000,          /* compound commands and calls being run */
    SH_DOT_DEPTH_MAX = 64,             /* nested `.` files (each holds a descriptor) */
    SH_FD_MAX = 9
};

/* Shell options (options.c, D-036). */
enum {
    SH_OPT_ALLEXPORT = 1u << 0, SH_OPT_ERREXIT = 1u << 1, SH_OPT_IGNOREEOF = 1u << 2,
    SH_OPT_MONITOR = 1u << 3, SH_OPT_NOCLOBBER = 1u << 4, SH_OPT_NOEXEC = 1u << 5,
    SH_OPT_NOGLOB = 1u << 6, SH_OPT_NOLOG = 1u << 7, SH_OPT_NOTIFY = 1u << 8,
    SH_OPT_NOUNSET = 1u << 9, SH_OPT_PIPEFAIL = 1u << 10, SH_OPT_VERBOSE = 1u << 11,
    SH_OPT_VI = 1u << 12, SH_OPT_XTRACE = 1u << 13, SH_OPT_HASHALL = 1u << 14
};
extern unsigned sh_options;
static inline int sh_option(unsigned bit)
{
    return (sh_options & bit) != 0;
}

/* PATH when it is unset, and for `command -p`. */
#define SH_DEFAULT_PATH "/bin:/usr/bin"

struct sh_variable;
struct sh_readonly;
struct sh_function;
struct sh_saved_variable;

/* Variables saved by `local` in a function call, or by prefix assignments to a
 * function or regular builtin; restored when the frame ends. */
struct sh_local_frame {
    struct sh_local_frame *outer;
    struct sh_saved_variable *saved;
};

struct sh_state {
    struct sh_variable *locals;
    struct sh_readonly *readonly;      /* names marked by `readonly`, in order */
    struct sh_function *functions;
    struct sh_local_frame *frame;      /* innermost function call, or NULL */
    const char *name;                  /* $0 */
    char **positionals;                /* $1 onward */
    size_t positional_count;
    char **positional_block;           /* set by `set`; freed when replaced or the
                                        * function call that made it returns */
    unsigned dot_depth;                /* `.` files being read */
    unsigned errexit_ignored;          /* inside a condition, `!` or a non-final
                                        * and-or member: `set -e` does not apply */
    int redirect_failed;               /* the last command's own redirection failed */
    int pid;
    pid_t last_background;             /* $!, 0 before the first `&` */
    int status;
    unsigned long last_duration_ms;    /* wall time of the last command, for the prompt */
    int interactive;
    int exiting;
    int substitution_ran;              /* set by command substitution */
    int substitution_status;
    unsigned loop_depth;               /* loops enclosing the current command */
    unsigned breaking;                 /* loops still to leave for `break` */
    int continuing;                    /* `continue` the innermost loop being left */
    int returning;                     /* `return` from the current function */
    unsigned call_depth;
    unsigned exec_depth;               /* bounded by SH_EXEC_DEPTH_MAX */
    int aborting;                      /* a depth limit unwinds to the top-level command */
    int interrupted;                   /* interactive Ctrl-C abandons the top-level command */
    const char *job_text;              /* pipeline being run, for job listings */
    const char *job_text_end;
};

/* Whether lists and loops must stop running commands. */
static inline int sh_unwinding(const struct sh_state *shell)
{
    return shell->exiting || shell->returning || shell->breaking || shell->continuing ||
        shell->aborting || shell->interrupted;
}

/* Memory for one parsed command; released all at once. */
struct sh_arena {
    struct sh_arena_block *blocks;
};

void *sh_arena_alloc(struct sh_arena *arena, size_t size);
void sh_arena_free(struct sh_arena *arena);

/* The text of one complete command and its syntax tree, which points into the
 * text. Functions keep their defining source alive by holding a reference. */
struct sh_source {
    char *text;
    struct sh_arena arena;
    unsigned references;
};

struct sh_source *sh_source_new(const char *text, size_t length);
void sh_source_hold(struct sh_source *source);
void sh_source_release(struct sh_source *source);

struct sh_word {
    const char *text;
    size_t length;
    size_t name_length;                /* nonzero for a literal NAME= prefix */
};

enum sh_redirect_op {
    SH_READ, SH_WRITE, SH_CLOBBER, SH_APPEND, SH_DUP_IN, SH_DUP_OUT, SH_HEREDOC
};

struct sh_redirect {
    enum sh_redirect_op op;
    int fd;
    struct sh_word operand;            /* for a here-document: its delimiter word */
    const char *body;                  /* here-document body lines (each ending in \n) */
    size_t body_length;
    int body_literal;                  /* delimiter was quoted: no expansion */
    int strip_tabs;                    /* <<- */
};

enum sh_command_kind {
    SH_SIMPLE, SH_GROUP, SH_SUBSHELL, SH_IF, SH_WHILE, SH_UNTIL, SH_FOR, SH_CASE,
    SH_FUNCTION
};

/* How a pipeline depends on the status of the one before it. */
enum sh_connector { SH_THEN, SH_AND, SH_OR };

struct sh_command;

/* One pipeline of a list, linked to the next. */
struct sh_pipeline {
    struct sh_command *first;          /* stages linked through `next` */
    size_t command_count;
    enum sh_connector connector;
    int negated;                       /* `! pipeline` */
    int background;                    /* `&` ends the and-or list this pipeline ends */
    const char *text;                  /* source text, for job listings */
    const char *text_end;
    struct sh_pipeline *next;
};

struct sh_case_item {
    struct sh_word *patterns;
    size_t pattern_count;
    struct sh_pipeline *body;          /* may be empty (NULL) */
    struct sh_case_item *next;
};

struct sh_command {
    enum sh_command_kind kind;
    /* SH_SIMPLE: the words. SH_FOR: the name, then the `in` words.
     * SH_CASE: the subject. SH_FUNCTION: the name. */
    struct sh_word *words;
    size_t word_count;
    size_t assignment_count;           /* SH_SIMPLE: leading NAME=VALUE words */
    int has_in;                        /* SH_FOR: `in` was given */
    struct sh_redirect *redirects;
    size_t redirect_count;
    struct sh_pipeline *condition;     /* SH_IF, SH_WHILE, SH_UNTIL */
    struct sh_pipeline *body;          /* group, subshell, then, loop body */
    struct sh_pipeline *else_body;     /* SH_IF: else, or an elif as a nested SH_IF */
    struct sh_case_item *items;        /* SH_CASE */
    struct sh_command *function_body;  /* SH_FUNCTION */
    const char *text;                  /* first byte, for diagnostics */
    struct sh_command *next;           /* next stage of the pipeline */
};

/* `where` points into the parsed text. An incomplete error can be resolved by
 * reading more input (open quote, compound command or here-document, trailing
 * `|`, `&&`, `||` or `\`, open `$(`). */
struct sh_syntax_error {
    const char *message;
    const char *where;
    int incomplete;
};

/* Unused bytes of the buffer that holds one command's expanded words. */
struct sh_space {
    char *next;
    size_t remaining;
};

struct sh_saved_fd {
    int backup;
    int flags;
};

enum sh_fd_restore {
    SH_FDS_RESTORED, SH_FDS_CLEANUP_ERROR, SH_FDS_STANDARD_LOST
};

/* Reading commands (input.c): a script, `-c` text, the prompt or a `.` file. */
struct sh_input {
    struct sh_state *shell;
    const char *text;                  /* `-c` text, or NULL to read fd */
    const char *label;                 /* for diagnostics */
    int fd;
    int top_level;                     /* the shell's own input: prompts, Ctrl-C */
    const char *prompt;                /* being shown, for `set -b` reports */
    const char *prompt_right;          /* optional right-hand prompt */
    int set_status;                    /* a command ran or an error set $? */
    unsigned char buffer[4096];
    size_t position;
    size_t length;
};
int sh_run_input(struct sh_input *input, struct sh_state *shell);
/* An interactive shell waiting for fd 0: runs traps, reports jobs with `set -b`.
 * 1 when input is ready, 0 if a trap ran `exit`, or SH_INPUT_INTERRUPTED (Ctrl-C). */
enum { SH_INPUT_INTERRUPTED = -2 };
int sh_await_input(struct sh_state *shell, const char *prompt);
enum { SH_PROMPT_SIGNAL = 2 };
int sh_poll_prompt(void);
int sh_prompt_signal(struct sh_state *shell, unsigned long received);

/* `read`, `umask` and `getopts` (utilities.c) */
int sh_read(struct sh_state *shell, char **argv);
int sh_umask(char **argv);
int sh_getopts(struct sh_state *shell, char **argv);
void sh_getopts_reset(void);           /* OPTIND was assigned */

/* `set`, `shift`, `eval`, `.` and `times` (script.c) */
int sh_set(struct sh_state *shell, char **argv);
int sh_shift(struct sh_state *shell, char **argv);
int sh_eval(struct sh_state *shell, char **argv);
int sh_dot(struct sh_state *shell, char **argv);
int sh_times(char **argv);
/* A syntax error in `eval` or `.` ends a non-interactive shell, as at top level. */
int sh_syntax_error_status(struct sh_state *shell);

/* Options (options.c): 0, or 1 for an error, 2 for a usage error, after reporting. */
int sh_option_letter(struct sh_state *shell, char letter, int on);
int sh_option_name(struct sh_state *shell, const char *name, int on);
int sh_option_list(int restorable);
void sh_option_dash(const struct sh_state *shell, char *buffer);  /* 16 bytes */

/* `set -x` trace lines, each written with one write(2) (trace.c) */
struct sh_trace {
    char *text;
    size_t length;
    size_t capacity;
    int failed;
};
void sh_trace_start(struct sh_trace *trace, const struct sh_state *shell);
void sh_trace_text(struct sh_trace *trace, const char *text);
void sh_trace_word(struct sh_trace *trace, const char *word, char before);
void sh_trace_finish(struct sh_trace *trace);
void sh_trace_discard(struct sh_trace *trace);

/* Lexing and expansion (word.c, glob.c, subst.c) */
int sh_name_start(char c);
int sh_name_char(char c);
int sh_valid_name(const char *name);
int sh_word_end(char c);
int sh_syntax_fail(struct sh_syntax_error *error, const char *where,
                   const char *message, int incomplete);
int sh_scan_word(const char **cursor, struct sh_word *word, struct sh_syntax_error *error);
int sh_fd_number(const char *text, size_t length);
char *sh_expand(const struct sh_word *word, struct sh_state *shell, struct sh_space *space);
char *sh_expand_assignment(const struct sh_word *word, struct sh_state *shell,
                           struct sh_space *space);
char *sh_expand_pattern(const struct sh_word *word, struct sh_state *shell,
                        struct sh_space *space);
int sh_expand_fields(const struct sh_word *word, struct sh_state *shell,
                     struct sh_space *space, char **argv, size_t *argc, size_t capacity);
const char *sh_check_heredoc(const struct sh_word *body, const char **where);
char *sh_expand_heredoc(const struct sh_redirect *redirect, struct sh_state *shell,
                        struct sh_space *space, size_t *length);
int sh_match(const char *pattern, const char *name);
int sh_glob(char *pattern, struct sh_space *space, char **argv, size_t *argc,
            size_t capacity);
int sh_substitute(struct sh_state *shell, const char *inner, struct sh_space *space);

/* Parsing (parse.c, compound.c) */
int sh_parse(const char *text, struct sh_arena *arena, struct sh_pipeline **list,
             struct sh_syntax_error *error);
int sh_skip_substitution(const char **cursor, struct sh_syntax_error *error);
int sh_parse_substitution(const char *inner, struct sh_arena *arena,
                          struct sh_pipeline **list, struct sh_syntax_error *error);

/* Variables and functions (variables.c, functions.c). sh_setvar and sh_unsetvar
 * return -1 with errno set, or SH_VAR_READONLY after reporting the readonly name. */
enum { SH_VAR_READONLY = -2 };
const char *sh_getvar(const struct sh_state *shell, const char *name);
int sh_setvar(struct sh_state *shell, const char *name, const char *value, int exported);
int sh_unsetvar(struct sh_state *shell, const char *name);
int sh_is_readonly(const struct sh_state *shell, const char *name);
int sh_is_readonly_name(const struct sh_state *shell, const char *name, size_t length);
int sh_export_variable(struct sh_state *shell, const char *name);
int sh_readonly_error(const char *name);
/* Restores a saved variable even if it was made readonly since, and drops the mark. */
int sh_restore_variable(struct sh_state *shell, const char *name, const char *value,
                        int exported);
int sh_readonly(struct sh_state *shell, char **argv);
/* `set` without operands: every variable, sorted, as NAME='VALUE'. */
int sh_list_variables(const struct sh_state *shell);
/* Writes `text` in single quotes so the shell can read it back; -1 on error. */
int sh_print_quoted(const char *text);
void sh_freevars(struct sh_state *shell);
int sh_save_variable(struct sh_state *shell, struct sh_local_frame *frame, const char *name);
void sh_restore_variables(struct sh_state *shell, struct sh_local_frame *frame);
int sh_define_function(struct sh_state *shell, const struct sh_command *definition,
                       struct sh_source *source);
struct sh_function *sh_find_function(const struct sh_state *shell, const char *name);
int sh_call_function(struct sh_state *shell, struct sh_function *function, char **argv);
int sh_local(struct sh_state *shell, char **argv);
void sh_free_functions(struct sh_state *shell);

/* Execution (eval.c, compound.c exec, builtins.c, pipeline.c) */
extern struct sh_source *sh_current_source;
int sh_execute(struct sh_state *shell, const struct sh_pipeline *list);
int sh_execute_command(struct sh_state *shell, const struct sh_command *command, int child);
/* An assignment to a readonly variable ends a non-interactive shell (XCU 2.8.1). */
int sh_assignment_error(struct sh_state *shell);
int sh_execute_compound(struct sh_state *shell, const struct sh_command *command, int child);
int sh_execute_pipeline(struct sh_state *shell, const struct sh_pipeline *pipeline);
enum sh_builtin_kind { SH_NOT_BUILTIN, SH_REGULAR_BUILTIN, SH_SPECIAL_BUILTIN };
enum sh_builtin_kind sh_builtin_kind(const char *name);
int sh_builtin(struct sh_state *shell, char **argv, int *status);
/* A decimal operand argv[1] in [minimum, maximum], `fallback` if absent; -1 if invalid. */
long sh_operand(char **argv, long fallback, long minimum, long maximum);
/* `command -v` and `command -V` (command.c) */
int sh_describe(struct sh_state *shell, char **names, int verbose, const char *path);
/* `test` and `[` (test.c): 0 true, 1 false, 2 usage error. */
int sh_test(char **argv);
int sh_with_redirects(struct sh_state *shell, const struct sh_redirect *redirects,
                      size_t count, struct sh_space *space, int child, int special,
                      int (*run)(struct sh_state *, const void *), const void *data);
int sh_apply_redirects(struct sh_state *shell, const struct sh_redirect *redirects,
                       size_t count, struct sh_space *space);
char *sh_arguments(void);

/* Signals and traps (signals.c, D-030) */
int sh_signals_init(int interactive);
void sh_signals_child(int ignore_interrupts);
void sh_signals_exec(void);
int sh_signals_resume(void);         /* after an `exec` that failed */
int sh_signals_fd(void);
unsigned long sh_signals_read(void);
int sh_signals_take_interrupt(void);
int sh_signals_cancels_input(unsigned long received);
int sh_signals_child_changed(unsigned long received);
/* Ends a forked child of the shell, running an EXIT trap the child itself set. */
void sh_child_exit(struct sh_state *shell, int status) __attribute__((noreturn));
int sh_signals_trap_pending(void);
void sh_signals_run_traps(struct sh_state *shell);
void sh_signals_check(struct sh_state *shell);
int sh_signals_exit(struct sh_state *shell, int status);
const char *sh_signal_name(int signum);
int sh_trap(struct sh_state *shell, char **argv);

/* Jobs and job control (jobs.c, D-030) */
struct sh_launch {
    pid_t pgid;                        /* process group to join; 0: lead a new one */
    int foreground;                    /* give it the terminal (job control only) */
    int background;                    /* an asynchronous list */
    int job;                           /* part of a job (not a command substitution) */
    int quiet;                         /* no message on failure (the completion hook) */
};
void sh_jobs_init(struct sh_state *shell);
/* `set -m`/`set +m`: -1 (reported) if job control cannot be turned on. */
int sh_jobs_monitor(struct sh_state *shell, int on);
void sh_jobs_finish(void);
pid_t sh_fork(struct sh_state *shell, struct sh_launch *launch);
int sh_wait_foreground(struct sh_state *shell, const pid_t *pids, size_t count, pid_t pgid);
struct sh_job;
struct sh_job *sh_job_reserve(const char *text, const char *end);
void sh_job_discard(struct sh_job *job);
/* Collects background job status changes; returns how many there have been so far. */
unsigned long sh_jobs_poll(void);
void sh_job_started(struct sh_state *shell, struct sh_job *job, pid_t pid, pid_t pgid);
/* Reports jobs that stopped or ended since the last report, writing `before`
 * first if there is any; returns how many were reported. */
int sh_jobs_notify(struct sh_state *shell, const char *before);
int sh_jobs(struct sh_state *shell, char **argv);
int sh_fg(struct sh_state *shell, char **argv);
int sh_bg(struct sh_state *shell, char **argv);
int sh_wait_builtin(struct sh_state *shell, char **argv);

/* Processes and descriptors (process.c, redirect.c, terminal.c) */
int sh_exec(char **argv, const char *path);
/* PATH search without executing: a regular file `access`ible with `mode`. */
int sh_find_file(const char *name, const char *path, int mode, char *file, size_t size);
int sh_wait(pid_t pid);
int sh_pipe(int pipefd[2]);
int sh_close(int fd);
int sh_move_fd(int fd, int minimum);
int sh_dup(int from, int to);
int sh_save_fds(const struct sh_redirect *redirects, size_t count,
                struct sh_saved_fd saved[SH_FD_MAX + 1]);
enum sh_fd_restore sh_restore_fds(const struct sh_saved_fd saved[SH_FD_MAX + 1]);
void sh_discard_fds(const struct sh_saved_fd saved[SH_FD_MAX + 1]);
int sh_apply_redirect(const struct sh_redirect *redirect, const char *operand,
                      size_t length);
int sh_is_terminal(int fd);

#endif
