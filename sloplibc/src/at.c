/* Directory-relative filesystem calls for SPAM. Written from the Linux syscall
 * ABI and man-pages specifications; no userspace source imported (D-096). */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "slop_syscall.h"

static long at_result(long ret)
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
    if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    return (int)at_result(slop_syscall4(SLOP_SYS_openat, dirfd, (long)path,
                                       flags, mode));
}
int mkdirat(int dirfd, const char *path, mode_t mode)
{
    return (int)at_result(slop_syscall3(SLOP_SYS_mkdirat, dirfd, (long)path, mode));
}
int fstatat(int dirfd, const char *path, struct stat *buf, int flags)
{
    return (int)at_result(slop_syscall4(SLOP_SYS_newfstatat, dirfd, (long)path,
                                       (long)buf, flags));
}
ssize_t fgetxattr(int fd, const char *name, void *value, size_t size)
{
    return (ssize_t)at_result(slop_syscall4(SLOP_SYS_fgetxattr, fd, (long)name,
                                           (long)value, (long)size));
}
int unlinkat(int dirfd, const char *path, int flags)
{
    return (int)at_result(slop_syscall3(SLOP_SYS_unlinkat, dirfd, (long)path, flags));
}
int linkat(int oldfd, const char *oldpath, int newfd, const char *newpath, int flags)
{
    return (int)at_result(slop_syscall5(SLOP_SYS_linkat, oldfd, (long)oldpath,
                                       newfd, (long)newpath, flags));
}
int renameat(int oldfd, const char *oldpath, int newfd, const char *newpath)
{
    return (int)at_result(slop_syscall4(SLOP_SYS_renameat, oldfd, (long)oldpath,
                                       newfd, (long)newpath));
}
int symlinkat(const char *target, int dirfd, const char *path)
{
    return (int)at_result(slop_syscall3(SLOP_SYS_symlinkat, (long)target, dirfd,
                                       (long)path));
}
ssize_t readlinkat(int dirfd, const char *path, char *buf, size_t size)
{
    return (ssize_t)at_result(slop_syscall4(SLOP_SYS_readlinkat, dirfd, (long)path,
                                           (long)buf, (long)size));
}
