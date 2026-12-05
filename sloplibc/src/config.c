/*
 * Shared `key = value` configuration parser (Stage 6 #6, D-049).
 *
 * The unit parser in slopinit and every later configuration file use this one syntax.
 * The parser is deliberately small: it reads a bounded regular file, splits it into
 * lines, trims blanks around the first '=', skips blank and '#' comment lines and hands
 * each remaining key/value pair to a callback. It has no static state, no quoting and
 * no environment expansion. A file is bounded to SLOP_CONFIG_MAX_FILE bytes and a line
 * to SLOP_CONFIG_MAX_LINE bytes, so hostile input cannot exhaust a caller's buffer.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "slopconfig.h"

static void format_error(char *error, size_t error_size, const char *format, ...)
{
    va_list ap;

    if (error == NULL || error_size == 0)
        return;
    va_start(ap, format);
    (void)vsnprintf(error, error_size, format, ap);
    va_end(ap);
}

static char *trim(char *text)
{
    char *end;

    while (*text == ' ' || *text == '\t' || *text == '\r')
        text++;
    end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = '\0';
    return text;
}

int slop_config_parse_buffer(const char *path, const char *buffer, size_t size,
                             slop_config_callback callback, void *context,
                             char *error, size_t error_size)
{
    char line[SLOP_CONFIG_MAX_LINE + 1];
    size_t offset = 0;
    size_t line_number = 0;

    if (path == NULL || callback == NULL || (buffer == NULL && size != 0)) {
        format_error(error, error_size, "%s: invalid argument",
                     path == NULL ? "<config>" : path);
        errno = EINVAL;
        return -1;
    }
    if (size > SLOP_CONFIG_MAX_FILE) {
        format_error(error, error_size, "%s: file larger than %lu bytes", path,
                     (unsigned long)SLOP_CONFIG_MAX_FILE);
        errno = E2BIG;
        return -1;
    }

    while (offset < size) {
        const char *start = buffer + offset;
        const char *newline = memchr(start, '\n', size - offset);
        size_t length = newline == NULL ? size - offset : (size_t)(newline - start);
        char *text;
        char *equals;
        char *key;
        char *value;
        struct slop_config_entry entry;

        line_number++;
        if (memchr(start, '\0', length) != NULL) {
            format_error(error, error_size, "%s:%zu: NUL byte in file", path,
                         line_number);
            errno = EINVAL;
            return -1;
        }
        {
            const char *first = start;
            const char *last = start + length;

            while (first < last && (*first == ' ' || *first == '\t' || *first == '\r'))
                first++;
            while (last > first && (last[-1] == ' ' || last[-1] == '\t' ||
                                    last[-1] == '\r'))
                last--;
            if (first == last || *first == '#') {
                offset += length + (newline == NULL ? 0 : 1);
                continue;
            }
            if ((size_t)(last - first) > SLOP_CONFIG_MAX_LINE) {
                format_error(error, error_size,
                             "%s:%zu: line longer than %lu bytes", path,
                             line_number, (unsigned long)SLOP_CONFIG_MAX_LINE);
                errno = EOVERFLOW;
                return -1;
            }
            memcpy(line, first, (size_t)(last - first));
            line[last - first] = '\0';
        }

        text = trim(line);
        if (*text == '\0' || *text == '#') {
            offset += length + (newline == NULL ? 0 : 1);
            continue;
        }
        equals = strchr(text, '=');
        if (equals == NULL) {
            format_error(error, error_size, "%s:%zu: expected key = value", path,
                         line_number);
            errno = EINVAL;
            return -1;
        }
        *equals = '\0';
        key = trim(text);
        value = trim(equals + 1);
        if (*key == '\0') {
            format_error(error, error_size, "%s:%zu: empty key", path,
                         line_number);
            errno = EINVAL;
            return -1;
        }

        entry.path = path;
        entry.line = line_number;
        entry.key = key;
        entry.value = value;
        if (callback(context, &entry) != 0)
            return 1;

        offset += length + (newline == NULL ? 0 : 1);
    }
    return 0;
}

int slop_config_parse_file(const char *path, slop_config_callback callback,
                           void *context, char *error, size_t error_size)
{
    char *data;
    struct stat st;
    size_t used = 0;
    int fd;
    int saved;
    int result;

    if (path == NULL || callback == NULL) {
        format_error(error, error_size, "%s: invalid argument",
                     path == NULL ? "<config>" : path);
        errno = EINVAL;
        return -1;
    }

    fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        saved = errno;
        format_error(error, error_size, "%s: cannot read: errno %d", path, saved);
        errno = saved;
        return -1;
    }
    if (fstat(fd, &st) != 0) {
        saved = errno;
        format_error(error, error_size, "%s: cannot stat: errno %d", path, saved);
        (void)close(fd);
        errno = saved;
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        saved = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        format_error(error, error_size, "%s: not a regular file", path);
        (void)close(fd);
        errno = saved;
        return -1;
    }
    if (st.st_size > (off_t)SLOP_CONFIG_MAX_FILE) {
        format_error(error, error_size, "%s: file larger than %lu bytes", path,
                     (unsigned long)SLOP_CONFIG_MAX_FILE);
        (void)close(fd);
        errno = E2BIG;
        return -1;
    }

    data = malloc(SLOP_CONFIG_MAX_FILE + 1);
    if (data == NULL) {
        format_error(error, error_size, "%s: out of memory", path);
        (void)close(fd);
        errno = ENOMEM;
        return -1;
    }
    for (;;) {
        ssize_t got;

        got = read(fd, data + used, SLOP_CONFIG_MAX_FILE + 1 - used);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            saved = errno;
            format_error(error, error_size, "%s: cannot read: errno %d", path,
                         saved);
            free(data);
            (void)close(fd);
            errno = saved;
            return -1;
        }
        if (got == 0)
            break;
        used += (size_t)got;
        if (used > SLOP_CONFIG_MAX_FILE) {
            format_error(error, error_size, "%s: file larger than %lu bytes", path,
                         (unsigned long)SLOP_CONFIG_MAX_FILE);
            free(data);
            (void)close(fd);
            errno = E2BIG;
            return -1;
        }
    }
    if (close(fd) != 0) {
        saved = errno;
        format_error(error, error_size, "%s: cannot read: errno %d", path, saved);
        free(data);
        errno = saved;
        return -1;
    }

    result = slop_config_parse_buffer(path, data, used, callback, context, error,
                                      error_size);
    saved = errno;
    free(data);
    errno = saved;
    return result;
}
