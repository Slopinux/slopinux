#include "shell.h"

#include <stdlib.h>
#include <string.h>

struct sh_variable {
    struct sh_variable *next;
    char *name;
    char *value;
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

int sh_setvar(struct sh_state *shell, const char *name, const char *value, int exported)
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

int sh_unsetvar(struct sh_state *shell, const char *name)
{
    if (unsetenv(name) < 0)
        return -1;
    remove_local(find_local(shell, name));
    return 0;
}

void sh_freevars(struct sh_state *shell)
{
    while (shell->locals != NULL)
        remove_local(&shell->locals);
}
