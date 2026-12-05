/*
 * Directory-relative file calls and file-descriptor metadata for sloppkg (Stage 8 #2):
 * openat, mkdirat, fstatat, unlinkat, renameat, fchmod, fchown and ftruncate. They let
 * a caller walk a tree one component at a time from an open directory descriptor, so
 * a symlink planted in the tree cannot redirect a write (O_NOFOLLOW on each step).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/stat.h>
#include <unistd.h>

#include "slop_syscall.h"

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;

    /* The mode argument exists only when the call can create a file. */
    if (flags & O_CREAT) {
        va_list ap;

        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    return (int)result(slop_syscall4(SLOP_SYS_openat, (long)dirfd, (long)path,
                                     (long)flags, (long)mode));
}

int mkdirat(int dirfd, const char *path, mode_t mode)
{
    return (int)result(slop_syscall3(SLOP_SYS_mkdirat, (long)dirfd, (long)path,
                                     (long)mode));
}

int fstatat(int dirfd, const char *path, struct stat *buf, int flags)
{
    return (int)result(slop_syscall4(SLOP_SYS_newfstatat, (long)dirfd, (long)path,
                                     (long)buf, (long)flags));
}

int unlinkat(int dirfd, const char *path, int flags)
{
    return (int)result(slop_syscall3(SLOP_SYS_unlinkat, (long)dirfd, (long)path,
                                     (long)flags));
}

int renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath)
{
    return (int)result(slop_syscall4(SLOP_SYS_renameat, (long)olddirfd, (long)oldpath,
                                     (long)newdirfd, (long)newpath));
}

int fchmod(int fd, mode_t mode)
{
    return (int)result(slop_syscall2(SLOP_SYS_fchmod, (long)fd, (long)mode));
}

int fchown(int fd, uid_t owner, gid_t group)
{
    return (int)result(slop_syscall3(SLOP_SYS_fchown, (long)fd, (long)owner,
                                     (long)group));
}

int ftruncate(int fd, off_t length)
{
    return (int)result(slop_syscall2(SLOP_SYS_ftruncate, (long)fd, (long)length));
}
