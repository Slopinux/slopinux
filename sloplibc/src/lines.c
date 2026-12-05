/* Bounded line reader for the resolver's files (hosts, resolv.conf). */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lines.h"

/* A file that someone the caller does not trust can change would let them redirect
 * lookups. Nobody but the owner may write it; who the owner may be depends on who
 * chose the file (lines.h). */
static int check_file(int fd, enum lines_owner owner)
{
    struct stat st;

    if (fstat(fd, &st) < 0)
        return -errno;
    if (!S_ISREG(st.st_mode))
        return -EINVAL;
    if (st.st_size > LINES_FILE_MAX)
        return -EFBIG;
    if ((st.st_mode & 022) != 0)
        return -EACCES;
    if (owner == LINES_OWNER_CALLER && st.st_uid != 0 && st.st_uid != geteuid())
        return -EACCES;
    return 0;
}

int slop_lines_open(struct lines *l, const char *path, enum lines_owner owner)
{
    int ret;

    l->start = 0;
    l->end = 0;
    l->eof = 0;
    l->total = 0;
    l->skipped = 0;
    /* O_NONBLOCK: opening a FIFO must not wait for a writer. */
    l->fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (l->fd < 0)
        return -errno;
    ret = check_file(l->fd, owner);
    if (ret < 0) {
        (void)close(l->fd);
        l->fd = -1;
    }
    return ret;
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
    /* The size was checked at open; a file that grows since is refused too. */
    l->total += (size_t)n;
    if (l->total > LINES_FILE_MAX)
        return -EFBIG;
    l->end += (size_t)n;
    return 0;
}

int slop_lines_next(struct lines *l, char **line)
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

void slop_lines_close(struct lines *l)
{
    if (l->fd >= 0)
        (void)close(l->fd);
    l->fd = -1;
}
