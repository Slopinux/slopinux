#ifndef SLOP_LINES_H
#define SLOP_LINES_H

/*
 * Line-by-line reading of /etc/hosts or /etc/resolv.conf for the resolver (internal to
 * sloplibc), with a fixed buffer. A line longer than LINES_MAX bytes is skipped whole
 * (and counted), so a hostile or broken file cannot make the reader allocate or
 * overrun. The file must be safe to trust for any caller, root or not: a regular file
 * of at most LINES_FILE_MAX bytes, not writable by group or others, and with an owner
 * the caller can trust (slopresolv.h, D-084).
 */

#include <stddef.h>

#define LINES_MAX 1024
#define LINES_FILE_MAX 65536

struct lines {
    int fd;
    size_t start;
    size_t end;
    int eof;
    size_t total;           /* bytes read so far, at most LINES_FILE_MAX */
    unsigned long skipped;  /* over-long lines dropped so far */
    char buf[LINES_MAX + 1];
};

/* Whose file slop_lines_open() accepts. */
enum lines_owner {
    /* A file the caller named: root or the effective user must own it. */
    LINES_OWNER_CALLER,
    /* The system's own file under /etc: only root can put a file or a symlink there,
     * so root has chosen its owner, e.g. the account of a resolver service. Only the
     * file at the end of root's symlinks is checked, not the directories on the way:
     * a symlink into a directory ordinary users can write (/tmp) lets any user supply
     * the file once its target is gone. Documented as a limit in slopresolv.h (D-086),
     * not checked. */
    LINES_OWNER_SYSTEM,
};

/* 0 or a negative errno: -ENOENT for a missing file, -EINVAL if it is not a regular
 * file, -EFBIG if it is too large, -EACCES for a wrong owner or mode. The file is
 * opened read-only, close-on-exec and without blocking. */
int slop_lines_open(struct lines *l, const char *path, enum lines_owner owner);
/* The next line without its newline, NUL-terminated in l->buf: 1, 0 at the end, or a
 * negative errno. The line stays valid until the next call. A NUL byte ends a line. */
int slop_lines_next(struct lines *l, char **line);
void slop_lines_close(struct lines *l);

#endif
