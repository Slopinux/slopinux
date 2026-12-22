#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/types.h>

#include "slop_syscall.h"

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    long ret;

    /* The mode argument exists only when the call can create a file. */
    if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) {
        va_list ap;

        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }

    ret = slop_syscall3(SLOP_SYS_open, (long)path, (long)flags, (long)mode);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

int fcntl(int fd, int cmd, ...)
{
    va_list ap;
    long arg = 0;
    long ret;

    switch (cmd) {
    case F_GETFD:
    case F_GETFL:
    case F_GET_SEALS:
        break;
    case F_SETFD:
    case F_SETFL:
    case F_ADD_SEALS:
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        va_start(ap, cmd);
        arg = va_arg(ap, int);
        va_end(ap);
        break;
    case F_GETLK:
    case F_SETLK:
    case F_SETLKW: {
        struct flock *lock;

        va_start(ap, cmd);
        lock = va_arg(ap, struct flock *);
        va_end(ap);
        arg = (long)(void *)lock;
        break;
    }
    default:
        errno = EINVAL;
        return -1;
    }
    ret = slop_syscall3(SLOP_SYS_fcntl, (long)fd, (long)cmd, arg);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}
