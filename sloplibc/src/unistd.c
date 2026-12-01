#include <errno.h>
#include <stddef.h>
#include <sys/reboot.h>
#include <unistd.h>

#include "slop_syscall.h"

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
