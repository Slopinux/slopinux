#include <errno.h>
#include <stddef.h>
#include <sys/reboot.h>
#include <sys/uio.h>
#include <unistd.h>

#include "slop_syscall.h"

/* Converts a raw syscall result to the C convention: value, or -1 with errno set. */
static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

ssize_t read(int fd, void *buf, size_t count)
{
    return (ssize_t)result(slop_syscall3(SLOP_SYS_read, (long)fd, (long)buf, (long)count));
}

/* One kernel operation per call: expose short transfers and EINTR. On
 * x86_64 the low offset word of preadv/pwritev is already 64 bits. */
ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
    return result(slop_syscall4(SLOP_SYS_pread64, fd, (long)buf, count, offset));
}

ssize_t pwrite(int fd, const void *buf, size_t count, off_t offset)
{
    return result(slop_syscall4(SLOP_SYS_pwrite64, fd, (long)buf, count, offset));
}

ssize_t readv(int fd, const struct iovec *iov, int count)
{
    return result(slop_syscall3(SLOP_SYS_readv, fd, (long)iov, count));
}

ssize_t writev(int fd, const struct iovec *iov, int count)
{
    return result(slop_syscall3(SLOP_SYS_writev, fd, (long)iov, count));
}

ssize_t preadv(int fd, const struct iovec *iov, int count, off_t offset)
{
    return result(slop_syscall6(SLOP_SYS_preadv, fd, (long)iov, count, offset, 0, 0));
}

ssize_t pwritev(int fd, const struct iovec *iov, int count, off_t offset)
{
    return result(slop_syscall6(SLOP_SYS_pwritev, fd, (long)iov, count, offset, 0, 0));
}

int close(int fd)
{
    /* Linux releases the descriptor even when close reports EINTR, so it is never
     * retried (close(2)). */
    return (int)result(slop_syscall1(SLOP_SYS_close, (long)fd));
}

int close_range(unsigned int first, unsigned int last, unsigned int flags)
{
    return (int)result(slop_syscall3(SLOP_SYS_close_range, (long)first, (long)last,
                                     (long)flags));
}

off_t lseek(int fd, off_t offset, int whence)
{
    return (off_t)result(slop_syscall3(SLOP_SYS_lseek, (long)fd, (long)offset, (long)whence));
}

int unlink(const char *path)
{
    return (int)result(slop_syscall1(SLOP_SYS_unlink, (long)path));
}

ssize_t write(int fd, const void *buf, size_t count)
{
    long ret = slop_syscall3(SLOP_SYS_write, (long)fd, (long)buf, (long)count);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (ssize_t)ret;
}

pid_t getpid(void)
{
    long ret = slop_syscall0(SLOP_SYS_getpid);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (pid_t)ret;
}

void _exit(int status)
{
    for (;;)
        (void)slop_syscall1(SLOP_SYS_exit_group, (long)status);
}

int slop_reboot(unsigned int cmd)
{
    long ret = slop_syscall4(SLOP_SYS_reboot,
                             (long)SLOP_REBOOT_MAGIC1,
                             (long)SLOP_REBOOT_MAGIC2,
                             (long)cmd,
                             0);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
