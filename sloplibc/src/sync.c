/*
 * Durability and advisory locks for the identity writers (Stage 6 #3):
 * fsync, fdatasync and flock.
 */

#include <errno.h>
#include <stddef.h>
#include <unistd.h>

#include "slop_syscall.h"

static int result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int fsync(int fd)
{
    return result(slop_syscall1(SLOP_SYS_fsync, (long)fd));
}

int fdatasync(int fd)
{
    return result(slop_syscall1(SLOP_SYS_fdatasync, (long)fd));
}

int ftruncate(int fd, off_t length)
{
    return result(slop_syscall2(SLOP_SYS_ftruncate, (long)fd, (long)length));
}

int flock(int fd, int operation)
{
    return result(slop_syscall2(SLOP_SYS_flock, (long)fd, (long)operation));
}
