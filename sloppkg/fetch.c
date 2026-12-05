/*
 * Getting a file from a repository (docs/SLOPPKG.md §8, §9). `name` is always a
 * validated repository file name (no '/'), so it cannot leave the repository directory.
 * Nothing fetched is trusted: callers check the index signature or the size and SHA-256
 * from the index afterwards.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

static long fetch_file(const char *dir, const char *name, int out, unsigned long max,
                       char *err)
{
    char path[SP_URL_MAX + SP_COMPONENT_MAX + 8];
    struct stat st;
    unsigned long total = 0;
    int fd;

    if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) {
        sp_err(err, "repository path too long");
        return -1;
    }
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        sp_err(err, "%s: not a regular file", path);
        (void)close(fd);
        return -1;
    }
    for (;;) {
        unsigned char chunk[65536];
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
        if ((unsigned long)n > max - total) {
            sp_err(err, "%s: larger than %lu bytes", path, max);
            (void)close(fd);
            return -1;
        }
        if (sp_write_full(out, chunk, (size_t)n) != 0) {
            sp_err(err, "%s: write failed: %s", path, strerror(errno));
            (void)close(fd);
            return -1;
        }
        total += (unsigned long)n;
    }
    (void)close(fd);
    return (long)total;
}

long sp_fetch(const char *base_url, const char *name, int out, unsigned long max, char *err)
{
    if (strncmp(base_url, "file://", 7) == 0)
        return fetch_file(base_url + 7, name, out, max, err);
    if (strncmp(base_url, "http://", 7) == 0)
        return sp_http_get(base_url, name, out, max, err);
    sp_err(err, "%s: unsupported URL scheme", base_url);
    return -1;
}
