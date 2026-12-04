#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The XCU utilities Slopsh runs as regular builtins because they change the
 * shell itself (D-039): `read` sets variables, `umask` the file-mode mask,
 * `getopts` OPTIND and OPTARG.
 */

enum { READ_MAX = 1 << 20 };           /* the longest line `read` accepts */

/* Assigns one variable; 0, or 2 after reporting (XCU: >1 is an error). */
static int assign(struct sh_state *shell, const char *name, const char *value)
{
    int result = sh_setvar(shell, name, value, 0);
    if (result == SH_VAR_READONLY)
        return 2;
    if (result < 0) {
        (void)fprintf(stderr, "slopsh: %s: %s\n", name, strerror(errno));
        return 2;
    }
    return 0;
}

struct line {
    char *text;
    unsigned char *escaped;            /* per byte: protected by a backslash */
    size_t length;
    size_t capacity;
};

/* Keeps one spare byte after the text, so the text can always be terminated in
 * place (PR #36 review). */
static int line_add(struct line *line, char c, int escaped)
{
    if (line->length + 1 >= line->capacity) {
        if (line->capacity >= READ_MAX) {
            errno = E2BIG;
            return -1;
        }
        size_t capacity = line->capacity == 0 ? 256 : line->capacity * 2;
        char *text = realloc(line->text, capacity);
        if (text == NULL)
            return -1;
        line->text = text;
        unsigned char *flags = realloc(line->escaped, capacity);
        if (flags == NULL)
            return -1;
        line->escaped = flags;
        line->capacity = capacity;
    }
    line->text[line->length] = c;
    line->escaped[line->length++] = (unsigned char)escaped;
    return 0;
}

/* One byte from fd 0: 1, 0 at end of file, -1 on error, or SH_INPUT_INTERRUPTED.
 * Byte by byte, so a later command still sees the rest of the input. */
static int read_byte(struct sh_state *shell, char *byte)
{
    if (shell->interactive) {
        int ready = sh_await_input(shell, NULL);
        if (ready != 1)
            return ready == 0 ? 0 : SH_INPUT_INTERRUPTED;
    }
    ssize_t count;
    do {
        count = read(0, byte, 1);
    } while (count < 0 && errno == EINTR);
    return (int)count;
}

static int blank(const struct line *line, size_t i)
{
    char c = line->text[i];
    return !line->escaped[i] && (c == ' ' || c == '\t' || c == '\n');
}

/*
 * `read [-r] [-d DELIM] NAME...` reads one line (up to DELIM, a newline by
 * default; `-d ''` is NUL). Without -r a backslash protects the next byte and a
 * backslash-newline continues the line. The line is split at unprotected blanks
 * (space, tab, newline; Slopsh has no IFS, D-027): each NAME but the last gets one
 * field, the last gets the rest of the line without its trailing blanks, and
 * NAMEs left over are set empty. Status 0, 1 at end of file (the partial line is
 * still assigned), 2 on an error.
 */
int sh_read(struct sh_state *shell, char **argv)
{
    int raw = 0;
    char delimiter = '\n';
    char **arg = argv + 1;

    for (; *arg != NULL && (*arg)[0] == '-' && (*arg)[1] != '\0'; arg++) {
        if (strcmp(*arg, "--") == 0) {
            arg++;
            break;
        }
        for (const char *option = *arg + 1; *option != '\0'; option++) {
            if (*option == 'r') {
                raw = 1;
            } else if (*option == 'd') {
                const char *value = option[1] != '\0' ? option + 1 : *++arg;
                if (value == NULL || strlen(value) > 1)
                    goto usage;
                delimiter = value[0];
                break;
            } else {
                goto usage;
            }
        }
    }
    if (*arg == NULL)
        goto usage;
    for (char **name = arg; *name != NULL; name++) {
        if (!sh_valid_name(*name)) {
            (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", *name);
            return 2;
        }
    }

    struct line line = {0};
    int status = 0;
    int ended = 0;
    while (!ended) {
        char c;
        int got = read_byte(shell, &c);
        if (got == SH_INPUT_INTERRUPTED)
            goto interrupted;
        if (got < 0) {
            (void)fprintf(stderr, "slopsh: read: %s\n", strerror(errno));
            status = 2;
            break;
        }
        if (got == 0) {
            status = 1;
            break;
        }
        if (c == delimiter) {
            ended = 1;
            continue;
        }
        if (c == '\0')
            continue;                  /* NUL cannot be in a variable */
        int escaped = 0;
        if (c == '\\' && !raw) {
            got = read_byte(shell, &c);
            if (got == SH_INPUT_INTERRUPTED)
                goto interrupted;       /* the same for both reads (PR #36 review) */
            if (got <= 0) {
                status = got == 0 ? 1 : 2;
                break;
            }
            /* As outside an escape (PR #36 review): backslash-newline continues the
             * line whatever the delimiter, and NUL cannot be in a variable. */
            if (c == '\n' || c == '\0')
                continue;
            escaped = 1;
        }
        if (line_add(&line, c, escaped) < 0) {
            (void)fprintf(stderr, "slopsh: read: %s\n",
                          errno == E2BIG ? "line too long" : strerror(errno));
            status = 2;
            break;
        }
    }
    if (status == 2) {
        free(line.text);
        free(line.escaped);
        return 2;
    }

    size_t i = 0;
    for (; *arg != NULL; arg++) {
        while (i < line.length && blank(&line, i))
            i++;
        size_t start = i;
        size_t end;
        if (arg[1] == NULL) {
            end = line.length;
            while (end > start && blank(&line, end - 1))
                end--;
        } else {
            while (i < line.length && !blank(&line, i))
                i++;
            end = i;
        }
        int result;
        if (line.text == NULL) {
            result = assign(shell, *arg, "");
        } else {
            char saved = line.text[end];   /* end <= length < capacity */
            line.text[end] = '\0';
            result = assign(shell, *arg, line.text + start);
            line.text[end] = saved;
        }
        if (result != 0) {
            status = result;
            break;
        }
    }
    free(line.text);
    free(line.escaped);
    return status;

interrupted:                           /* Ctrl-C at the prompt: cancel the command line */
    free(line.text);
    free(line.escaped);
    shell->interrupted = 1;
    return 128 + 2;

usage:
    (void)fputs("slopsh: usage: read [-r] [-d DELIM] NAME ...\n", stderr);
    return 2;
}

static void print_symbolic(mode_t allowed)
{
    const char *names = "ugo";
    for (int who = 0; who < 3; who++) {
        mode_t bits = allowed >> (6 - 3 * who);
        (void)printf("%s%c=%s%s%s", who > 0 ? "," : "", names[who],
                     bits & 4 ? "r" : "", bits & 2 ? "w" : "", bits & 1 ? "x" : "");
    }
    (void)putchar('\n');
}

/* A permission class of `allowed` copied to all three classes (g=u). */
static mode_t copied(mode_t allowed, char from)
{
    int shift = from == 'u' ? 6 : from == 'g' ? 3 : 0;
    mode_t bits = (allowed >> shift) & 7;
    return (mode_t)(bits << 6 | bits << 3 | bits);
}

/* Symbolic mode (as for chmod) applied to the allowed bits, the complement of the
 * mask. -1 if `text` is not one. */
static int symbolic(const char *text, mode_t *allowed)
{
    const char *p = text;
    do {
        mode_t who = 0;
        for (; *p != '\0' && strchr("ugoa", *p) != NULL; p++)
            who |= *p == 'u' ? 0700 : *p == 'g' ? 0070 : *p == 'o' ? 0007 : 0777;
        if (who == 0)
            who = 0777;
        if (*p == '\0' || strchr("+-=", *p) == NULL)
            return -1;
        while (*p != '\0' && strchr("+-=", *p) != NULL) {
            char op = *p++;
            mode_t bits = 0;
            if (*p != '\0' && strchr("ugo", *p) != NULL) {
                bits = copied(*allowed, *p++);
            } else {
                for (; *p != '\0' && strchr("rwxXst", *p) != NULL; p++)
                    bits |= *p == 'r' ? 0444 : *p == 'w' ? 0222
                        : *p == 'x' || *p == 'X' ? 0111 : 0;   /* s, t: no mask bits */
            }
            bits &= who;
            if (op == '+')
                *allowed |= bits;
            else if (op == '-')
                *allowed &= ~bits;
            else
                *allowed = (*allowed & ~who) | bits;
        }
    } while (*p == ',' && *++p != '\0');
    return *p == '\0' ? 0 : -1;
}

/* `umask [-S] [MASK]`: prints the mask (octal, or symbolic with -S) or sets it
 * from an octal number or a symbolic mode. */
int sh_umask(char **argv)
{
    char **arg = argv + 1;
    int symbolic_output = 0;
    if (*arg != NULL && strcmp(*arg, "-S") == 0) {
        symbolic_output = 1;
        arg++;
    } else if (*arg != NULL && strcmp(*arg, "--") == 0) {
        arg++;
    }
    if (*arg != NULL && (arg[1] != NULL || ((*arg)[0] == '-' && (*arg)[1] != '\0'))) {
        (void)fputs("slopsh: usage: umask [-S] [MASK]\n", stderr);
        return 2;
    }
    mode_t mask = umask(0);
    (void)umask(mask);
    if (*arg == NULL) {
        if (symbolic_output)
            print_symbolic(~mask & 0777);
        else
            (void)printf("%04o\n", (unsigned)mask);
        return 0;
    }
    const char *text = *arg;
    mode_t value = 0;
    int octal = text[0] != '\0';
    for (const char *p = text; *p != '\0' && octal; p++) {
        octal = *p >= '0' && *p <= '7';
        value = value * 8 + (mode_t)(*p - '0');
        if (value > 0777)
            octal = 0;
    }
    if (!octal) {
        mode_t allowed = ~mask & 0777;
        if (text[0] >= '0' && text[0] <= '9') {
            (void)fprintf(stderr, "slopsh: umask: %s: invalid mask\n", text);
            return 1;
        }
        if (symbolic(text, &allowed) < 0) {
            (void)fprintf(stderr, "slopsh: umask: %s: invalid mode\n", text);
            return 1;
        }
        value = ~allowed & 0777;
    }
    (void)umask(value);
    return 0;
}

/* Where getopts is inside a word of grouped options (-abc). Any assignment to
 * OPTIND by the script resets it (sh_getopts_reset, PR #36 review). */
static size_t option_offset;

void sh_getopts_reset(void)
{
    option_offset = 0;
}

/* `getopts OPTSTRING NAME [ARG...]` (XCU): the next option of ARG..., or of the
 * positional parameters. */
int sh_getopts(struct sh_state *shell, char **argv)
{
    if (argv[1] == NULL || argv[2] == NULL) {
        (void)fputs("slopsh: usage: getopts OPTSTRING NAME [ARG ...]\n", stderr);
        return 2;
    }
    const char *optstring = argv[1];
    const char *name = argv[2];
    if (!sh_valid_name(name)) {
        (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", name);
        return 2;
    }
    char **args = argv[3] != NULL ? argv + 3 : shell->positionals;
    size_t count = 0;
    if (argv[3] != NULL)
        while (args[count] != NULL)
            count++;
    else
        count = shell->positional_count;

    const char *text = sh_getvar(shell, "OPTIND");
    long index = 0;
    for (const char *p = text == NULL ? "1" : text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9' || index > 1000000000L) {
            index = 0;
            break;
        }
        index = index * 10 + (*p - '0');
    }
    if (index < 1) {
        (void)fprintf(stderr, "slopsh: getopts: OPTIND: invalid value\n");
        return 2;
    }

    int silent = optstring[0] == ':';
    char letter[2] = {0, 0};
    const char *result = "?";
    const char *argument = NULL;       /* OPTARG; NULL unsets it */
    int status = 0;
    size_t i = (size_t)index - 1;
    const char *word = i < count ? args[i] : NULL;
    /* A place remembered for another word (other arguments) is not used. */
    if (option_offset != 0 && (word == NULL || word[0] != '-' ||
                               option_offset >= strlen(word)))
        option_offset = 0;

    if (option_offset == 0 && (word == NULL || word[0] != '-' || word[1] == '\0' ||
                               strcmp(word, "--") == 0)) {
        if (word != NULL && strcmp(word, "--") == 0)
            index++;
        status = 1;                    /* no more options */
    } else {
        if (option_offset == 0)
            option_offset = 1;
        letter[0] = word[option_offset++];
        const char *spec = letter[0] == ':' ? NULL : strchr(optstring + silent, letter[0]);
        if (spec == NULL) {
            if (silent)
                argument = letter;
            else
                (void)fprintf(stderr, "slopsh: getopts: illegal option -- %c\n", letter[0]);
        } else if (spec[1] == ':') {
            if (word[option_offset] != '\0') {
                argument = word + option_offset;
                result = letter;
            } else if (i + 1 < count) {
                argument = args[i + 1];
                index++;
                result = letter;
            } else if (silent) {
                result = ":";
                argument = letter;
            } else {
                (void)fprintf(stderr, "slopsh: getopts: option requires an argument -- %c\n",
                              letter[0]);
            }
            option_offset = 0;
            index++;
        } else {
            result = letter;
        }
        if (option_offset != 0 && word[option_offset] == '\0') {
            option_offset = 0;
            index++;
        }
    }

    char number[32];
    (void)snprintf(number, sizeof number, "%ld", index);
    size_t offset = option_offset;
    int error = assign(shell, "OPTIND", number);
    option_offset = offset;            /* getopts' own update is not a reset */
    if (error == 0)
        error = assign(shell, name, result);
    if (error == 0) {
        int unset = argument == NULL ? sh_unsetvar(shell, "OPTARG") : 0;
        if (unset == SH_VAR_READONLY)
            error = 2;
        else if (argument != NULL)
            error = assign(shell, "OPTARG", argument);
    }
    return error != 0 ? error : status;
}
