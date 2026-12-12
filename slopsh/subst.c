#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * `$(...)` runs its body in a forked copy of the shell with stdout on a pipe.
 * The output becomes part of the word with trailing newlines removed; it is
 * never split into fields or re-parsed, and pathname expansion treats it as
 * quoted text.
 */

/* Runs in the child. Functions defined in the body refer to its own source. */
static int run_body(struct sh_state *shell, const char *inner)
{
    struct sh_syntax_error error;
    struct sh_pipeline *list;
    struct sh_source *source = sh_source_new(inner, strlen(inner));

    shell->interactive = 0;
    shell->exiting = 0;
    shell->loop_depth = 0;
    if (source == NULL) {
        (void)fprintf(stderr, "slopsh: command substitution: %s\n", strerror(errno));
        return 1;
    }
    /* The body was validated while the enclosing command was parsed. */
    if (sh_parse_substitution(source->text, &source->arena, &list, &error) < 0) {
        (void)fprintf(stderr, "slopsh: command substitution: %s\n", error.message);
        return 2;
    }
    /* An empty body (or only comments) runs nothing and succeeds. */
    if (list == NULL)
        return 0;
    sh_current_source = source;
    return sh_execute(shell, list);
}

static int collect(int fd, struct sh_space *space, const char **problem)
{
    char chunk[4096];

    for (;;) {
        ssize_t count = read(fd, chunk, sizeof chunk);
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0) {
            *problem = strerror(errno);
            return -1;
        }
        if (count == 0)
            return 0;
        if (memchr(chunk, '\0', (size_t)count) != NULL) {
            *problem = "output contains a NUL byte";
            return -1;
        }
        if ((size_t)count > space->remaining) {
            *problem = strerror(E2BIG);
            return -1;
        }
        memcpy(space->next, chunk, (size_t)count);
        space->next += count;
        space->remaining -= (size_t)count;
    }
}

int sh_substitute(struct sh_state *shell, const char *inner, struct sh_space *space)
{
    int output[2];

    if (sh_pipe(output) < 0) {
        (void)fprintf(stderr, "slopsh: command substitution: pipe: %s\n", strerror(errno));
        return -1;
    }
    /* Not a job: it stays in the shell's process group (D-030). */
    struct sh_launch launch = {0, 0, 0, 0, 0};
    pid_t pid = sh_fork(shell, &launch);
    if (pid < 0) {
        (void)sh_close(output[0]);
        (void)sh_close(output[1]);
        return -1;
    }
    if (pid == 0) {
        if (sh_dup(output[1], 1) < 0) {
            (void)fprintf(stderr, "slopsh: command substitution: %s\n", strerror(errno));
            _exit(1);
        }
        if (sh_close(output[0]) < 0 || sh_close(output[1]) < 0)
            _exit(1);
        sh_child_exit(shell, run_body(shell, inner));
    }

    char *start = space->next;
    const char *problem = NULL;
    int failed = sh_close(output[1]) < 0;
    if (collect(output[0], space, &problem) < 0)
        failed = 1;
    /* Closing first lets a child still writing see EPIPE instead of blocking. */
    if (sh_close(output[0]) < 0)
        failed = 1;
    int status = sh_wait(pid);
    if (problem != NULL)
        (void)fprintf(stderr, "slopsh: command substitution: %s\n", problem);
    if (failed)
        return -1;
    while (space->next > start && space->next[-1] == '\n') {
        space->next--;
        space->remaining++;
    }
    shell->substitution_ran = 1;
    shell->substitution_status = status;
    return 0;
}
