/*
 * Process attributes and capability sets for SPAM's build sandbox (D-112): prctl,
 * capget and capset, thin wrappers over the x86_64 syscalls.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/capability.h>
#include <sys/prctl.h>

#include "slop_syscall.h"

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int prctl(int option, unsigned long arg2, unsigned long arg3, unsigned long arg4,
          unsigned long arg5)
{
    return (int)result(slop_syscall5(SLOP_SYS_prctl, (long)option, (long)arg2, (long)arg3,
                                     (long)arg4, (long)arg5));
}

int capget(struct slop_cap_header *header, struct slop_cap_data *data)
{
    return (int)result(slop_syscall2(SLOP_SYS_capget, (long)header, (long)data));
}

int capset(struct slop_cap_header *header, const struct slop_cap_data *data)
{
    return (int)result(slop_syscall2(SLOP_SYS_capset, (long)header, (long)data));
}
