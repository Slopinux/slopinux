/*
 * Kernel log control (syslog(2)) for slopbox dmesg.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/klog.h>

#include "slop_syscall.h"

int klogctl(int type, char *bufp, int len)
{
    long ret = slop_syscall3(SLOP_SYS_syslog, (long)type, (long)bufp, (long)len);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}
