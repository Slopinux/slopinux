/*
 * opendir/readdir/closedir on getdents64(2). Directory contents are hostile input:
 * every record length is bounds-checked before it is returned.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "slop_syscall.h"

#define DIR_BUFFER_SIZE 4096

struct slop_dir {
    int fd;
    size_t pos;
    size_t len;
    unsigned char buf[DIR_BUFFER_SIZE];
};

DIR *opendir(const char *path)
{
    DIR *dir;
    int fd;

    if (path == NULL) {
        errno = EINVAL;
        return NULL;
    }
    fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    dir = malloc(sizeof *dir);
    if (dir == NULL) {
        (void)close(fd);
        errno = ENOMEM;
        return NULL;
    }
    dir->fd = fd;
    dir->pos = 0;
    dir->len = 0;
    return dir;
}

struct dirent *readdir(DIR *dir)
{
    struct dirent *entry;
    long ret;
    size_t remaining;

    if (dir == NULL) {
        errno = EINVAL;
        return NULL;
    }
    while (dir->pos >= dir->len) {
        ret = slop_syscall3(SLOP_SYS_getdents64, (long)dir->fd, (long)dir->buf,
                            (long)sizeof dir->buf);
        if (slop_syscall_failed(ret)) {
            errno = (int)-ret;
            return NULL;
        }
        if (ret == 0)
            return NULL;
        dir->pos = 0;
        dir->len = (size_t)ret;
    }

    entry = (struct dirent *)(void *)(dir->buf + dir->pos);
    remaining = dir->len - dir->pos;
    if (entry->d_reclen < offsetof(struct dirent, d_name) + 1 ||
        entry->d_reclen > remaining) {
        errno = EIO;
        return NULL;
    }
    dir->pos += entry->d_reclen;
    return entry;
}

int closedir(DIR *dir)
{
    int saved;
    int fd;

    if (dir == NULL) {
        errno = EINVAL;
        return -1;
    }
    fd = dir->fd;
    free(dir);
    if (close(fd) != 0) {
        saved = errno;
        errno = saved;
        return -1;
    }
    return 0;
}

/* fdopendir takes ownership only on success (POSIX). */
DIR *fdopendir(int fd)
{
    struct stat st;
    DIR *dir;
    int flags;

    if (fstat(fd, &st) != 0)
        return NULL;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return NULL;
    }
    flags = fcntl(fd, F_GETFL);
    if (flags < 0)
        return NULL;
    if ((flags & O_ACCMODE) == O_WRONLY) {
        errno = EBADF;
        return NULL;
    }
    dir = malloc(sizeof *dir);
    if (dir == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    dir->fd = fd;
    dir->pos = 0;
    dir->len = 0;
    return dir;
}
