/*
 * sloppkg helpers: growable buffers, error text, hex, full reads and writes, bounded
 * whole-file reads and strict decimal parsing.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

int sp_buf_append(struct sp_buf *buf, const void *data, size_t len)
{
    if (len > (size_t)-1 / 2 - buf->len - 1) {
        errno = ENOMEM;
        return -1;
    }
    if (buf->len + len + 1 > buf->cap) {
        size_t cap = buf->cap == 0 ? 256 : buf->cap;
        char *grown;

        while (cap < buf->len + len + 1)
            cap *= 2;
        grown = realloc(buf->data, cap);
        if (grown == NULL) {
            errno = ENOMEM;
            return -1;
        }
        buf->data = grown;
        buf->cap = cap;
    }
    if (len > 0)
        memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return 0;
}

int sp_buf_appends(struct sp_buf *buf, const char *text)
{
    return sp_buf_append(buf, text, strlen(text));
}

int sp_buf_appendf(struct sp_buf *buf, const char *format, ...)
{
    char small[512];
    va_list ap;
    int n;

    va_start(ap, format);
    n = vsnprintf(small, sizeof small, format, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof small) {
        errno = EOVERFLOW;
        return -1;
    }
    return sp_buf_append(buf, small, (size_t)n);
}

void sp_buf_free(struct sp_buf *buf)
{
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void sp_err(char *err, const char *format, ...)
{
    va_list ap;

    if (err == NULL)
        return;
    va_start(ap, format);
    (void)vsnprintf(err, SP_ERR_SIZE, format, ap);
    va_end(ap);
}

void sp_hex(char *out, const unsigned char *bytes, size_t len)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < len; i++) {
        out[2 * i] = digits[bytes[i] >> 4];
        out[2 * i + 1] = digits[bytes[i] & 15U];
    }
    out[2 * len] = '\0';
}

static int lower_hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

int sp_unhex(unsigned char *out, const char *hex, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        int high = lower_hex_digit(hex[2 * i]);
        int low;

        if (high < 0)
            return -1;
        low = lower_hex_digit(hex[2 * i + 1]);
        if (low < 0)
            return -1;
        out[i] = (unsigned char)((high << 4) | low);
    }
    return 0;
}

int sp_read_full(int fd, void *buf, size_t len)
{
    unsigned char *p = buf;

    while (len > 0) {
        ssize_t n = read(fd, p, len);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

int sp_write_full(int fd, const void *buf, size_t len)
{
    const unsigned char *p = buf;

    while (len > 0) {
        ssize_t n = write(fd, p, len);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

int sp_read_file(const char *path, size_t max, struct sp_buf *out, char *err)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);

    if (fd < 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        sp_err(err, "%s: not a regular file", path);
        (void)close(fd);
        return -1;
    }
    if ((unsigned long)st.st_size > max) {
        sp_err(err, "%s: larger than %lu bytes", path, (unsigned long)max);
        (void)close(fd);
        return -1;
    }
    out->len = 0;
    if (sp_buf_append(out, "", 0) != 0) {
        sp_err(err, "%s: out of memory", path);
        (void)close(fd);
        return -1;
    }
    for (;;) {
        char chunk[4096];
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            sp_err(err, "%s: %s", path, strerror(errno));
            (void)close(fd);
            return -1;
        }
        if (n == 0)
            break;
        if (out->len + (size_t)n > max) {
            sp_err(err, "%s: larger than %lu bytes", path, (unsigned long)max);
            (void)close(fd);
            return -1;
        }
        if (sp_buf_append(out, chunk, (size_t)n) != 0) {
            sp_err(err, "%s: out of memory", path);
            (void)close(fd);
            return -1;
        }
    }
    (void)close(fd);
    return 0;
}

int sp_parse_decimal(const char *text, size_t len, unsigned long max, unsigned long *out)
{
    unsigned long value = 0;
    size_t i;

    if (len == 0 || len > 20 || (len > 1 && text[0] == '0'))
        return -1;
    for (i = 0; i < len; i++) {
        unsigned long digit;

        if (text[i] < '0' || text[i] > '9')
            return -1;
        digit = (unsigned long)(text[i] - '0');
        if (value > (max - digit) / 10)
            return -1;
        value = value * 10 + digit;
    }
    *out = value;
    return 0;
}
