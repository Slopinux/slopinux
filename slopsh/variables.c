#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Shell variables live in `locals`; exported ones live only in the environment.
 * `readonly` keeps a separate list of names, so a name can be readonly while
 * unset; such a name can then never be set.
 */

struct sh_variable {
    struct sh_variable *next;
    char *name;
    char *value;
};

struct sh_readonly {
    struct sh_readonly *next;
    char name[];
};

static struct sh_variable **find_local(struct sh_state *shell, const char *name)
{
    struct sh_variable **link = &shell->locals;

    while (*link != NULL && strcmp((*link)->name, name) != 0)
        link = &(*link)->next;
    return link;
}

static void remove_local(struct sh_variable **link)
{
    struct sh_variable *variable = *link;

    if (variable == NULL)
        return;
    *link = variable->next;
    free(variable->name);
    free(variable->value);
    free(variable);
}

const char *sh_getvar(const struct sh_state *shell, const char *name)
{
    for (const struct sh_variable *local = shell->locals; local != NULL; local = local->next) {
        if (strcmp(local->name, name) == 0)
            return local->value;
    }
    return getenv(name);
}

int sh_is_readonly_name(const struct sh_state *shell, const char *name, size_t length)
{
    for (const struct sh_readonly *mark = shell->readonly; mark != NULL; mark = mark->next) {
        if (strncmp(mark->name, name, length) == 0 && mark->name[length] == '\0')
            return 1;
    }
    return 0;
}

int sh_is_readonly(const struct sh_state *shell, const char *name)
{
    return sh_is_readonly_name(shell, name, strlen(name));
}

int sh_readonly_error(const char *name)
{
    (void)fprintf(stderr, "slopsh: %s: readonly variable\n", name);
    return SH_VAR_READONLY;
}

static int set_variable(struct sh_state *shell, const char *name, const char *value,
                        int exported)
{
    struct sh_variable **link = find_local(shell, name);

    if (exported || getenv(name) != NULL) {
        if (setenv(name, value, 1) < 0)
            return -1;
        remove_local(link);
        return 0;
    }
    char *copy = strdup(value);
    if (copy == NULL)
        return -1;
    if (*link == NULL) {
        struct sh_variable *local = malloc(sizeof *local);
        if (local == NULL) {
            free(copy);
            return -1;
        }
        local->name = strdup(name);
        if (local->name == NULL) {
            free(local);
            free(copy);
            return -1;
        }
        local->next = NULL;
        local->value = copy;
        *link = local;
    } else {
        free((*link)->value);
        (*link)->value = copy;
    }
    return 0;
}

static int unset_variable(struct sh_state *shell, const char *name)
{
    if (unsetenv(name) < 0)
        return -1;
    remove_local(find_local(shell, name));
    return 0;
}

int sh_setvar(struct sh_state *shell, const char *name, const char *value, int exported)
{
    if (sh_is_readonly(shell, name))
        return sh_readonly_error(name);
    return set_variable(shell, name, value, exported);
}

int sh_unsetvar(struct sh_state *shell, const char *name)
{
    if (sh_is_readonly(shell, name))
        return sh_readonly_error(name);
    return unset_variable(shell, name);
}

/* `export NAME`: keeps the value (empty if unset), so a readonly name that is set
 * may be exported. */
int sh_export_variable(struct sh_state *shell, const char *name)
{
    const char *value = sh_getvar(shell, name);
    if (value == NULL)
        return sh_setvar(shell, name, "", 1);
    if (getenv(name) == value)
        return 0;
    return set_variable(shell, name, value, 1);
}

int sh_restore_variable(struct sh_state *shell, const char *name, const char *value,
                        int exported)
{
    for (struct sh_readonly **link = &shell->readonly; *link != NULL; link = &(*link)->next) {
        if (strcmp((*link)->name, name) == 0) {
            struct sh_readonly *mark = *link;
            *link = mark->next;
            free(mark);
            break;
        }
    }
    int result = unset_variable(shell, name);
    if (result == 0 && value != NULL)
        result = set_variable(shell, name, value, exported);
    return result;
}

static int mark_readonly(struct sh_state *shell, const char *name)
{
    struct sh_readonly **link = &shell->readonly;

    while (*link != NULL) {
        if (strcmp((*link)->name, name) == 0)
            return 0;
        link = &(*link)->next;
    }
    size_t length = strlen(name) + 1;
    struct sh_readonly *mark = malloc(sizeof *mark + length);
    if (mark == NULL)
        return -1;
    memcpy(mark->name, name, length);
    mark->next = NULL;
    *link = mark;
    return 0;
}

/* Writes `text` in single quotes so the line can be read back by the shell. */
int sh_print_quoted(const char *text)
{
    if (putchar('\'') == EOF)
        return -1;
    for (; *text != '\0'; text++) {
        if (*text == '\'' ? fputs("'\\''", stdout) == EOF : putchar(*text) == EOF)
            return -1;
    }
    return putchar('\'') == EOF ? -1 : 0;
}

static int list_readonly(const struct sh_state *shell)
{
    for (const struct sh_readonly *mark = shell->readonly; mark != NULL; mark = mark->next) {
        const char *value = sh_getvar(shell, mark->name);
        if (printf("readonly %s", mark->name) < 0 ||
            (value != NULL && (putchar('=') == EOF || sh_print_quoted(value) < 0)) ||
            putchar('\n') == EOF)
            return 1;
    }
    return 0;
}

/* `readonly [-p]` lists; `readonly NAME[=VALUE]...` sets and marks each name. */
int sh_readonly(struct sh_state *shell, char **argv)
{
    char **operand = argv + 1;
    if (*operand != NULL && strcmp(*operand, "--") == 0)
        operand++;
    else if (*operand != NULL && strcmp(*operand, "-p") == 0 && operand[1] == NULL)
        return list_readonly(shell);
    if (*operand == NULL)
        return list_readonly(shell);
    for (; *operand != NULL; operand++) {
        char *equals = strchr(*operand, '=');
        if (equals != NULL)
            *equals = '\0';
        if (!sh_valid_name(*operand)) {
            if (equals != NULL)
                *equals = '=';
            if (**operand == '-')
                (void)fputs("slopsh: usage: readonly [-p] [NAME[=VALUE] ...]\n", stderr);
            else
                (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", *operand);
            return 2;
        }
        int result = equals == NULL ? 0 : sh_setvar(shell, *operand, equals + 1, 0);
        if (result == 0)
            result = mark_readonly(shell, *operand);
        if (result == SH_VAR_READONLY)
            return 1;
        if (result < 0) {
            (void)fprintf(stderr, "slopsh: readonly %s: %s\n", *operand, strerror(errno));
            return 1;
        }
    }
    return 0;
}

void sh_freevars(struct sh_state *shell)
{
    while (shell->locals != NULL)
        remove_local(&shell->locals);
    while (shell->readonly != NULL) {
        struct sh_readonly *mark = shell->readonly;
        shell->readonly = mark->next;
        free(mark);
    }
}
