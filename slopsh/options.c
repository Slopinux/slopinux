#include "shell.h"

#include <stdio.h>
#include <string.h>

/*
 * Shell options (`set -e`, `set -o pipefail`, `slopsh -x script`; XCU 2.15 `set`,
 * D-036). The options are a process-wide bit set: the shell has one state, and a
 * forked subshell inherits a copy.
 */

unsigned sh_options;

static const struct {
    char letter;                       /* '\0': only a -o name */
    const char *name;
    unsigned bit;
} options[] = {
    {'a', "allexport", SH_OPT_ALLEXPORT}, {'e', "errexit", SH_OPT_ERREXIT},
    {'\0', "ignoreeof", SH_OPT_IGNOREEOF}, {'m', "monitor", SH_OPT_MONITOR},
    {'C', "noclobber", SH_OPT_NOCLOBBER}, {'n', "noexec", SH_OPT_NOEXEC},
    {'f', "noglob", SH_OPT_NOGLOB}, {'\0', "nolog", SH_OPT_NOLOG},
    {'b', "notify", SH_OPT_NOTIFY}, {'u', "nounset", SH_OPT_NOUNSET},
    {'\0', "pipefail", SH_OPT_PIPEFAIL}, {'v', "verbose", SH_OPT_VERBOSE},
    {'\0', "vi", SH_OPT_VI}, {'x', "xtrace", SH_OPT_XTRACE},
    {'h', NULL, SH_OPT_HASHALL}
};

enum { OPTION_COUNT = sizeof options / sizeof options[0] };

/* The letters of `$-`, in this order. */
static const char dash_letters[] = "abCefhmnuvx";

static int apply(struct sh_state *shell, unsigned bit, int on, const char *spelling)
{
    if (bit == SH_OPT_VI && on) {
        (void)fprintf(stderr, "slopsh: %s: vi editing is not implemented yet "
                      "(Stage 5 #8)\n", spelling);
        return 2;
    }
    if (bit == SH_OPT_MONITOR)
        return sh_jobs_monitor(shell, on) < 0 ? 1 : 0;
    if (on)
        sh_options |= bit;
    else
        sh_options &= ~bit;
    return 0;
}

int sh_option_letter(struct sh_state *shell, char letter, int on)
{
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        if (options[i].letter == letter && letter != '\0') {
            char spelling[3] = {on ? '-' : '+', letter, '\0'};
            return apply(shell, options[i].bit, on, spelling);
        }
    }
    (void)fprintf(stderr, "slopsh: %c%c: unknown option\n", on ? '-' : '+', letter);
    return 2;
}

int sh_option_name(struct sh_state *shell, const char *name, int on)
{
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        if (options[i].name != NULL && strcmp(options[i].name, name) == 0)
            return apply(shell, options[i].bit, on, name);
    }
    (void)fprintf(stderr, "slopsh: %s: unknown option name\n", name);
    return 2;
}

/* `set -o` prints "name on|off"; `set +o` prints commands that restore them. */
int sh_option_list(int restorable)
{
    for (size_t i = 0; i < OPTION_COUNT; i++) {
        if (options[i].name == NULL)
            continue;
        int on = (sh_options & options[i].bit) != 0;
        int written = restorable
            ? printf("set %co %s\n", on ? '-' : '+', options[i].name)
            : printf("%-11s %s\n", options[i].name, on ? "on" : "off");
        if (written < 0)
            return 1;
    }
    return 0;
}

/* `$-`: the letters of the options that are on, then `i` in an interactive shell. */
void sh_option_dash(const struct sh_state *shell, char *buffer)
{
    char *out = buffer;
    for (const char *letter = dash_letters; *letter != '\0'; letter++) {
        for (size_t i = 0; i < OPTION_COUNT; i++) {
            if (options[i].letter == *letter && (sh_options & options[i].bit))
                *out++ = *letter;
        }
    }
    if (shell->interactive)
        *out++ = 'i';
    *out = '\0';
}
