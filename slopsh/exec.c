#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Execution of compound commands (POSIX XCU 2.9.4). */

/* After a loop body: returns 1 if the loop must stop. */
static int leave_loop(struct sh_state *shell)
{
    if (shell->exiting || shell->returning || shell->aborting || shell->interrupted)
        return 1;
    if (shell->breaking > 0) {
        shell->breaking--;
        return 1;
    }
    shell->continuing = 0;
    return 0;
}

/* `set -e` does not apply while a condition runs (XCU 2.8.1). */
static int run_condition(struct sh_state *shell, const struct sh_command *command)
{
    shell->errexit_ignored++;
    int status = sh_execute(shell, command->condition);
    shell->errexit_ignored--;
    return status;
}

static int run_if(struct sh_state *shell, const struct sh_command *command)
{
    int condition = run_condition(shell, command);
    if (sh_unwinding(shell))
        return condition;
    if (condition == 0)
        return sh_execute(shell, command->body);
    if (command->else_body != NULL)
        return sh_execute(shell, command->else_body);
    return 0;
}

static int run_while(struct sh_state *shell, const struct sh_command *command)
{
    int status = 0;

    shell->loop_depth++;
    for (;;) {
        int condition = run_condition(shell, command);
        if (sh_unwinding(shell)) {
            /* An error, `return` or `exit` in the condition: its status is the
             * loop's, not the last body's (PR #33 review). */
            status = condition;
            if (leave_loop(shell))
                break;
            continue;
        }
        if ((condition == 0) != (command->kind == SH_WHILE))
            break;
        status = sh_execute(shell, command->body);
        if (leave_loop(shell))
            break;
    }
    shell->loop_depth--;
    return status;
}

/* The `for` words are copied out of the shared argument buffer, which the
 * body's commands reuse. */
static char **for_values(struct sh_state *shell, const struct sh_command *command,
                         size_t *count)
{
    static char *expanded[SH_ARGS_MAX + 1];
    char **source = shell->positionals;
    size_t total = 0;

    *count = shell->positional_count;
    if (command->has_in) {
        struct sh_space space = {sh_arguments(), SH_ARGUMENT_BYTES};
        *count = 0;
        for (size_t i = 1; i < command->word_count; i++) {
            if (sh_expand_fields(&command->words[i], shell, &space, expanded, count,
                                 SH_ARGS_MAX) < 0)
                return NULL;
        }
        source = expanded;
    }
    for (size_t i = 0; i < *count; i++)
        total += strlen(source[i]) + 1;
    char **values = malloc((*count + 1) * sizeof *values + total);
    if (values == NULL) {
        (void)fprintf(stderr, "slopsh: for: %s\n", strerror(errno));
        return NULL;
    }
    char *text = (char *)(values + *count + 1);
    for (size_t i = 0; i < *count; i++) {
        size_t length = strlen(source[i]) + 1;
        values[i] = memcpy(text, source[i], length);
        text += length;
    }
    values[*count] = NULL;
    return values;
}

static int run_for(struct sh_state *shell, const struct sh_command *command)
{
    const struct sh_word *word = &command->words[0];
    size_t count;
    int status = 0;

    char **values = for_values(shell, command, &count);
    if (values == NULL)
        return 1;
    char *name = malloc(word->length + 1);
    if (name == NULL) {
        (void)fprintf(stderr, "slopsh: for: %s\n", strerror(errno));
        free(values);
        return 1;
    }
    memcpy(name, word->text, word->length);
    name[word->length] = '\0';
    shell->loop_depth++;
    for (size_t i = 0; i < count; i++) {
        int result = sh_setvar(shell, name, values[i], 0);
        if (result < 0) {
            if (result == SH_VAR_READONLY)
                status = sh_assignment_error(shell);
            else {
                (void)fprintf(stderr, "slopsh: %s: %s\n", name, strerror(errno));
                status = 1;
            }
            break;
        }
        status = sh_execute(shell, command->body);
        if (leave_loop(shell))
            break;
    }
    shell->loop_depth--;
    free(name);
    free(values);
    return status;
}

static int run_case(struct sh_state *shell, const struct sh_command *command)
{
    struct sh_space space = {sh_arguments(), SH_ARGUMENT_BYTES};
    char *subject = sh_expand(&command->words[0], shell, &space);
    if (subject == NULL)
        return 1;
    struct sh_space after_subject = space;

    for (const struct sh_case_item *item = command->items; item != NULL; item = item->next) {
        for (size_t i = 0; i < item->pattern_count; i++) {
            space = after_subject;
            char *pattern = sh_expand_pattern(&item->patterns[i], shell, &space);
            if (pattern == NULL)
                return 1;
            if (sh_match(pattern, subject))
                return item->body == NULL ? 0 : sh_execute(shell, item->body);
        }
    }
    return 0;
}

static int run_body(struct sh_state *shell, const void *data)
{
    const struct sh_command *command = data;

    switch (command->kind) {
    case SH_IF:
        return run_if(shell, command);
    case SH_WHILE:
    case SH_UNTIL:
        return run_while(shell, command);
    case SH_FOR:
        return run_for(shell, command);
    case SH_CASE:
        return run_case(shell, command);
    default:                           /* SH_GROUP, SH_SUBSHELL */
        return sh_execute(shell, command->body);
    }
}

/* A subshell runs in a forked copy: nothing it changes reaches the shell. */
static int run_subshell(struct sh_state *shell, const struct sh_command *command)
{
    struct sh_space space = {sh_arguments(), SH_ARGUMENT_BYTES};

    shell->interactive = 0;
    shell->loop_depth = 0;
    int status = sh_with_redirects(shell, command->redirects, command->redirect_count,
                                   &space, 1, 0, run_body, command);
    return status;
}

static int execute_compound(struct sh_state *shell, const struct sh_command *command,
                            int child)
{
    if (command->kind == SH_SUBSHELL) {
        if (child)
            return run_subshell(shell, command);
        struct sh_launch launch = {0, 1, 0, 1, 0};
        pid_t pid = sh_fork(shell, &launch);
        if (pid < 0)
            return 1;
        if (pid == 0)
            sh_child_exit(shell, run_subshell(shell, command));
        return sh_wait_foreground(shell, &pid, 1, launch.pgid);
    }
    struct sh_space space = {sh_arguments(), SH_ARGUMENT_BYTES};
    return sh_with_redirects(shell, command->redirects, command->redirect_count, &space,
                             child, 0, run_body, command);
}

/* One budget covers nested compound commands and function calls, so any mix of
 * them stops with an error before the stack runs out (D-028). */
int sh_execute_compound(struct sh_state *shell, const struct sh_command *command, int child)
{
    if (shell->exec_depth == SH_EXEC_DEPTH_MAX) {
        (void)fputs("slopsh: commands nested too deeply\n", stderr);
        shell->aborting = 1;
        return 1;
    }
    shell->exec_depth++;
    int status = execute_compound(shell, command, child);
    shell->exec_depth--;
    return status;
}
