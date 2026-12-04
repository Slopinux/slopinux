#include "editor.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { CONFIG_MAX = 4096 };

const char *sh_editor_home(const struct sh_state *shell)
{
    const char *home = sh_getvar(shell, "HOME");
    struct stat info;
    if (home == NULL || home[0] != '/' || stat(home, &info) < 0 ||
        !S_ISDIR(info.st_mode) || info.st_uid != getuid() || (info.st_mode & 0022) != 0)
        return NULL;
    return home;
}

static char *trim(char *text)
{
    while (*text == ' ' || *text == '\t' || *text == '\r')
        text++;
    char *end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = '\0';
    return text;
}

static int parse_line(char *line, struct sh_editor_config *config)
{
    char *comment = strchr(line, '#');
    if (comment != NULL)
        *comment = '\0';
    line = trim(line);
    if (*line == '\0')
        return 0;
    char *equals = strchr(line, '=');
    if (equals == NULL)
        return -1;
    *equals = '\0';
    const char *key = trim(line);
    const char *value = trim(equals + 1);
    int on = strcmp(value, "on") == 0;
    if (!on && strcmp(value, "off") != 0)
        return -1;
    if (strcmp(key, "highlight") == 0)
        config->highlight = on;
    else if (strcmp(key, "suggestions") == 0)
        config->suggestions = on;
    else
        return -1;
    return 0;
}

/* Bound the read itself as well as st_size: another writer may grow the file. */
static ssize_t read_config(int fd, char bytes[CONFIG_MAX + 1])
{
    size_t length = 0;
    while (length < CONFIG_MAX + 1) {
        ssize_t result = read(fd, bytes + length, CONFIG_MAX + 1 - length);
        if (result < 0 && errno == EINTR)
            continue;
        if (result < 0)
            return -1;
        if (result == 0)
            break;
        length += (size_t)result;
    }
    return (ssize_t)length;
}

static void ignore_untrusted(void)
{
    (void)fputs("slopsh: .slopsh.conf: ignored: not a singly linked regular file owned by "
                "you without group or world write permission; using defaults\n", stderr);
}

void sh_editor_config_load(struct sh_editor_config *config, const char *home)
{
    *config = (struct sh_editor_config){.highlight = 1, .suggestions = 1};
    if (home == NULL)
        return;
    char path[4096];
    int n = snprintf(path, sizeof path, "%s/.slopsh.conf", home);
    if (n < 0 || (size_t)n >= sizeof path)
        return;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        /* A missing file is the normal case; anything else should not be silent. */
        if (errno == ELOOP)
            ignore_untrusted();
        else if (errno != ENOENT)
            (void)fprintf(stderr, "slopsh: .slopsh.conf: %s; using defaults\n", strerror(errno));
        return;
    }
    struct stat info;
    char bytes[CONFIG_MAX + 1];
    ssize_t length = -1;
    int trusted = 0;
    if (fstat(fd, &info) < 0) {
        (void)fprintf(stderr, "slopsh: .slopsh.conf: %s; using defaults\n", strerror(errno));
    } else {
        trusted = S_ISREG(info.st_mode) && info.st_nlink == 1 &&
            info.st_uid == getuid() && (info.st_mode & 0022) == 0;
        if (!trusted)
            ignore_untrusted();
        else
            length = info.st_size > CONFIG_MAX ? CONFIG_MAX + 1 : read_config(fd, bytes);
    }
    if (close(fd) < 0 || length < 0) {
        if (trusted)
            (void)fputs("slopsh: .slopsh.conf: read error; using defaults\n", stderr);
        return;
    }
    if (length > CONFIG_MAX || memchr(bytes, '\0', (size_t)length) != NULL) {
        (void)fputs("slopsh: .slopsh.conf: too large or contains NUL; using defaults\n", stderr);
        return;
    }

    struct sh_editor_config parsed = *config;
    bytes[length] = '\0';
    char *line = bytes;
    for (size_t number = 1; line != NULL; number++) {
        char *next = strchr(line, '\n');
        if (next != NULL)
            *next++ = '\0';
        if (parse_line(line, &parsed) < 0) {
            (void)fprintf(stderr, "slopsh: .slopsh.conf:%zu: invalid setting; using defaults\n",
                          number);
            return;
        }
        line = next;
    }
    *config = parsed;
}
