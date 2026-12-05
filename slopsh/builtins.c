#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Special builtins (POSIX XCU 2.14) are found before functions; a redirection
 * error on one stops a non-interactive shell. `cd`, `local`, `true`, `false`,
 * `test` and `[` (D-029), `jobs`, `fg`, `bg` and `wait` (D-030), `command`
 * (D-034), and `read`, `umask` and `getopts` (D-039) are regular builtins, found
 * after functions. `exec` and `command` are run by eval.c, which owns the
 * descriptors and prefix assignments they change.
 */

static int change_variable(struct sh_state *shell, char *arg, int exported, int unset)
{
    char *equals = unset ? NULL : strchr(arg, '=');
    if (equals != NULL)
        *equals = '\0';
    if (!sh_valid_name(arg)) {
        (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", arg);
        return 2;
    }
    int result;
    if (unset)
        result = sh_unsetvar(shell, arg);
    else if (equals == NULL)
        result = sh_export_variable(shell, arg);
    else
        result = sh_setvar(shell, arg, equals + 1, exported);
    if (result == SH_VAR_READONLY)
        return 1;
    if (result < 0) {
        (void)fprintf(stderr, "slopsh: %s: %s\n", arg, strerror(errno));
        return 1;
    }
    return 0;
}

static int variables(struct sh_state *shell, char **argv)
{
    int exported = strcmp(argv[0], "export") == 0;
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

long sh_operand(char **argv, long fallback, long minimum, long maximum)
{
    if (argv[1] == NULL)
        return fallback;
    if (argv[2] != NULL || argv[1][0] == '\0')
        return -1;
    long value = 0;
    for (const char *digit = argv[1]; *digit != '\0'; digit++) {
        if (*digit < '0' || *digit > '9')
            return -1;
        value = value * 10 + (*digit - '0');
        if (value > maximum)
            return -1;
    }
    return value < minimum ? -1 : value;
}

static int shell_exit(struct sh_state *shell, char **argv)
{
    long status = sh_operand(argv, shell->status, 0, 255);
    if (status < 0) {
        (void)fprintf(stderr, "slopsh: usage: %s [0..255]\n",
                      argv[0] != NULL ? argv[0] : "exit");
        if (!shell->interactive)
            shell->exiting = 1;
        return 2;
    }
    shell->exiting = 1;
    return (int)status;
}

static int shell_return(struct sh_state *shell, char **argv)
{
    if (shell->frame == NULL && shell->dot_depth == 0) {
        (void)fputs("slopsh: return: not in a function or . file\n", stderr);
        return 1;
    }
    long status = sh_operand(argv, shell->status, 0, 255);
    if (status < 0) {
        (void)fputs("slopsh: usage: return [0..255]\n", stderr);
        status = 2;
    }
    shell->returning = 1;
    return (int)status;
}

/* `break [n]` leaves n loops; `continue [n]` leaves n - 1 and continues the next. */
static int loop_control(struct sh_state *shell, char **argv)
{
    int is_break = strcmp(argv[0], "break") == 0;
    if (shell->loop_depth == 0) {
        (void)fprintf(stderr, "slopsh: %s: not in a loop\n", argv[0]);
        return 1;
    }
    long count = sh_operand(argv, 1, 1, 1000000);
    if (count < 0) {
        (void)fprintf(stderr, "slopsh: usage: %s [1..]\n", argv[0]);
        return 2;
    }
    if ((unsigned long)count > shell->loop_depth)
        count = (long)shell->loop_depth;
    shell->breaking = (unsigned)count - !is_break;
    shell->continuing = !is_break;
    return 0;
}

/* Physical directories: PWD is the result of getcwd after chdir. */
static int change_directory(struct sh_state *shell, char **argv)
{
    char previous[4096];
    char current[4096];
    const char *target = argv[1];
    int print = 0;

    if (argv[1] != NULL && argv[2] != NULL) {
        (void)fputs("slopsh: usage: cd [DIRECTORY | -]\n", stderr);
        return 2;
    }
    if (target == NULL) {
        target = sh_getvar(shell, "HOME");
        if (target == NULL || *target == '\0') {
            (void)fputs("slopsh: cd: HOME is not set\n", stderr);
            return 1;
        }
    } else if (strcmp(target, "-") == 0) {
        target = sh_getvar(shell, "OLDPWD");
        if (target == NULL || *target == '\0') {
            (void)fputs("slopsh: cd: OLDPWD is not set\n", stderr);
            return 1;
        }
        print = 1;
    }
    const char *pwd = sh_getvar(shell, "PWD");
    if (pwd != NULL && strlen(pwd) < sizeof previous)
        strcpy(previous, pwd);
    else if (getcwd(previous, sizeof previous) == NULL)
        previous[0] = '\0';
    if (chdir(target) < 0) {
        (void)fprintf(stderr, "slopsh: cd: %s: %s\n", target, strerror(errno));
        return 1;
    }
    if (getcwd(current, sizeof current) == NULL) {
        (void)fprintf(stderr, "slopsh: cd: getcwd: %s\n", strerror(errno));
        return 1;
    }
    int result = previous[0] == '\0' ? 0 : sh_setvar(shell, "OLDPWD", previous, 0);
    if (result == 0)
        result = sh_setvar(shell, "PWD", current, 0);
    if (result < 0) {
        if (result != SH_VAR_READONLY)
            (void)fprintf(stderr, "slopsh: cd: %s\n", strerror(errno));
        return 1;
    }
    if (print && printf("%s\n", current) < 0)
        return 1;
    return 0;
}

static const struct {
    const char *name;
    enum sh_builtin_kind kind;
} builtins[] = {
    {":", SH_SPECIAL_BUILTIN}, {"break", SH_SPECIAL_BUILTIN},
    {"continue", SH_SPECIAL_BUILTIN}, {"exit", SH_SPECIAL_BUILTIN},
    {"logout", SH_SPECIAL_BUILTIN},
    {"export", SH_SPECIAL_BUILTIN}, {"return", SH_SPECIAL_BUILTIN},
    {"unset", SH_SPECIAL_BUILTIN}, {"trap", SH_SPECIAL_BUILTIN},
    {"readonly", SH_SPECIAL_BUILTIN}, {"exec", SH_SPECIAL_BUILTIN},
    {"set", SH_SPECIAL_BUILTIN}, {"shift", SH_SPECIAL_BUILTIN},
    {"eval", SH_SPECIAL_BUILTIN}, {".", SH_SPECIAL_BUILTIN},
    {"times", SH_SPECIAL_BUILTIN},
    {"command", SH_REGULAR_BUILTIN}, {"read", SH_REGULAR_BUILTIN},
    {"umask", SH_REGULAR_BUILTIN}, {"getopts", SH_REGULAR_BUILTIN},
    {"cd", SH_REGULAR_BUILTIN}, {"jobs", SH_REGULAR_BUILTIN}, {"fg", SH_REGULAR_BUILTIN},
    {"bg", SH_REGULAR_BUILTIN}, {"wait", SH_REGULAR_BUILTIN},
    {"local", SH_REGULAR_BUILTIN}, {"true", SH_REGULAR_BUILTIN},
    {"false", SH_REGULAR_BUILTIN}, {"test", SH_REGULAR_BUILTIN},
    {"[", SH_REGULAR_BUILTIN}
};

enum sh_builtin_kind sh_builtin_kind(const char *name)
{
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        if (strcmp(builtins[i].name, name) == 0)
            return builtins[i].kind;
    }
    return SH_NOT_BUILTIN;
}

/* Returns 0 if argv[0] is not a builtin; otherwise runs it and sets *status. */
int sh_builtin(struct sh_state *shell, char **argv, int *status)
{
    const char *name = argv[0];

    if (strcmp(name, ":") == 0)
        *status = 0;
    else if (strcmp(name, "exit") == 0 || strcmp(name, "logout") == 0)
        *status = shell_exit(shell, argv);
    else if (strcmp(name, "export") == 0 || strcmp(name, "unset") == 0)
        *status = variables(shell, argv);
    else if (strcmp(name, "return") == 0)
        *status = shell_return(shell, argv);
    else if (strcmp(name, "break") == 0 || strcmp(name, "continue") == 0)
        *status = loop_control(shell, argv);
    else if (strcmp(name, "cd") == 0)
        *status = change_directory(shell, argv);
    else if (strcmp(name, "local") == 0)
        *status = sh_local(shell, argv);
    else if (strcmp(name, "trap") == 0)
        *status = sh_trap(shell, argv);
    else if (strcmp(name, "readonly") == 0)
        *status = sh_readonly(shell, argv);
    else if (strcmp(name, "set") == 0)
        *status = sh_set(shell, argv);
    else if (strcmp(name, "shift") == 0)
        *status = sh_shift(shell, argv);
    else if (strcmp(name, "eval") == 0)
        *status = sh_eval(shell, argv);
    else if (strcmp(name, ".") == 0)
        *status = sh_dot(shell, argv);
    else if (strcmp(name, "times") == 0)
        *status = sh_times(argv);
    else if (strcmp(name, "read") == 0)
        *status = sh_read(shell, argv);
    else if (strcmp(name, "umask") == 0)
        *status = sh_umask(argv);
    else if (strcmp(name, "getopts") == 0)
        *status = sh_getopts(shell, argv);
    else if (strcmp(name, "jobs") == 0)
        *status = sh_jobs(shell, argv);
    else if (strcmp(name, "fg") == 0)
        *status = sh_fg(shell, argv);
    else if (strcmp(name, "bg") == 0)
        *status = sh_bg(shell, argv);
    else if (strcmp(name, "wait") == 0)
        *status = sh_wait_builtin(shell, argv);
    else if (strcmp(name, "true") == 0)
        *status = 0;
    else if (strcmp(name, "false") == 0)
        *status = 1;
    else if (strcmp(name, "test") == 0 || strcmp(name, "[") == 0)
        *status = sh_test(argv);
    else
        return 0;
    /* Builtins write through stdio; flush before the descriptors are restored. */
    if (fflush(stdout) == EOF && *status == 0)
        *status = 1;
    return 1;
}
