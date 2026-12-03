#include "shell.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/*
 * Pathname expansion (POSIX XCU 2.13), byte-wise as in the C locale. In a
 * pattern, `\x` always stands for a literal x; word.c escapes every byte that
 * was quoted or came from an expansion.
 */

enum { PATH_BYTES = 4096 };

struct glob {
    struct sh_space *space;
    char **argv;
    size_t *argc;
    size_t capacity;
    int failed;
    char path[PATH_BYTES];
};

static int in_class(const char *name, size_t length, unsigned char c, int *known)
{
    static const struct {
        const char *name;
        int (*test)(int);
    } classes[] = {
        {"alnum", isalnum}, {"alpha", isalpha}, {"blank", isblank}, {"cntrl", iscntrl},
        {"digit", isdigit}, {"graph", isgraph}, {"lower", islower}, {"print", isprint},
        {"punct", ispunct}, {"space", isspace}, {"upper", isupper}, {"xdigit", isxdigit}
    };

    for (size_t i = 0; i < sizeof classes / sizeof classes[0]; i++) {
        if (strlen(classes[i].name) == length && memcmp(classes[i].name, name, length) == 0) {
            *known = 1;
            return classes[i].test(c) != 0;
        }
    }
    *known = 0;
    return 0;
}

/* p follows '['. Returns the byte after the closing ']', or NULL when the
 * bracket expression is not terminated (then '[' is an ordinary byte). */
static const char *bracket(const char *p, unsigned char c, int *matched)
{
    int negate = *p == '!';
    int found = 0;

    if (negate)
        p++;
    for (int first = 1; first || *p != ']'; first = 0) {
        if (*p == '\0')
            return NULL;
        if (p[0] == '[' && p[1] == ':') {
            const char *end = strstr(p + 2, ":]");
            int known = 0;
            if (end != NULL) {
                int member = in_class(p + 2, (size_t)(end - p - 2), c, &known);
                if (known) {
                    found |= member;
                    p = end + 2;
                    continue;
                }
            }
        }
        if (*p == '\\' && p[1] != '\0')
            p++;
        unsigned char low = (unsigned char)*p++;
        unsigned char high = low;
        if (p[0] == '-' && p[1] != ']' && p[1] != '\0') {
            p++;
            if (*p == '\\' && p[1] != '\0')
                p++;
            high = (unsigned char)*p++;
        }
        if (low <= c && c <= high)
            found = 1;
    }
    *matched = found != negate;
    return p + 1;
}

int sh_match(const char *pattern, const char *name)
{
    const char *star_pattern = NULL;
    const char *star_name = NULL;

    for (;;) {
        if (*pattern == '*') {
            star_pattern = ++pattern;
            star_name = name;
            continue;
        }
        if (*pattern == '\0' && *name == '\0')
            return 1;
        if (*pattern != '\0' && *name != '\0') {
            const char *next = pattern + 1;
            int ok;
            if (*pattern == '?') {
                ok = 1;
            } else if (*pattern == '[') {
                int matched = 0;
                const char *end = bracket(pattern + 1, (unsigned char)*name, &matched);
                ok = end != NULL ? matched : *name == '[';
                if (end != NULL)
                    next = end;
            } else {
                if (pattern[0] == '\\' && pattern[1] != '\0')
                    next = ++pattern + 1;
                ok = *pattern == *name;
            }
            if (ok) {
                pattern = next;
                name++;
                continue;
            }
        }
        if (star_pattern == NULL || *star_name == '\0')
            return 0;
        pattern = star_pattern;
        name = ++star_name;
    }
}

static int has_wildcard(const char *component)
{
    for (; *component != '\0'; component++) {
        if (*component == '\\' && component[1] != '\0')
            component++;
        else if (*component == '*' || *component == '?' || *component == '[')
            return 1;
    }
    return 0;
}

static size_t unescape(const char *component, char *out)
{
    size_t length = 0;
    for (; *component != '\0'; component++) {
        if (*component == '\\' && component[1] != '\0')
            component++;
        out[length++] = *component;
    }
    return length;
}

static size_t unescaped_length(const char *component)
{
    size_t length = 0;
    for (; *component != '\0'; component++, length++) {
        if (*component == '\\' && component[1] != '\0')
            component++;
    }
    return length;
}

static void add_match(struct glob *glob, size_t length)
{
    struct sh_space *space = glob->space;

    if (glob->failed)
        return;
    if (*glob->argc == glob->capacity) {
        (void)fputs("slopsh: word expansion: too many arguments\n", stderr);
        glob->failed = 1;
        return;
    }
    if (length + 1 > space->remaining) {
        (void)fprintf(stderr, "slopsh: word expansion: %s\n", strerror(E2BIG));
        glob->failed = 1;
        return;
    }
    memcpy(space->next, glob->path, length);
    space->next[length] = '\0';
    glob->argv[(*glob->argc)++] = space->next;
    space->next += length + 1;
    space->remaining -= length + 1;
}

static void add_if_exists(struct glob *glob, size_t length)
{
    struct stat status;

    glob->path[length] = '\0';
    if (lstat(length == 0 ? "." : glob->path, &status) == 0)
        add_match(glob, length);
}

/*
 * path[0..length) is a directory prefix, empty or ending in '/'. Each component
 * is matched in place: its terminating '/' is replaced by NUL while it is used.
 * Literal components are appended in a loop, so only wildcard components
 * recurse, and frames hold no buffers.
 */
static void walk(struct glob *glob, size_t length, char *pattern)
{
    for (;;) {
        if (*pattern == '\0') {        /* a pattern ending in '/' */
            add_if_exists(glob, length);
            return;
        }
        char *end = pattern;
        while (*end != '\0' && *end != '/') {
            if (*end == '\\' && end[1] != '\0')
                end++;
            end++;
        }
        char *rest = end;
        while (*rest == '/')
            rest++;
        size_t slashes = (size_t)(rest - end);
        char separator = *end;
        *end = '\0';

        if (!has_wildcard(pattern)) {
            size_t literal_length = unescaped_length(pattern);
            if (length + literal_length + slashes >= sizeof glob->path) {
                *end = separator;
                return;
            }
            length += unescape(pattern, glob->path + length);
            *end = separator;
            if (separator == '\0') {
                add_if_exists(glob, length);
                return;
            }
            memset(glob->path + length, '/', slashes);
            length += slashes;
            pattern = rest;
            continue;
        }

        glob->path[length] = '\0';
        DIR *directory = opendir(length == 0 ? "." : glob->path);
        if (directory != NULL) {
            int explicit_dot = pattern[0] == '.' || (pattern[0] == '\\' && pattern[1] == '.');
            struct dirent *entry;
            while (!glob->failed && (entry = readdir(directory)) != NULL) {
                const char *name = entry->d_name;
                if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
                    continue;
                if ((name[0] == '.' && !explicit_dot) || !sh_match(pattern, name))
                    continue;
                size_t name_length = strlen(name);
                if (length + name_length + slashes >= sizeof glob->path)
                    continue;
                memcpy(glob->path + length, name, name_length);
                if (separator == '\0') {
                    add_match(glob, length + name_length);
                } else {
                    memset(glob->path + length + name_length, '/', slashes);
                    walk(glob, length + name_length + slashes, rest);
                }
            }
            (void)closedir(directory);  /* unreadable or missing: no matches */
        }
        *end = separator;
        return;
    }
}

static void sort(char **items, size_t count)
{
    for (size_t i = 1; i < count; i++) {
        char *item = items[i];
        size_t j = i;
        for (; j > 0 && strcmp(items[j - 1], item) > 0; j--)
            items[j] = items[j - 1];
        items[j] = item;
    }
}

/* Appends the sorted matches to argv; returns their number, or -1 after a diagnostic. */
int sh_glob(char *pattern, struct sh_space *space, char **argv, size_t *argc,
            size_t capacity)
{
    static struct glob glob;
    size_t first = *argc;
    size_t length = 0;

    glob = (struct glob){.space = space, .argv = argv, .argc = argc, .capacity = capacity};
    while (*pattern == '/') {
        if (length < sizeof glob.path - 1)
            glob.path[length++] = '/';
        pattern++;
    }
    walk(&glob, length, pattern);
    if (glob.failed)
        return -1;
    sort(argv + first, *argc - first);
    return (int)(*argc - first);
}
