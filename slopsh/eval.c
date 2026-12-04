#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/*
 * The argument buffer and argv array hold one simple command's expansion.
 * Anything that must outlive running nested commands (function arguments,
 * `for` words) is copied out before they run.
 */
static char arguments[SH_ARGUMENT_BYTES];
static char *argv_buffer[SH_ARGS_MAX + 1];

struct sh_source *sh_current_source;

char *sh_arguments(void)
{
    return arguments;
}

int sh_apply_redirects(struct sh_state *shell, const struct sh_redirect *redirects,
                       size_t count, struct sh_space *space)
{
    for (size_t i = 0; i < count; i++) {
        const struct sh_redirect *redirect = &redirects[i];
        char *mark = space->next;
        size_t length;
        char *operand = redirect->op == SH_HEREDOC
            ? sh_expand_heredoc(redirect, shell, space, &length)
            : sh_expand(&redirect->operand, shell, space);
        if (operand == NULL)
            return -1;
        if (redirect->op != SH_HEREDOC)
            length = strlen(operand);
        if (sh_apply_redirect(redirect, operand, length) < 0)
            return -1;
        /* The operand is not needed once the descriptor is in place. */
        space->remaining += (size_t)(space->next - mark);
        space->next = mark;
    }
    return 0;
}

/*
 * Runs `run` with the redirections applied. In a child process (a pipeline
 * stage or subshell) they are simply applied; in the shell itself the original
 * descriptors are restored afterwards. A redirection failure on a special
 * builtin stops a non-interactive shell.
 */
int sh_with_redirects(struct sh_state *shell, const struct sh_redirect *redirects,
                      size_t count, struct sh_space *space, int child, int special,
                      int (*run)(struct sh_state *, const void *), const void *data)
{
    struct sh_saved_fd saved[SH_FD_MAX + 1];
    int restore = !child && count != 0;
    int abort_on_failure = !child && !shell->interactive && special;

    shell->redirect_failed = 1;        /* until `run` has run */
    if (restore && sh_save_fds(redirects, count, saved) < 0) {
        if (abort_on_failure)
            shell->exiting = 1;
        return 1;
    }
    int status = 1;
    int applied = sh_apply_redirects(shell, redirects, count, space) == 0;
    if (applied)
        status = run(shell, data);
    else if (abort_on_failure)
        shell->exiting = 1;
    if (restore) {
        enum sh_fd_restore outcome = sh_restore_fds(saved);
        if (outcome == SH_FDS_STANDARD_LOST)
            shell->exiting = 1;
        if (outcome != SH_FDS_RESTORED)
            return 1;
    }
    /* Failures inside `run` (a group's body) are not this command's own. */
    shell->redirect_failed = !applied;
    return status;
}

int sh_assignment_error(struct sh_state *shell)
{
    if (!shell->interactive)
        shell->exiting = 1;
    return 1;
}

/* Where prefix assignments go (XCU 2.9.1, D-034). */
enum assign_mode {
    ASSIGN_SHELL,                      /* no command name, or a special builtin */
    ASSIGN_EXPORT,                     /* a program: exported in its process */
    ASSIGN_TEMPORARY                   /* a function or regular builtin: until it ends */
};

struct simple {
    const struct sh_command *command;
    struct sh_space *space;
    char **words;                      /* the expanded command name and arguments */
    char **argv;                       /* from the command name; past any `command` */
    const char *path;                  /* NULL: $PATH; set by `command -p` */
    enum assign_mode mode;
    struct sh_local_frame *frame;      /* ASSIGN_TEMPORARY */
    int (*run)(struct sh_state *, const struct simple *);
    int describe;                      /* `command -v` ('v') or `-V` ('V') */
};

/* `set -x`: PS4 (default "+ ", not expanded, D-036), then each word, quoted
 * when the shell would read it differently. */
static void trace_word(const char *word, char before)
{
    int plain = *word != '\0';
    for (const char *c = word; plain && *c != '\0'; c++)
        plain = strchr("_-./:=,+@%^", *c) != NULL ||
            (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
    if (before != '\0')
        (void)fputc(before, stderr);
    if (plain) {
        (void)fputs(word, stderr);
        return;
    }
    (void)fputc('\'', stderr);
    for (const char *c = word; *c != '\0'; c++) {
        if (*c == '\'')
            (void)fputs("'\\''", stderr);
        else
            (void)fputc(*c, stderr);
    }
    (void)fputc('\'', stderr);
}

static void trace_start(const struct sh_state *shell)
{
    const char *prompt = sh_getvar(shell, "PS4");
    (void)fputs(prompt == NULL ? "+ " : prompt, stderr);
}

/* Expands the leading NAME=VALUE words in order, after the redirections, then
 * traces the command for `set -x`. */
static int assign(struct sh_state *shell, const struct simple *simple)
{
    const struct sh_command *command = simple->command;
    int trace = sh_option(SH_OPT_XTRACE) &&
        (command->assignment_count != 0 || simple->words[0] != NULL);
    char separator = '\0';

    if (trace)
        trace_start(shell);
    for (size_t i = 0; i < command->assignment_count; i++) {
        char *text = sh_expand_assignment(&command->words[i], shell, simple->space);
        if (text == NULL)
            return 1;
        char *equals = strchr(text, '=');  /* the name is literal: the parser checked */
        if (equals == NULL) {
            (void)fprintf(stderr, "slopsh: %s: not an assignment\n", text);
            return 1;
        }
        *equals = '\0';
        if (trace) {
            (void)fprintf(stderr, "%s%s=", separator != '\0' ? " " : "", text);
            trace_word(equals + 1, '\0');
            separator = ' ';
        }
        int result = 0;
        if (simple->mode == ASSIGN_TEMPORARY)
            result = sh_save_variable(shell, simple->frame, text);
        if (result >= 0)
            result = sh_setvar(shell, text, equals + 1, simple->mode != ASSIGN_SHELL);
        if (result == SH_VAR_READONLY)
            return sh_assignment_error(shell);
        if (result < 0) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", text, strerror(errno));
            return 1;
        }
    }
    if (trace) {
        for (char **word = simple->words; *word != NULL; word++) {
            trace_word(*word, separator);
            separator = ' ';
        }
        (void)fputc('\n', stderr);
    }
    return 0;
}

/* Reported before anything runs, so a program never starts with a readonly name
 * changed and a non-interactive shell can stop (XCU 2.8.1). */
static int check_readonly(struct sh_state *shell, const struct sh_command *command)
{
    for (size_t i = 0; i < command->assignment_count; i++) {
        const struct sh_word *word = &command->words[i];
        if (sh_is_readonly_name(shell, word->text, word->name_length)) {
            (void)fprintf(stderr, "slopsh: %.*s: readonly variable\n",
                          (int)word->name_length, word->text);
            return sh_assignment_error(shell);
        }
    }
    return 0;
}

static int flushed(int status)
{
    /* Builtins write through stdio; flush before the descriptors are restored. */
    if (fflush(stdout) == EOF && status == 0)
        return 1;
    return status;
}

static int run_assignments(struct sh_state *shell, const void *data)
{
    int status = assign(shell, data);
    if (status != 0)
        return status;
    /* With no command name, the last command substitution sets the status. */
    return shell->substitution_ran ? shell->substitution_status : 0;
}

static int run_builtin(struct sh_state *shell, const struct simple *simple)
{
    int status = 0;
    (void)sh_builtin(shell, simple->argv, &status);
    return status;
}

static int run_function(struct sh_state *shell, const struct simple *simple)
{
    return sh_call_function(shell, sh_find_function(shell, simple->argv[0]), simple->argv);
}

static int run_describe(struct sh_state *shell, const struct simple *simple)
{
    return flushed(sh_describe(shell, simple->argv, simple->describe == 'V', simple->path));
}

static int run_nothing(struct sh_state *shell, const struct simple *simple)
{
    (void)shell;
    (void)simple;
    return 0;
}

static int run_command_usage(struct sh_state *shell, const struct simple *simple)
{
    (void)shell;
    (void)simple;
    (void)fputs("slopsh: usage: command [-p] [-v | -V] NAME [ARGUMENT ...]\n", stderr);
    return 2;
}

static int assign_then_run(struct sh_state *shell, const void *data)
{
    const struct simple *simple = data;
    int status = assign(shell, simple);
    if (status != 0)
        return status;
    return simple->run(shell, simple);
}

/* A special builtin: assignments stay in the shell. */
static int run_special(struct sh_state *shell, struct simple *simple, int child)
{
    const struct sh_command *command = simple->command;
    simple->mode = ASSIGN_SHELL;
    simple->run = run_builtin;
    return sh_with_redirects(shell, command->redirects, command->redirect_count,
                             simple->space, child, 1, assign_then_run, simple);
}

/* A function or regular builtin, a special builtin run through `command`, or the
 * program of `exec`: the assignments are exported while it runs, then restored. */
static int run_temporary(struct sh_state *shell, struct simple *simple, int child,
                         int special, int (*run)(struct sh_state *, const struct simple *))
{
    const struct sh_command *command = simple->command;
    struct sh_local_frame frame = {NULL, NULL};
    simple->mode = ASSIGN_TEMPORARY;
    simple->frame = &frame;
    simple->run = run;
    int status = sh_with_redirects(shell, command->redirects, command->redirect_count,
                                   simple->space, child, special, assign_then_run, simple);
    sh_restore_variables(shell, &frame);
    return status;
}

static const char *search_path(const struct sh_state *shell, const struct simple *simple)
{
    if (simple->path != NULL)
        return simple->path;
    const char *path = sh_getvar(shell, "PATH");
    return path == NULL ? SH_DEFAULT_PATH : path;
}

/* Runs in the process that becomes the program. */
static int run_external(struct sh_state *shell, struct simple *simple)
{
    const struct sh_command *command = simple->command;
    if (sh_apply_redirects(shell, command->redirects, command->redirect_count,
                           simple->space) < 0)
        return 1;
    simple->mode = ASSIGN_EXPORT;
    int status = assign(shell, simple);
    if (status != 0)
        return status;
    return sh_exec(simple->argv, search_path(shell, simple));
}

static int run_program(struct sh_state *shell, struct simple *simple, int child)
{
    if (child)
        return run_external(shell, simple);

    struct sh_launch launch = {0, 1, 0, 1};
    pid_t pid = sh_fork(shell, &launch);
    if (pid < 0)
        return 1;
    if (pid == 0)
        _exit(run_external(shell, simple));
    return sh_wait_foreground(shell, &pid, 1, launch.pgid);
}

static int replace_shell(struct sh_state *shell, const struct simple *simple)
{
    (void)fflush(stdout);
    int status = sh_exec(simple->argv, search_path(shell, simple));
    /* Still here: the signal mask was reset for the program. */
    if (sh_signals_resume() < 0 || !shell->interactive)
        shell->exiting = 1;
    return status;
}

/*
 * `exec` (XCU 2.15): without a command, its redirections and assignments stay in
 * effect in the shell. With one, the program replaces the shell, with the
 * assignments exported. If that fails, a non-interactive shell exits with 126 or
 * 127; an interactive one keeps running with its descriptors and variables as
 * they were. Through `command`, a redirection error does not end the shell.
 */
static int run_exec(struct sh_state *shell, struct simple *simple, int child, int special)
{
    const struct sh_command *command = simple->command;

    simple->argv++;
    if (*simple->argv != NULL && strcmp(*simple->argv, "--") == 0)
        simple->argv++;
    if (*simple->argv != NULL)
        return run_temporary(shell, simple, child, special, replace_shell);
    /* All or nothing: if one redirection fails, the earlier ones are undone. */
    struct sh_saved_fd saved[SH_FD_MAX + 1];
    if (sh_save_fds(command->redirects, command->redirect_count, saved) < 0) {
        if (special && !child && !shell->interactive)
            shell->exiting = 1;
        return 1;
    }
    if (sh_apply_redirects(shell, command->redirects, command->redirect_count,
                           simple->space) < 0) {
        if (sh_restore_fds(saved) == SH_FDS_STANDARD_LOST ||
            (special && !child && !shell->interactive))
            shell->exiting = 1;
        return 1;
    }
    sh_discard_fds(saved);
    shell->redirect_failed = 0;
    simple->mode = ASSIGN_SHELL;
    return assign(shell, simple);
}

/*
 * `command [-p] [-v | -V] NAME [ARGUMENT...]` (XCU utilities): runs NAME skipping
 * functions, as a regular builtin if it is a special one; -p searches the default
 * PATH; -v and -V describe NAME instead.
 */
static int run_command(struct sh_state *shell, struct simple *simple, int child)
{
    char **argv = simple->argv + 1;

    for (; *argv != NULL && (*argv)[0] == '-' && (*argv)[1] != '\0'; argv++) {
        if (strcmp(*argv, "--") == 0) {
            argv++;
            break;
        }
        for (const char *option = *argv + 1; *option != '\0'; option++) {
            if (*option == 'p')
                simple->path = SH_DEFAULT_PATH;
            else if (*option == 'v' || *option == 'V')
                simple->describe = *option;
            else
                return run_temporary(shell, simple, child, 0, run_command_usage);
        }
    }
    simple->argv = argv;
    if (simple->describe != 0)
        return run_temporary(shell, simple, child, 0,
                             *argv == NULL ? run_command_usage : run_describe);
    if (*argv == NULL)
        return run_temporary(shell, simple, child, 0, run_nothing);
    if (strcmp(*argv, "command") == 0)
        return run_command(shell, simple, child);
    enum sh_builtin_kind builtin = sh_builtin_kind(*argv);
    if (builtin == SH_SPECIAL_BUILTIN && strcmp(*argv, "exec") == 0)
        return run_exec(shell, simple, child, 0);
    if (builtin != SH_NOT_BUILTIN)
        return run_temporary(shell, simple, child, 0, run_builtin);
    return run_program(shell, simple, child);
}

/* Lookup order (XCU 2.9.1.1): special builtins, functions, regular builtins
 * (D-029), then PATH. */
static int execute_simple(struct sh_state *shell, const struct sh_command *command, int child)
{
    char **argv = argv_buffer;
    size_t argc = 0;
    struct sh_space space = {arguments, SH_ARGUMENT_BYTES};
    struct simple simple = {.command = command, .space = &space, .words = argv, .argv = argv};

    shell->substitution_ran = 0;
    for (size_t i = command->assignment_count; i < command->word_count; i++) {
        if (sh_expand_fields(&command->words[i], shell, &space, argv, &argc, SH_ARGS_MAX) < 0)
            return 1;
    }
    argv[argc] = NULL;
    if (check_readonly(shell, command) != 0)
        return 1;

    if (argc == 0)
        return sh_with_redirects(shell, command->redirects, command->redirect_count,
                                 &space, child, 0, run_assignments, &simple);
    enum sh_builtin_kind builtin = sh_builtin_kind(argv[0]);
    if (builtin == SH_SPECIAL_BUILTIN && strcmp(argv[0], "exec") == 0)
        return run_exec(shell, &simple, child, 1);
    if (builtin == SH_SPECIAL_BUILTIN)
        return run_special(shell, &simple, child);
    if (sh_find_function(shell, argv[0]) != NULL)
        return run_temporary(shell, &simple, child, 0, run_function);
    if (strcmp(argv[0], "command") == 0)
        return run_command(shell, &simple, child);
    if (builtin == SH_REGULAR_BUILTIN)
        return run_temporary(shell, &simple, child, 0, run_builtin);
    return run_program(shell, &simple, child);
}

int sh_execute_command(struct sh_state *shell, const struct sh_command *command, int child)
{
    if (command->kind == SH_SIMPLE)
        return execute_simple(shell, command, child);
    if (command->kind == SH_FUNCTION)
        return sh_define_function(shell, command, sh_current_source);
    return sh_execute_compound(shell, command, child);
}

/*
 * `set -e` (XCU 2.8.1, `set`): a failing pipeline ends the shell unless it is
 * negated, not the last of its and-or list, or run where -e is ignored (a
 * condition, or anything those run). A compound command other than a subshell
 * never triggers it itself: the commands inside it already were checked.
 */
static int errexit_exempt(const struct sh_pipeline *pipeline)
{
    return pipeline->negated ||
        (pipeline->next != NULL && pipeline->next->connector != SH_THEN);
}

static int run_pipeline(struct sh_state *shell, const struct sh_pipeline *pipeline)
{
    int exempt = errexit_exempt(pipeline);
    shell->job_text = pipeline->text;
    shell->job_text_end = pipeline->text_end;
    shell->errexit_ignored += (unsigned)exempt;
    shell->redirect_failed = 0;
    int status = sh_execute_pipeline(shell, pipeline);
    shell->errexit_ignored -= (unsigned)exempt;
    shell->status = pipeline->negated ? status == 0 : status;
    const struct sh_command *only = pipeline->first;
    /* A compound command's body was checked inside; a redirection of its own that
     * failed (the body did not run) counts like any failed command. */
    int compound = pipeline->command_count == 1 && only->kind != SH_SIMPLE &&
        only->kind != SH_SUBSHELL && !shell->redirect_failed;
    if (shell->status != 0 && sh_option(SH_OPT_ERREXIT) && !exempt && !compound &&
        shell->errexit_ignored == 0)
        shell->exiting = 1;
    return shell->status;
}

/* Runs the and-or list first..last (inclusive) on its own. */
static int execute_and_or(struct sh_state *shell, const struct sh_pipeline *first,
                          const struct sh_pipeline *last)
{
    for (const struct sh_pipeline *pipeline = first; !sh_unwinding(shell);
         pipeline = pipeline->next) {
        if (!((pipeline->connector == SH_AND && shell->status != 0) ||
              (pipeline->connector == SH_OR && shell->status == 0)))
            (void)run_pipeline(shell, pipeline);
        if (pipeline == last)
            break;
    }
    return shell->status;
}

/*
 * `LIST &` runs the and-or list in a forked shell, which is the job (D-030). A lone
 * simple command is executed by that child directly, so `$!` is the command itself.
 */
static void execute_background(struct sh_state *shell, const struct sh_pipeline *first,
                               const struct sh_pipeline *last)
{
    struct sh_job *job = sh_job_reserve(first->text, last->text_end);
    if (job == NULL) {
        shell->status = 1;
        return;
    }
    struct sh_launch launch = {0, 0, 1, 1};
    pid_t pid = sh_fork(shell, &launch);
    if (pid < 0) {
        sh_job_discard(job);
        shell->status = 1;
        return;
    }
    if (pid == 0) {
        sh_job_discard(job);
        shell->loop_depth = 0;
        if (first == last && first->command_count == 1 && !first->negated &&
            first->connector == SH_THEN)
            sh_child_exit(shell, sh_execute_command(shell, first->first, 1));
        shell->status = 0;
        sh_child_exit(shell, execute_and_or(shell, first, last));
    }
    sh_job_started(shell, job, pid, launch.pgid);
    shell->status = 0;
}

int sh_execute(struct sh_state *shell, const struct sh_pipeline *list)
{
    for (const struct sh_pipeline *pipeline = list; pipeline != NULL && !sh_unwinding(shell);
         pipeline = pipeline->next) {
        if (pipeline->connector == SH_THEN) {
            /* An and-or list starts here; `&` after its last pipeline backgrounds it. */
            const struct sh_pipeline *last = pipeline;
            while (last->next != NULL && last->next->connector != SH_THEN)
                last = last->next;
            if (last->background) {
                execute_background(shell, pipeline, last);
                sh_signals_check(shell);
                pipeline = last;
                continue;
            }
        }
        /* `&&` and `||` have equal precedence and group left to right. */
        if ((pipeline->connector == SH_AND && shell->status != 0) ||
            (pipeline->connector == SH_OR && shell->status == 0)) {
            sh_signals_check(shell);
            continue;
        }
        (void)run_pipeline(shell, pipeline);
        sh_signals_check(shell);
        /* A depth limit abandons the whole top-level command, then clears. */
        if (shell->aborting && shell->exec_depth == 0) {
            shell->aborting = 0;
            shell->status = 1;
        }
    }
    return shell->status;
}
