/* Kernel module loading (finit_module(2)) for slopbox insmod (D-053). */

#include <errno.h>
#include <sys/module.h>

#include "slop_syscall.h"

int finit_module(int fd, const char *params, int flags)
{
    long ret = slop_syscall3(SLOP_SYS_finit_module, (long)fd, (long)params, (long)flags);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
