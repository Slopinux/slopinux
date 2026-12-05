/* Kernel random bytes (getrandom(2)), used for DNS query IDs and DHCP transaction IDs. */

#include <errno.h>
#include <sys/random.h>

#include "slop_syscall.h"

ssize_t getrandom(void *buf, size_t len, unsigned int flags)
{
    long ret = slop_syscall3(SLOP_SYS_getrandom, (long)buf, (long)len, (long)flags);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (ssize_t)ret;
}
