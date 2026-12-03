#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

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

static int simple_command(struct sh_state *shell, char **argv)
{
    if (strcmp(argv[0], ":") == 0)
        return 0;
    if (strcmp(argv[0], "exit") == 0)
        return shell_exit(shell, argv);

    int exported = strcmp(argv[0], "export") == 0;
    int unset = strcmp(argv[0], "unset") == 0;
    if (exported || unset) {
        if (argv[1] == NULL) {
            (void)fprintf(stderr, "slopsh: usage: %s NAME%s ...\n",
                          argv[0], exported ? "[=VALUE]" : "");
            return 2;
        }
        for (size_t i = 1; argv[i] != NULL; i++) {
            int status = change_variable(shell, argv[i], exported, unset);
            if (status != 0)
                return status;
        }
        return 0;
    }

    const char *path = sh_getvar(shell, "PATH");
    return sh_run(argv, path == NULL ? "/bin:/usr/bin" : path);
}

static int execute_command(struct sh_state *shell, const struct sh_list *list,
                           const struct sh_command *command, char *arguments)
{
    char *argv[SH_WORDS_MAX + 1];
    size_t available = SH_ARGUMENT_BYTES;

    for (size_t i = 0; i < command->word_count; i++) {
        const struct sh_word *word = &list->words[command->first_word + i];
        argv[i] = arguments;
        if (sh_expand(word, shell, &arguments, &available) < 0) {
            (void)fprintf(stderr, "slopsh: word expansion: %s\n", strerror(errno));
            return 1;
        }
        if (command->assignments_only) {
            int status = change_variable(shell, argv[i], 0, 0);
            if (status != 0)
                return status;
        }
    }
    argv[command->word_count] = NULL;
    return command->assignments_only ? 0 : simple_command(shell, argv);
}

int sh_execute(struct sh_state *shell, const struct sh_list *list, char *arguments)
{
    for (size_t i = 0; i < list->command_count && !shell->exiting; i++)
        shell->status = execute_command(shell, list, &list->commands[i], arguments);
    return shell->status;
}
