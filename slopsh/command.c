#include "shell.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/*
 * `command -v NAME...` prints how each NAME would be found, in execution order:
 * reserved word, special builtin, function, regular builtin, then a program found
 * through PATH (its path name). `command -V` says the same in a sentence. A name
 * found nowhere gives status 1; with -V it is also reported.
 */

static const char *const reserved_words[] = {
    "!", "{", "}", "case", "do", "done", "elif", "else", "esac", "fi", "for", "if",
    "in", "then", "until", "while"
};

static int reserved(const char *name)
{
    for (size_t i = 0; i < sizeof reserved_words / sizeof reserved_words[0]; i++) {
        if (strcmp(reserved_words[i], name) == 0)
            return 1;
    }
    return 0;
}

int sh_describe(struct sh_state *shell, char **names, int verbose, const char *path)
{
    char file[4096];
    int status = 0;

    if (path == NULL) {
        path = sh_getvar(shell, "PATH");
        if (path == NULL)
            path = SH_DEFAULT_PATH;
    }
    for (; *names != NULL; names++) {
        const char *name = *names;
        enum sh_builtin_kind builtin = sh_builtin_kind(name);
        const char *kind = NULL;
        const char *found = name;
        int written;

        if (reserved(name))
            kind = "a reserved word";
        else if (builtin == SH_SPECIAL_BUILTIN)
            kind = "a special shell builtin";
        else if (sh_find_function(shell, name) != NULL)
            kind = "a function";
        else if (builtin == SH_REGULAR_BUILTIN)
            kind = "a shell builtin";
        else if (name[0] != '\0' && sh_find_file(name, path, X_OK, file, sizeof file) == 0)
            found = file;
        else {
            if (verbose)
                (void)fprintf(stderr, "slopsh: command: %s: not found\n", name);
            status = 1;
            continue;
        }
        if (!verbose)
            written = printf("%s\n", found);
        else if (kind != NULL)
            written = printf("%s is %s\n", name, kind);
        else
            written = printf("%s is %s\n", name, found);
        if (written < 0)
            return 1;
    }
    return status;
}
