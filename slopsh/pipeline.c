#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void connect_pipeline(int input_fd, const int output[2])
{
    if ((input_fd >= 0 && sh_dup(input_fd, 0) < 0) ||
        (output[1] >= 0 && sh_dup(output[1], 1) < 0)) {
        (void)fprintf(stderr, "slopsh: connect pipe: %s\n", strerror(errno));
        _exit(1);
    }
    if ((input_fd >= 0 && sh_close(input_fd) < 0) ||
        (output[0] >= 0 && sh_close(output[0]) < 0) ||
        (output[1] >= 0 && sh_close(output[1]) < 0))
        _exit(1);
}

static void await_start(const int gate[2])
{
    char start;
    ssize_t result;

    if (sh_close(gate[1]) < 0)
        _exit(1);
    do {
        result = read(gate[0], &start, 1);
    } while (result < 0 && errno == EINTR);
    if (result < 0)
        (void)fprintf(stderr, "slopsh: read pipeline start: %s\n", strerror(errno));
    if (sh_close(gate[0]) < 0 || result != 1)
        _exit(1);
}

/* A byte per stage releases the entire pipeline atomically (fits in PIPE_BUF).
 * Leaving the parent's read end open through the write avoids SIGPIPE here. */
static int release_pipeline(int fd, size_t count)
{
    static const char start[SH_WORDS_MAX] = {0};
    ssize_t result;
    do {
        result = write(fd, start, count);
    } while (result < 0 && errno == EINTR);
    if (result == (ssize_t)count)
        return 0;
    (void)fprintf(stderr, "slopsh: start pipeline: %s\n",
                  result < 0 ? strerror(errno) : "short write");
    return -1;
}

/* Not inlined, so a single command's frame does not carry the stage arrays
 * through nested execution. */
__attribute__((noinline))
static int run_stages(struct sh_state *shell, const struct sh_pipeline *pipeline)
{
    const struct sh_command *command = pipeline->first;

    int gate[2];
    if (sh_pipe(gate) < 0) {
        (void)fprintf(stderr, "slopsh: pipeline start pipe: %s\n", strerror(errno));
        return 1;
    }
    pid_t children[SH_WORDS_MAX];
    size_t started = 0;
    struct sh_launch launch = {0, 1, 0, 1, 0};   /* every stage joins the first's group */
    int input_fd = -1;
    int failed = 0;

    for (size_t i = 0; i < pipeline->command_count; i++, command = command->next) {
        int output[2] = {-1, -1};
        if (i + 1 < pipeline->command_count && sh_pipe(output) < 0) {
            (void)fprintf(stderr, "slopsh: pipe: %s\n", strerror(errno));
            failed = 1;
            break;
        }
        pid_t pid = sh_fork(shell, &launch);
        if (pid == 0) {
            await_start(gate);
            connect_pipeline(input_fd, output);
            /* Each stage is a child: a loop or function in it cannot break,
             * continue or return into the shell. */
            shell->interactive = 0;
            shell->loop_depth = 0;
            sh_child_exit(shell, sh_execute_command(shell, command, 1));
        }
        if (pid < 0) {
            failed = 1;
        } else {
            children[started++] = pid;
        }
        if (input_fd >= 0 && sh_close(input_fd) < 0)
            failed = 1;
        input_fd = output[0];
        if (output[1] >= 0 && sh_close(output[1]) < 0)
            failed = 1;
        if (failed)
            break;
    }

    if (input_fd >= 0 && sh_close(input_fd) < 0)
        failed = 1;
    if (!failed && release_pipeline(gate[1], started) < 0)
        failed = 1;
    /* On setup failure, the children see EOF and exit before running commands. */
    if (sh_close(gate[1]) < 0)
        failed = 1;
    if (sh_close(gate[0]) < 0)
        failed = 1;
    int status = sh_wait_foreground(shell, children, started, launch.pgid);
    return failed ? 1 : status;
}

int sh_execute_pipeline(struct sh_state *shell, const struct sh_pipeline *pipeline)
{
    if (pipeline->command_count == 1)
        return sh_execute_command(shell, pipeline->first, 0);
    return run_stages(shell, pipeline);
}
