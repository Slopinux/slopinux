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

    if (restore && sh_save_fds(redirects, count, saved) < 0) {
        if (abort_on_failure)
            shell->exiting = 1;
        return 1;
    }
    int status = 1;
    if (sh_apply_redirects(shell, redirects, count, space) == 0)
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
    return status;
}

static int change_assignment(struct sh_state *shell, char *assignment)
{
    char *equals = strchr(assignment, '=');
    if (equals == NULL) {              /* the parser only marks NAME=... words */
        (void)fprintf(stderr, "slopsh: %s: not an assignment\n", assignment);
        return 1;
    }
    *equals = '\0';
    if (sh_setvar(shell, assignment, equals + 1, 0) < 0) {
        (void)fprintf(stderr, "slopsh: %s: %s\n", assignment, strerror(errno));
        return 1;
    }
    return 0;
}

struct simple {
    const struct sh_command *command;
    struct sh_space *space;
    char **argv;
};

static int run_assignments(struct sh_state *shell, const void *data)
{
    const struct simple *simple = data;
    for (size_t i = 0; i < simple->command->word_count; i++) {
        char *assignment = sh_expand(&simple->command->words[i], shell, simple->space);
        if (assignment == NULL)
            return 1;
        int status = change_assignment(shell, assignment);
        if (status != 0)
            return status;
    }
    /* With no command name, the last command substitution sets the status. */
    return shell->substitution_ran ? shell->substitution_status : 0;
}

static int run_builtin(struct sh_state *shell, const void *data)
{
    const struct simple *simple = data;
    int status = 0;
    (void)sh_builtin(shell, simple->argv, &status);
    return status;
}

static int run_function(struct sh_state *shell, const void *data)
{
    const struct simple *simple = data;
    return sh_call_function(shell, sh_find_function(shell, simple->argv[0]), simple->argv);
}

static int run_external(struct sh_state *shell, char **argv, const struct sh_command *command,
                        struct sh_space *space)
{
    if (sh_apply_redirects(shell, command->redirects, command->redirect_count, space) < 0)
        return 1;
    const char *path = sh_getvar(shell, "PATH");
    return sh_exec(argv, path == NULL ? "/bin:/usr/bin" : path);
}

static int execute_simple(struct sh_state *shell, const struct sh_command *command, int child)
{
    char **argv = argv_buffer;
    size_t argc = 0;
    struct sh_space space = {arguments, SH_ARGUMENT_BYTES};
    struct simple simple = {command, &space, argv};

    shell->substitution_ran = 0;
    for (size_t i = 0; !command->assignments_only && i < command->word_count; i++) {
        if (sh_expand_fields(&command->words[i], shell, &space, argv, &argc, SH_ARGS_MAX) < 0)
            return 1;
    }
    argv[argc] = NULL;

    const struct sh_redirect *redirects = command->redirects;
    size_t count = command->redirect_count;
    if (argc == 0)
        return sh_with_redirects(shell, redirects, count, &space, child, 0,
                                 run_assignments, &simple);
    enum sh_builtin_kind builtin = sh_builtin_kind(argv[0]);
    if (builtin == SH_SPECIAL_BUILTIN)
        return sh_with_redirects(shell, redirects, count, &space, child, 1,
                                 run_builtin, &simple);
    if (sh_find_function(shell, argv[0]) != NULL)
        return sh_with_redirects(shell, redirects, count, &space, child, 0,
                                 run_function, &simple);
    if (builtin == SH_REGULAR_BUILTIN)
        return sh_with_redirects(shell, redirects, count, &space, child, 0,
                                 run_builtin, &simple);
    if (child)
        return run_external(shell, argv, command, &space);

    pid_t pid = fork();
    if (pid < 0) {
        (void)fprintf(stderr, "slopsh: fork: %s\n", strerror(errno));
        return 1;
    }
    if (pid == 0)
        _exit(run_external(shell, argv, command, &space));
    return sh_wait(pid);
}

int sh_execute_command(struct sh_state *shell, const struct sh_command *command, int child)
{
    if (command->kind == SH_SIMPLE)
        return execute_simple(shell, command, child);
    if (command->kind == SH_FUNCTION)
        return sh_define_function(shell, command, sh_current_source);
    return sh_execute_compound(shell, command, child);
}

int sh_execute(struct sh_state *shell, const struct sh_pipeline *list)
{
    for (const struct sh_pipeline *pipeline = list; pipeline != NULL && !sh_unwinding(shell);
         pipeline = pipeline->next) {
        /* `&&` and `||` have equal precedence and group left to right. */
        if ((pipeline->connector == SH_AND && shell->status != 0) ||
            (pipeline->connector == SH_OR && shell->status == 0))
            continue;
        int status = sh_execute_pipeline(shell, pipeline);
        shell->status = pipeline->negated ? status == 0 : status;
        /* A depth limit abandons the whole top-level command, then clears. */
        if (shell->aborting && shell->exec_depth == 0) {
            shell->aborting = 0;
            shell->status = 1;
        }
    }
    return shell->status;
}
