#include "editor.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { CONFIG_MAX = 4096 };
enum { DURATION_MAX_MS = 86400000UL };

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

/*
 * Split a value into unquoted text. A double-quoted value keeps its spaces and a
 * '#' inside the quotes; `\\` and `\"` are the only escapes. An unquoted value
 * ends at '#' and is trimmed. Control bytes are rejected: a prompt template must
 * never inject terminal controls.
 */
static int parse_value(char *text, const char **result)
{
    char *start = text;
    while (*start == ' ' || *start == '\t')
        start++;
    if (*start == '"') {
        char *source = start + 1;
        char *target = start;
        while (*source != '\0' && *source != '"') {
            unsigned char byte = (unsigned char)*source;
            if (byte == '\\') {
                source++;
                if (*source != '\\' && *source != '"')
                    return -1;
                *target++ = *source++;
            } else {
                if (byte < ' ' || byte == 0x7f)
                    return -1;
                *target++ = *source++;
            }
        }
        if (*source != '"')
            return -1;
        source++;
        *target = '\0';
        while (*source == ' ' || *source == '\t' || *source == '\r')
            source++;
        if (*source != '\0' && *source != '#')
            return -1;
        *result = start;
        return 0;
    }
    char *comment = strchr(start, '#');
    if (comment != NULL)
        *comment = '\0';
    char *end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = '\0';
    *result = start;
    return 0;
}

static int on_off(const char *value, int *result)
{
    if (strcmp(value, "on") == 0) {
        *result = 1;
        return 0;
    }
    if (strcmp(value, "off") == 0) {
        *result = 0;
        return 0;
    }
    return -1;
}

static int decimal(const char *value, unsigned long *result)
{
    if (*value == '\0')
        return -1;
    unsigned long number = 0;
    for (const char *p = value; *p != '\0'; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        if (number > 100000000UL)
            return -1;
        number = number * 10 + (unsigned long)(*p - '0');
        if (number > DURATION_MAX_MS)
            return -1;
    }
    *result = number;
    return 0;
}

static int set_template(char *destination, size_t size, const char *value)
{
    size_t length = strlen(value);
    if (length >= size || sh_prompt_template_check(value) < 0)
        return -1;
    memcpy(destination, value, length + 1);
    return 0;
}

static int parse_line(char *line, struct sh_editor_config *config)
{
    line = trim(line);
    if (*line == '\0' || *line == '#')
        return 0;
    char *equals = strchr(line, '=');
    if (equals == NULL)
        return -1;
    *equals = '\0';
    const char *key = trim(line);
    const char *value = NULL;
    if (parse_value(equals + 1, &value) < 0)
        return -1;

    if (strcmp(key, "highlight") == 0)
        return on_off(value, &config->highlight);
    if (strcmp(key, "suggestions") == 0)
        return on_off(value, &config->suggestions);
    if (strcmp(key, "prompt") == 0)
        return set_template(config->prompt, sizeof config->prompt, value);
    if (strcmp(key, "prompt_right") == 0)
        return set_template(config->prompt_right, sizeof config->prompt_right, value);
    if (strcmp(key, "prompt_duration_min_ms") == 0)
        return decimal(value, &config->prompt_duration_min_ms);
    if (strcmp(key, "prompt_status") == 0) {
        if (strcmp(value, "nonzero") == 0)
            config->prompt_status = SH_PROMPT_STATUS_NONZERO;
        else if (strcmp(value, "always") == 0)
            config->prompt_status = SH_PROMPT_STATUS_ALWAYS;
        else if (strcmp(value, "never") == 0)
            config->prompt_status = SH_PROMPT_STATUS_NEVER;
        else
            return -1;
        return 0;
    }
    if (strcmp(key, "prompt_duration") == 0) {
        if (strcmp(value, "on") == 0)
            config->prompt_duration = SH_PROMPT_DURATION_ON;
        else if (strcmp(value, "off") == 0)
            config->prompt_duration = SH_PROMPT_DURATION_OFF;
        else
            return -1;
        return 0;
    }
    if (strcmp(key, "prompt_colors") == 0) {
        if (strcmp(value, "auto") == 0)
            config->prompt_colors = SH_PROMPT_COLORS_AUTO;
        else if (strcmp(value, "on") == 0)
            config->prompt_colors = SH_PROMPT_COLORS_ON;
        else if (strcmp(value, "off") == 0)
            config->prompt_colors = SH_PROMPT_COLORS_OFF;
        else
            return -1;
        return 0;
    }
    return -1;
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
    *config = (struct sh_editor_config){
        .highlight = 1, .suggestions = 1,
        .prompt = "slopsh$ ", .prompt_right = "",
        .prompt_status = SH_PROMPT_STATUS_NONZERO,
        .prompt_duration = SH_PROMPT_DURATION_ON,
        .prompt_colors = SH_PROMPT_COLORS_AUTO,
        .prompt_duration_min_ms = 1000
    };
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
