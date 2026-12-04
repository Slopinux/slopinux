#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(FILE *stream)
{
    (void)fputs("usage: slopsh [-c command [name [arg ...]] | [--] script [arg ...]]\n",
                stream);
}

int main(int argc, char **argv)
{
    struct sh_state shell = {.name = argc > 0 ? argv[0] : "slopsh"};
    struct sh_input input = {.shell = &shell, .label = "stdin", .top_level = 1};
    const char *script = NULL;
    int first_arg = 1;

    if (argc > 1 && strcmp(argv[1], "-c") == 0 && argc > 2) {
        input.text = argv[2];
        input.label = "-c";
        first_arg = 3;
        if (first_arg < argc)
            shell.name = argv[first_arg++];
    } else if (argc > 1 && strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    } else if (argc > 1 && strcmp(argv[1], "--version") == 0) {
        return puts("Slopsh (language version 1)") == EOF ? 1 : 0;
    } else {
        int end_options = argc > 1 && strcmp(argv[1], "--") == 0;
        if (end_options)
            first_arg++;
        if (first_arg < argc) {
            script = argv[first_arg++];
            if (!end_options && script[0] == '-') {
                usage(stderr);
                return 2;
            }
        } else {
            shell.interactive = sh_is_terminal(0) && sh_is_terminal(2);
        }
    }

    shell.pid = getpid();
    if (shell.pid < 0) {
        (void)fprintf(stderr, "slopsh: getpid: %s\n", strerror(errno));
        return 1;
    }
    if (sh_signals_init(shell.interactive) < 0)
        return 1;
    sh_jobs_init(&shell);
    if (script != NULL) {
        input.label = script;
        input.fd = open(script, O_RDONLY | O_CLOEXEC);
        if (input.fd >= 0)
            input.fd = sh_move_fd(input.fd, SH_FD_MAX + 1);
        if (input.fd < 0) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", input.label, strerror(errno));
            return 1;
        }
        shell.name = script;
    }
    if (first_arg < argc) {
        shell.positionals = argv + first_arg;
        shell.positional_count = (size_t)(argc - first_arg);
    }
    int status = sh_signals_exit(&shell, sh_run_input(&input, &shell));
    sh_jobs_finish();
    if (input.fd != 0 && close(input.fd) < 0) {
        (void)fprintf(stderr, "slopsh: %s: close: %s\n", input.label, strerror(errno));
        if (status == 0)
            status = 1;
    }
    sh_free_functions(&shell);
    sh_freevars(&shell);
    free(shell.positional_block);
    return status;
}
