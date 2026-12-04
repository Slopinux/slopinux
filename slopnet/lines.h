#ifndef SLOPNET_LINES_H
#define SLOPNET_LINES_H

/*
 * Line-by-line reading of a text file such as /etc/hosts or /etc/resolv.conf with a
 * fixed buffer. A line longer than LINES_MAX bytes is skipped whole (and counted), so
 * a hostile or broken file cannot make the reader allocate or overrun.
 */

#include <stddef.h>

#define LINES_MAX 1024

struct lines {
    int fd;
    size_t start;
    size_t end;
    int eof;
    unsigned long skipped;  /* over-long lines dropped so far */
    char buf[LINES_MAX + 1];
};

/* 0 or a negative errno. The file is opened read-only, close-on-exec. */
int lines_open(struct lines *l, const char *path);
/* The next line without its newline, NUL-terminated in l->buf: 1, 0 at the end, or a
 * negative errno. The line stays valid until the next call. A NUL byte ends a line. */
int lines_next(struct lines *l, char **line);
void lines_close(struct lines *l);

#endif
