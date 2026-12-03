#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "util.h"

slop_u64 slop_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (slop_u64)ts.tv_sec * 1000ULL + (slop_u64)ts.tv_nsec / 1000000ULL;
}

slop_u64 slop_realtime_ns(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return 0;
    return (slop_u64)ts.tv_sec * 1000000000ULL + (slop_u64)ts.tv_nsec;
}

int slop_write_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

long slop_read_file(const char *path, char *buf, size_t cap)
{
    int fd;
    size_t used = 0;
    int read_error = 0;

    if (cap == 0) {
        errno = EINVAL;
        return -1;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    while (used + 1 < cap) {
        ssize_t n = read(fd, buf + used, cap - used - 1);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            read_error = errno;
            break;
        }
        if (n == 0)
            break;
        used += (size_t)n;
    }
    if (read_error == 0 && used + 1 == cap) {
        char extra;
        ssize_t n;

        do {
            n = read(fd, &extra, 1);
        } while (n < 0 && errno == EINTR);
        if (n > 0) {
            read_error = E2BIG;
        } else if (n < 0) {
            read_error = errno;
        }
    }
    (void)close(fd);
    if (read_error != 0) {
        errno = read_error;
        return -1;
    }
    buf[used] = '\0';
    return (long)used;
}

int slop_parse_uint(const char *text, unsigned int *value)
{
    unsigned long long number = 0;

    if (text == NULL || *text == '\0')
        return -1;
    while (*text != '\0') {
        unsigned int digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (number > (0xffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10ULL + digit;
        text++;
    }
    *value = (unsigned int)number;
    return 0;
}

int slop_valid_name(const char *name)
{
    size_t len = 0;

    if (name == NULL || name[0] == '\0')
        return 0;
    while (name[len] != '\0') {
        char c = name[len];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        len++;
        if (len >= 64)
            return 0;
    }
    return 1;
}

int slop_mkdir_p(const char *path)
{
    char copy[256];
    size_t len;
    size_t i;

    if (path == NULL || path[0] != '/')
        return -1;
    len = 0;
    while (path[len] != '\0' && len + 1 < sizeof copy) {
        copy[len] = path[len];
        len++;
    }
    if (path[len] != '\0') {
        errno = ENAMETOOLONG;
        return -1;
    }
    copy[len] = '\0';

    for (i = 1; i <= len; i++) {
        if (copy[i] == '/' || copy[i] == '\0') {
            char saved = copy[i];

            copy[i] = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                copy[i] = saved;
                return -1;
            }
            copy[i] = saved;
        }
    }
    return 0;
}
