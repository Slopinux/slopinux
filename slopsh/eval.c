#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int valid_name(const char *name)
{
    if (!sh_name_start(*name++))
        return 0;
    while (*name != '\0') {
        if (!sh_name_char(*name++))
            return 0;
    }
    return 1;
}

static int change_variable(struct sh_state *shell, char *arg, int exported, int unset)
{
    char *equals = unset ? NULL : strchr(arg, '=');
    if (equals != NULL)
        *equals = '\0';
    if (!valid_name(arg)) {
        (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", arg);
        return 2;
    }
    const char *value = equals == NULL ? sh_getvar(shell, arg) : equals + 1;
    if (value == NULL)
        value = "";
    int result = unset ? sh_unsetvar(shell, arg) : sh_setvar(shell, arg, value, exported);
    if (result < 0) {
        (void)fprintf(stderr, "slopsh: %s: %s\n", arg, strerror(errno));
        return 1;
    }
    return 0;
}

static int shell_exit(struct sh_state *shell, char **argv)
{
    int status = shell->status;

    if (argv[1] != NULL) {
        const char *number = argv[1];
        status = 0;
        if (argv[2] != NULL || *number == '\0')
            goto invalid;
        for (; *number != '\0'; number++) {
            if (*number < '0' || *number > '9')
                goto invalid;
            status = status * 10 + (*number - '0');
            if (status > 255)
                goto invalid;
        }
    }
    shell->exiting = 1;
    return status;

invalid:
    (void)fputs("slopsh: usage: exit [0..255]\n", stderr);
    if (!shell->interactive)
        shell->exiting = 1;
    return 2;
}

enum builtin { NONE, NOOP, EXIT, EXPORT, UNSET };

static enum builtin builtin_for(const char *name)
{
    if (name == NULL || strcmp(name, ":") == 0)
        return NOOP;
    if (strcmp(name, "exit") == 0)
        return EXIT;
    if (strcmp(name, "export") == 0)
        return EXPORT;
    if (strcmp(name, "unset") == 0)
        return UNSET;
    return NONE;
}

static int run_builtin(struct sh_state *shell, enum builtin builtin, char **argv)
{
    if (builtin == NOOP)
        return 0;
    if (builtin == EXIT)
        return shell_exit(shell, argv);

    int exported = builtin == EXPORT;
    if (argv[1] == NULL) {
        (void)fprintf(stderr, "slopsh: usage: %s NAME%s ...\n",
                      argv[0], exported ? "[=VALUE]" : "");
        return 2;
    }
    for (size_t i = 1; argv[i] != NULL; i++) {
        int status = change_variable(shell, argv[i], exported, !exported);
        if (status != 0)
            return status;
    }
    return 0;
}

static int run_assignments(struct sh_state *shell, const struct sh_word *words,
                           size_t count, struct sh_space *space)
{
    for (size_t i = 0; i < count; i++) {
        char *assignment = sh_expand(&words[i], shell, space);
        if (assignment == NULL)
            return 1;
        int status = change_variable(shell, assignment, 0, 0);
        if (status != 0)
            return status;
    }
    return 0;
}

static int apply_redirects(struct sh_state *shell, const struct sh_redirect *redirects,
                           size_t count, struct sh_space *space)
{
    for (size_t i = 0; i < count; i++) {
        char *operand = sh_expand(&redirects[i].operand, shell, space);
        if (operand == NULL || sh_apply_redirect(&redirects[i], operand) < 0)
            return -1;
    }
    return 0;
}

static int run_external(struct sh_state *shell, char **argv, const struct sh_redirect *redirects,
                        size_t count, struct sh_space *space)
{
    if (apply_redirects(shell, redirects, count, space) < 0)
        return 1;
    const char *path = sh_getvar(shell, "PATH");
    return sh_exec(argv, path == NULL ? "/bin:/usr/bin" : path);
}

int sh_execute_command(struct sh_state *shell, const struct sh_list *list,
                       const struct sh_command *command, char *arguments, int child)
{
    static char *argv[SH_ARGS_MAX + 1];
    size_t argc = 0;
    struct sh_space space = {arguments, SH_ARGUMENT_BYTES};
    const struct sh_word *words = list->words + command->first_word;
    const struct sh_redirect *redirects = list->redirects + command->first_redirect;
    size_t count = command->redirect_count;

    shell->substitution_ran = 0;
    for (size_t i = 0; !command->assignments_only && i < command->word_count; i++) {
        if (sh_expand_fields(&words[i], shell, &space, argv, &argc, SH_ARGS_MAX) < 0)
            return 1;
    }
    argv[argc] = NULL;
    enum builtin builtin = builtin_for(argv[0]);
    if (builtin == NONE) {
        if (child)
            return run_external(shell, argv, redirects, count, &space);
        pid_t pid = fork();
        if (pid < 0) {
            (void)fprintf(stderr, "slopsh: fork: %s\n", strerror(errno));
            return 1;
        }
        if (pid == 0)
            _exit(run_external(shell, argv, redirects, count, &space));
        return sh_wait(pid);
    }

    struct sh_saved_fd saved[SH_FD_MAX + 1];
    int restore = !child && count != 0;
    int abort_on_redirect = !child && !shell->interactive && !command->assignments_only;
    if (restore && sh_save_fds(redirects, count, saved) < 0) {
        if (abort_on_redirect)
            shell->exiting = 1;
        return 1;
    }
    int status = 1;
    if (apply_redirects(shell, redirects, count, &space) == 0) {
        status = command->assignments_only
            ? run_assignments(shell, words, command->word_count, &space)
            : run_builtin(shell, builtin, argv);
        /* With no command name, the last command substitution sets the status. */
        if (status == 0 && command->assignments_only && shell->substitution_ran)
            status = shell->substitution_status;
    } else if (abort_on_redirect) {
        shell->exiting = 1;
    }
    if (restore) {
        enum sh_fd_restore outcome = sh_restore_fds(saved);
        if (outcome == SH_FDS_STANDARD_LOST)
            shell->exiting = 1;
        if (outcome != SH_FDS_RESTORED)
            return 1;
    }
    return status;
}

int sh_execute(struct sh_state *shell, const struct sh_list *list, char *arguments)
{
    for (size_t i = 0; i < list->pipeline_count && !shell->exiting; i++) {
        const struct sh_pipeline *pipeline = &list->pipelines[i];
        /* `&&` and `||` have equal precedence and group left to right. */
        if ((pipeline->connector == SH_AND && shell->status != 0) ||
            (pipeline->connector == SH_OR && shell->status == 0))
            continue;
        shell->status = sh_execute_pipeline(shell, list, pipeline, arguments);
    }
    return shell->status;
}
