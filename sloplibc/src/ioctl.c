/*
 * General ioctl wrapper and isatty (Stage 6 #2b). The wrapper takes a pointer as its
 * third argument; see sys/ioctl.h.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "slop_syscall.h"

int ioctl(int fd, unsigned long request, void *arg)
{
    long ret = slop_syscall3(SLOP_SYS_ioctl, (long)fd, (long)request, (long)arg);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

int ioctl_int(int fd, unsigned long request, unsigned long arg)
{
    long ret = slop_syscall3(SLOP_SYS_ioctl, (long)fd, (long)request, (long)arg);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

int isatty(int fd)
{
    struct termios attributes;

    /* tcgetattr sets ENOTTY for a non-terminal; a successful read is the test. */
    return tcgetattr(fd, &attributes) == 0;
}
