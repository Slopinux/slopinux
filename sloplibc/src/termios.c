/*
 * Terminal attributes, output flow control and foreground process groups through
 * ioctl(2) (D-030): tcgetattr, tcsetattr, tcflow, tcgetpgrp and tcsetpgrp.
 */

#include <errno.h>
#include <stddef.h>
#include <termios.h>
#include <unistd.h>

#include "slop_syscall.h"

/* x86_64 Linux tty ioctl requests (ioctl_tty(2)). */
#define SLOP_TCGETS    0x5401L
#define SLOP_TCSETS    0x5402L
#define SLOP_TCSETSW   0x5403L
#define SLOP_TCSETSF   0x5404L
#define SLOP_TCXONC    0x540AL
#define SLOP_TIOCGPGRP 0x540FL
#define SLOP_TIOCSPGRP 0x5410L

_Static_assert(sizeof(struct termios) == 36, "kernel struct termios is 36 bytes");
_Static_assert(offsetof(struct termios, c_cc) == 17, "c_cc offset");

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int tcgetattr(int fd, struct termios *termios_p)
{
    return (int)result(slop_syscall3(SLOP_SYS_ioctl, fd, SLOP_TCGETS, (long)termios_p));
}

int tcsetattr(int fd, int optional_actions, const struct termios *termios_p)
{
    static const long requests[] = {SLOP_TCSETS, SLOP_TCSETSW, SLOP_TCSETSF};

    if (optional_actions < TCSANOW || optional_actions > TCSAFLUSH) {
        errno = EINVAL;
        return -1;
    }
    return (int)result(slop_syscall3(SLOP_SYS_ioctl, fd, requests[optional_actions],
                                     (long)termios_p));
}

int tcflow(int fd, int action)
{
    if (action < TCOOFF || action > TCION) {
        errno = EINVAL;
        return -1;
    }
    return (int)result(slop_syscall3(SLOP_SYS_ioctl, fd, SLOP_TCXONC,
                                     (long)action));
}

pid_t tcgetpgrp(int fd)
{
    int pgrp;

    if (result(slop_syscall3(SLOP_SYS_ioctl, fd, SLOP_TIOCGPGRP, (long)&pgrp)) < 0)
        return -1;
    return (pid_t)pgrp;
}

int tcsetpgrp(int fd, pid_t pgrp)
{
    int value = (int)pgrp;

    return (int)result(slop_syscall3(SLOP_SYS_ioctl, fd, SLOP_TIOCSPGRP, (long)&value));
}
