/*
 * Kernel randomness via getrandom(2). Linux x86_64 syscall 318.
 */

#include <errno.h>
#include <stddef.h>

#include "../include/slopcrypto.h"
#include "slop_syscall.h"

#define SLOP_SYS_getrandom 318L

int slop_getrandom(void *buffer, size_t length)
{
    unsigned char *out = buffer;

    if (buffer == NULL && length != 0) {
        errno = EFAULT;
        return -1;
    }
    while (length > 0) {
        long ret = slop_syscall3(SLOP_SYS_getrandom, (long)out, (long)length, 0);

        if (slop_syscall_failed(ret)) {
            if (ret == -EINTR)
                continue;
            errno = (int)-ret;
            return -1;
        }
        if (ret == 0) {
            errno = EIO;
            return -1;
        }
        out += (size_t)ret;
        length -= (size_t)ret;
    }
    return 0;
}
