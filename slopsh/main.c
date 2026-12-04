#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(FILE *stream)
{
    (void)fputs("usage: slopsh [-+abCefhmnuvx] [-+o option] [-c command [name [arg ...]] |\n"
                "              [--] script [arg ...]]\n", stream);
}

int main(int argc, char **argv)
{
    struct sh_state shell = {.name = argc > 0 ? argv[0] : "slopsh"};
    struct sh_input input = {.shell = &shell, .label = "stdin", .top_level = 1};
    const char *script = NULL;
    int first_arg = 1;
    int command_mode = 0;
    int end_options = 0;
    int monitor = -1;                  /* -m or +m given: applied with job control */

    /* XCU: OPTIND is 1 when the shell starts (before options such as -a apply). */
    if (sh_setvar(&shell, "OPTIND", "1", 0) < 0)
        return 1;
    if (argc > 1 && strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "--version") == 0)
        return puts("Slopsh (language version 1)") == EOF ? 1 : 0;
    /* The `set` options, and -c, as invocation options (XCU sh). */
    for (; first_arg < argc && (argv[first_arg][0] == '-' || argv[first_arg][0] == '+') &&
           argv[first_arg][1] != '\0'; first_arg++) {
        if (strcmp(argv[first_arg], "--") == 0) {
            first_arg++;
            end_options = 1;
            break;
        }
        int on = argv[first_arg][0] == '-';
        for (const char *letter = argv[first_arg] + 1; *letter != '\0'; letter++) {
            int status = 0;
            if (*letter == 'c' && on) {
                command_mode = 1;
            } else if (*letter == 'm') {
                monitor = on;
            } else if (*letter == 'o') {
                const char *name = first_arg + 1 < argc ? argv[++first_arg] : NULL;
                if (name == NULL || letter[1] != '\0')
                    status = 2;
                else if (strcmp(name, "monitor") == 0)
                    monitor = on;
                else
                    status = sh_option_name(&shell, name, on);
                if (status == 0)
                    break;
            } else {
                status = sh_option_letter(&shell, *letter, on);
            }
            if (status != 0) {
                usage(stderr);
                return 2;
            }
        }
    }
    if (command_mode) {
        if (first_arg == argc) {
            usage(stderr);
            return 2;
        }
        input.text = argv[first_arg++];
        input.label = "-c";
        if (first_arg < argc)
            shell.name = argv[first_arg++];
    } else if (first_arg < argc) {
        script = argv[first_arg++];
        if (!end_options && strcmp(script, "-") == 0) {
            usage(stderr);
            return 2;
        }
    } else {
        shell.interactive = sh_is_terminal(0) && sh_is_terminal(2);
    }

    shell.pid = getpid();
    if (shell.pid < 0) {
        (void)fprintf(stderr, "slopsh: getpid: %s\n", strerror(errno));
        return 1;
    }
    if (sh_signals_init(shell.interactive) < 0)
        return 1;
    sh_jobs_init(&shell);
    if (monitor >= 0)
        (void)sh_jobs_monitor(&shell, monitor);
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
