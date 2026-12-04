/* Bounded line reader for configuration files (hosts, resolv.conf). */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "lines.h"

int lines_open(struct lines *l, const char *path)
{
    l->fd = open(path, O_RDONLY | O_CLOEXEC);
    l->start = 0;
    l->end = 0;
    l->eof = 0;
    l->skipped = 0;
    return l->fd < 0 ? -errno : 0;
}

/* Read more bytes after moving the unread part to the front. 0 or a negative errno. */
static int fill(struct lines *l)
{
    ssize_t n;

    if (l->start > 0) {
        memmove(l->buf, l->buf + l->start, l->end - l->start);
        l->end -= l->start;
        l->start = 0;
    }
    do {
        n = read(l->fd, l->buf + l->end, LINES_MAX - l->end);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return -errno;
    if (n == 0)
        l->eof = 1;
    l->end += (size_t)n;
    return 0;
}

int lines_next(struct lines *l, char **line)
{
    int skipping = 0;

    for (;;) {
        char *nl = memchr(l->buf + l->start, '\n', l->end - l->start);
        int ret;

        if (nl != NULL) {
            char *begin = l->buf + l->start;

            *nl = '\0';
            l->start = (size_t)(nl - l->buf) + 1;
            if (skipping) {
                skipping = 0;
                continue;
            }
            *line = begin;
            return 1;
        }
        if (l->eof) {
            if (l->start == l->end || skipping) {
                l->start = l->end;
                return 0;
            }
            /* The last line has no newline; buf has room for the NUL. */
            l->buf[l->end] = '\0';
            *line = l->buf + l->start;
            l->start = l->end;
            return 1;
        }
        if (l->start == 0 && l->end == LINES_MAX) {
            /* A full buffer without a newline: drop it and the rest of the line. */
            if (!skipping)
                l->skipped++;
            skipping = 1;
            l->end = 0;
        }
        ret = fill(l);
        if (ret < 0)
            return ret;
    }
}

void lines_close(struct lines *l)
{
    if (l->fd >= 0)
        (void)close(l->fd);
    l->fd = -1;
}
