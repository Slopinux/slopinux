/*
 * sloplogd configuration for /etc/slop/sloplog.conf (Stage 6 #7, D-053).
 *
 * The syntax comes from the shared sloplibc parser (Stage 6 #6, D-049); this file only
 * adds the journal limits and the trusted-file check. A missing file keeps the
 * defaults. A malformed line is reported as file:line; a value error is reported and
 * that key is ignored. A syntax error stops the file at that line, keeping the values
 * parsed before it, because the shared parser reports it as a failed parse.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "slopconfig.h"

struct config_parser {
    struct sloplog_config *config;
    const char *path;
};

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

static void report(const char *path, size_t line, const char *message)
{
    (void)fprintf(stderr, "sloplogd: %s:%zu: %s\n", path, line, message);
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

static int config_line(void *context, const struct slop_config_entry *entry)
{
    struct config_parser *parser = context;
    unsigned long long number;

    if (parse_u64(entry->value, &number) != 0) {
        report(entry->path, entry->line, "value is not a decimal number");
        return 0;
    }
    if (strcmp(entry->key, "max_file_size") == 0) {
        if (number < 8192 || number > 64ULL * 1024ULL * 1024ULL) {
            report(entry->path, entry->line,
                   "max_file_size must be 8192..67108864");
            return 0;
        }
        parser->config->max_file_size = number;
    } else if (strcmp(entry->key, "keep_files") == 0) {
        if (number < 1 || number > 64) {
            report(entry->path, entry->line, "keep_files must be 1..64");
            return 0;
        }
        parser->config->keep_files = (unsigned int)number;
    } else if (strcmp(entry->key, "rate") == 0) {
        if (number < 1 || number > 1000000) {
            report(entry->path, entry->line, "rate must be 1..1000000");
            return 0;
        }
        parser->config->rate = (unsigned int)number;
    } else if (strcmp(entry->key, "burst") == 0) {
        if (number < 1 || number > 1000000) {
            report(entry->path, entry->line, "burst must be 1..1000000");
            return 0;
        }
        parser->config->burst = (unsigned int)number;
    } else {
        report(entry->path, entry->line, "unknown key");
    }
    return 0;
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
    struct config_parser parser;
    char error[512];
    char *buffer;
    size_t used = 0;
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
    buffer = malloc(SLOP_CONFIG_MAX_FILE);
    if (buffer == NULL) {
        (void)fprintf(stderr, "sloplogd: %s: out of memory; using defaults\n",
                      path);
        (void)close(fd);
        return;
    }
    while (used < SLOP_CONFIG_MAX_FILE) {
        ssize_t n = read(fd, buffer + used, SLOP_CONFIG_MAX_FILE - used);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "sloplogd: %s: read error: errno %d\n", path,
                          errno);
            free(buffer);
            (void)close(fd);
            return;
        }
        if (n == 0)
            break;
        used += (size_t)n;
    }
    if (used == SLOP_CONFIG_MAX_FILE) {
        char extra;

        for (;;) {
            ssize_t n = read(fd, &extra, 1);

            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0) {
                (void)fprintf(stderr, "sloplogd: %s: read error: errno %d\n",
                              path, errno);
                (void)close(fd);
                free(buffer);
                return;
            }
            if (n > 0) {
                (void)fprintf(stderr,
                              "sloplogd: %s: file is too large; using defaults\n",
                              path);
                (void)close(fd);
                free(buffer);
                return;
            }
            break;
        }
    }
    (void)close(fd);

    parser.config = config;
    parser.path = path;
    error[0] = '\0';
    if (slop_config_parse_buffer(path, buffer, used, config_line, &parser, error,
                                 sizeof error) < 0)
        (void)fprintf(stderr, "sloplogd: %s\n", error);
    free(buffer);
}
