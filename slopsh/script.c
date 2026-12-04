#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/times.h>
#include <unistd.h>

/*
 * The special builtins that change what the shell is running: `set` (options,
 * operands and the variable listing), `shift`, `eval`, `.` and `times` (XCU 2.15).
 */

int sh_syntax_error_status(struct sh_state *shell)
{
    if (!shell->interactive)
        shell->exiting = 1;
    return 2;
}

/* Replaces $1... with copies of `values`, kept until replaced or until the
 * function call that set them returns. */
static int set_positionals(struct sh_state *shell, char **values)
{
    size_t count = 0;
    size_t total = 0;
    while (values[count] != NULL)
        total += strlen(values[count++]) + 1;
    char **block = malloc((count + 1) * sizeof *block + total);
    if (block == NULL) {
        (void)fprintf(stderr, "slopsh: set: %s\n", strerror(errno));
        return 1;
    }
    char *text = (char *)(block + count + 1);
    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(values[i]) + 1;
        block[i] = memcpy(text, values[i], length);
        text += length;
    }
    block[count] = NULL;
    free(shell->positional_block);
    shell->positional_block = block;
    shell->positionals = block;
    shell->positional_count = count;
    return 0;
}

/*
 * `set` lists the variables. `set [-+abCefhmnuvx] [-+o NAME]... [--] [ARG...]`
 * changes options, then, if ARG or `--` is given, the positional parameters.
 * `set -o` and `set +o` alone list the options; `set -` ends the options and
 * turns -v and -x off (XCU, obsolescent but required).
 */
int sh_set(struct sh_state *shell, char **argv)
{
    char **arg = argv + 1;
    int replace = 0;

    if (*arg == NULL)
        return sh_list_variables(shell);
    for (; *arg != NULL && ((*arg)[0] == '-' || (*arg)[0] == '+'); arg++) {
        int on = (*arg)[0] == '-';
        if (strcmp(*arg, "--") == 0) {
            arg++;
            replace = 1;
            break;
        }
        if (strcmp(*arg, "-") == 0) {
            sh_options &= ~(unsigned)(SH_OPT_VERBOSE | SH_OPT_XTRACE);
            arg++;
            break;
        }
        if ((*arg)[1] == '\0') {
            (void)fputs("slopsh: usage: set [-+abCefhmnuvx] [-+o NAME] [--] [ARG ...]\n",
                        stderr);
            return 2;
        }
        for (const char *letter = *arg + 1; *letter != '\0'; letter++) {
            int status;
            if (*letter == 'o') {
                if (arg[1] == NULL) {
                    if (letter[1] != '\0' || arg - argv != 1) {
                        (void)fputs("slopsh: set: -o needs an option name\n", stderr);
                        return 2;
                    }
                    return sh_option_list(!on);
                }
                if (letter[1] != '\0') {
                    (void)fputs("slopsh: set: -o must end a group of option letters\n",
                                stderr);
                    return 2;
                }
                status = sh_option_name(shell, *++arg, on);
                if (status != 0)
                    return status;
                break;
            }
            status = sh_option_letter(shell, *letter, on);
            if (status != 0)
                return status;
        }
    }
    if (*arg == NULL && !replace)
        return 0;
    return set_positionals(shell, arg);
}

/* `shift [N]` drops the first N (default 1) positional parameters. */
int sh_shift(struct sh_state *shell, char **argv)
{
    long count = sh_operand(argv, 1, 0, 1000000000L);
    if (count < 0) {
        (void)fputs("slopsh: usage: shift [0..]\n", stderr);
        return 2;
    }
    if ((size_t)count > shell->positional_count) {
        (void)fprintf(stderr, "slopsh: shift: %ld: there are only %zu positional "
                      "parameters\n", count, shell->positional_count);
        return 1;
    }
    shell->positionals += count;
    shell->positional_count -= (size_t)count;
    return 0;
}

static int too_deep(struct sh_state *shell, const char *name)
{
    (void)fprintf(stderr, "slopsh: %s: nested too deeply\n", name);
    shell->aborting = 1;
    return 1;
}

/* `eval ARG...` joins its arguments with spaces and runs the result as commands
 * in the current shell. */
int sh_eval(struct sh_state *shell, char **argv)
{
    size_t total = 0;
    for (size_t i = 1; argv[i] != NULL; i++)
        total += strlen(argv[i]) + 1;
    if (total == 0)
        return 0;
    if (shell->exec_depth == SH_EXEC_DEPTH_MAX)
        return too_deep(shell, "eval");
    char *text = malloc(total);
    if (text == NULL) {
        (void)fprintf(stderr, "slopsh: eval: %s\n", strerror(errno));
        return 1;
    }
    char *end = text;
    for (size_t i = 1; argv[i] != NULL; i++) {
        size_t length = strlen(argv[i]);
        memcpy(end, argv[i], length);
        end += length;
        *end++ = ' ';
    }
    end[-1] = '\0';
    struct sh_source *source = sh_source_new(text, total - 1);
    free(text);
    if (source == NULL) {
        (void)fprintf(stderr, "slopsh: eval: %s\n", strerror(errno));
        return 1;
    }
    struct sh_syntax_error error = {0};
    struct sh_pipeline *list;
    int status = 0;
    if (sh_parse(source->text, &source->arena, &list, &error) < 0) {
        (void)fprintf(stderr, "slopsh: eval: %s\n", error.message);
        status = sh_syntax_error_status(shell);
    } else if (list != NULL) {
        struct sh_source *outer = sh_current_source;
        sh_current_source = source;
        shell->exec_depth++;
        status = sh_execute(shell, list);
        shell->exec_depth--;
        sh_current_source = outer;
    }
    sh_source_release(source);
    return status;
}

/* `. FILE` reads and runs FILE in the current shell; a FILE without a slash is
 * searched for in PATH. `return` ends it. */
int sh_dot(struct sh_state *shell, char **argv)
{
    char **operand = argv + 1;
    if (*operand != NULL && strcmp(*operand, "--") == 0)
        operand++;
    if (*operand == NULL || operand[1] != NULL) {
        (void)fputs("slopsh: usage: . FILE\n", stderr);
        return 2;
    }
    if (shell->dot_depth == SH_DOT_DEPTH_MAX || shell->exec_depth == SH_EXEC_DEPTH_MAX)
        return too_deep(shell, ".");

    char file[4096];
    const char *path = sh_getvar(shell, "PATH");
    if (sh_find_file(*operand, path == NULL ? SH_DEFAULT_PATH : path, R_OK,
                     file, sizeof file) < 0) {
        (void)fprintf(stderr, "slopsh: .: %s: not found\n", *operand);
        return 1;
    }
    struct sh_input *input = calloc(1, sizeof *input);
    char *label = strdup(file);        /* argv is reused by the commands it runs */
    int fd = -1;
    if (input != NULL && label != NULL) {
        fd = open(file, O_RDONLY | O_CLOEXEC);
        if (fd >= 0)
            fd = sh_move_fd(fd, SH_FD_MAX + 1);
    }
    if (fd < 0) {
        (void)fprintf(stderr, "slopsh: .: %s: %s\n", file, strerror(errno));
        free(input);
        free(label);
        return 1;
    }
    *input = (struct sh_input){.shell = shell, .label = label, .fd = fd};
    shell->dot_depth++;
    shell->exec_depth++;
    int status = sh_run_input(input, shell);
    if (!input->set_status)
        status = 0;                    /* a file with no commands gives 0 */
    shell->exec_depth--;
    shell->dot_depth--;
    shell->returning = 0;              /* `return` ended this file only */
    if (close(fd) < 0) {
        (void)fprintf(stderr, "slopsh: .: %s: close: %s\n", label, strerror(errno));
        if (status == 0)
            status = 1;
    }
    free(label);
    free(input);
    return status;
}

static int print_time(clock_t ticks, char end)
{
    long minutes = (long)ticks / (SLOP_CLOCK_TICKS * 60);
    long rest = (long)ticks % (SLOP_CLOCK_TICKS * 60);
    /* POSIX's "%dm%fs", exactly: ticks are hundredths of a second. */
    return printf("%ldm%ld.%02ld0000s%c", minutes, rest / SLOP_CLOCK_TICKS,
                  rest % SLOP_CLOCK_TICKS, end) < 0 ? -1 : 0;
}

/* `times` prints the user and system time of the shell, then of its children. */
int sh_times(char **argv)
{
    struct tms times_now;
    if (argv[1] != NULL) {
        (void)fputs("slopsh: usage: times\n", stderr);
        return 2;
    }
    if (times(&times_now) == -1) {
        (void)fprintf(stderr, "slopsh: times: %s\n", strerror(errno));
        return 1;
    }
    if (print_time(times_now.tms_utime, ' ') < 0 || print_time(times_now.tms_stime, '\n') < 0 ||
        print_time(times_now.tms_cutime, ' ') < 0 || print_time(times_now.tms_cstime, '\n') < 0)
        return 1;
    return 0;
}
