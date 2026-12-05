/*
 * Kernel randomness for slopcrypto: fills the whole buffer through sloplibc's
 * getrandom(2) wrapper (sys/random.h), the only one in Slopinux (D-073).
 */

#include <errno.h>
#include <stddef.h>
#include <sys/random.h>

#include "../include/slopcrypto.h"

int slop_getrandom(void *buffer, size_t length)
{
    unsigned char *out = buffer;

    if (buffer == NULL && length != 0) {
        errno = EFAULT;
        return -1;
    }
    /* getrandom may return fewer bytes than asked (above 256, or on a signal). */
    while (length > 0) {
        ssize_t ret = getrandom(out, length, 0);

        if (ret < 0) {
            if (errno == EINTR)
                continue;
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
