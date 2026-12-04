/*
 * Temporary sloplogd configuration parser (Stage 6 #7, D-048). The shared parser
 * planned as Stage 6 #6 will replace it; the format and failure policy are deliberately
 * small and documented in config.h.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"

#define CONFIG_FILE_MAX 8192

static int parse_u64(const char *text, unsigned long long *value)
{
    unsigned long long number = 0;

    if (text == NULL || *text == '\0')
        return -1;
    while (*text != '\0') {
        unsigned int digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (number > (0xffffffffffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10ULL + digit;
        text++;
    }
    *value = number;
    return 0;
}

static char *trim(char *text)
{
    char *end;

    while (*text == ' ' || *text == '\t')
        text++;
    end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = '\0';
    return text;
}

static void report(const char *path, unsigned int line, const char *message)
{
    (void)fprintf(stderr, "sloplogd: %s:%u: %s\n", path, line, message);
}

static int trusted_file(int fd, const char *path)
{
    struct stat st;

    if (geteuid() != 0)
        return 1;
    if (fstat(fd, &st) != 0) {
        (void)fprintf(stderr, "sloplogd: %s: cannot stat: errno %d\n", path, errno);
        return 0;
    }
    if (!S_ISREG(st.st_mode) || st.st_uid != 0 ||
        (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        (void)fprintf(stderr,
                      "sloplogd: %s: ignoring an untrusted configuration file\n",
                      path);
        return 0;
    }
    return 1;
}

void sloplog_config_defaults(struct sloplog_config *config)
{
    config->max_file_size = SLOPLOG_DEFAULT_MAX_FILE_SIZE;
    config->keep_files = SLOPLOG_DEFAULT_KEEP_FILES;
    config->rate = SLOPLOG_DEFAULT_RATE;
    config->burst = SLOPLOG_DEFAULT_BURST;
}

void sloplog_config_load(const char *path, struct sloplog_config *config)
{
    char buffer[CONFIG_FILE_MAX];
    size_t used = 0;
    unsigned int line_number = 1;
    char *cursor;
    char *end;
    int fd;

    sloplog_config_defaults(config);
    if (path == NULL || *path == '\0')
        return;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno != ENOENT)
            (void)fprintf(stderr, "sloplogd: %s: cannot read: errno %d\n", path,
                          errno);
        return;
    }
    if (!trusted_file(fd, path)) {
        (void)close(fd);
        return;
    }
    while (used < sizeof buffer) {
        ssize_t n = read(fd, buffer + used, sizeof buffer - used);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "sloplogd: %s: read error: errno %d\n", path,
                          errno);
            (void)close(fd);
            return;
        }
        if (n == 0)
            break;
        used += (size_t)n;
    }
    (void)close(fd);
    if (used == sizeof buffer) {
        (void)fprintf(stderr, "sloplogd: %s: file is too large; using defaults\n",
                      path);
        return;
    }

    cursor = buffer;
    end = buffer + used;
    while (cursor < end) {
        char *newline = memchr(cursor, '\n', (size_t)(end - cursor));
        char *line;
        char *equals;
        char *key;
        char *value;
        unsigned long long number;

        if (newline == NULL)
            newline = end;
        *newline = '\0';
        line = trim(cursor);
        if (*line != '\0' && *line != '#') {
            equals = strchr(line, '=');
            if (equals == NULL) {
                report(path, line_number, "expected key = value");
            } else {
                *equals = '\0';
                key = trim(line);
                value = trim(equals + 1);
                if (parse_u64(value, &number) != 0) {
                    report(path, line_number, "value is not a decimal number");
                } else if (strcmp(key, "max_file_size") == 0) {
                    if (number < 8192 || number > 64ULL * 1024ULL * 1024ULL)
                        report(path, line_number,
                               "max_file_size must be 8192..67108864");
                    else
                        config->max_file_size = number;
                } else if (strcmp(key, "keep_files") == 0) {
                    if (number < 1 || number > 64)
                        report(path, line_number, "keep_files must be 1..64");
                    else
                        config->keep_files = (unsigned int)number;
                } else if (strcmp(key, "rate") == 0) {
                    if (number < 1 || number > 1000000)
                        report(path, line_number, "rate must be 1..1000000");
                    else
                        config->rate = (unsigned int)number;
                } else if (strcmp(key, "burst") == 0) {
                    if (number < 1 || number > 1000000)
                        report(path, line_number, "burst must be 1..1000000");
                    else
                        config->burst = (unsigned int)number;
                } else {
                    report(path, line_number, "unknown key");
                }
            }
        }
        cursor = newline + 1;
        line_number++;
    }
}
