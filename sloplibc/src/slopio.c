/* Writing a whole buffer (see slopio.h). */

#include <errno.h>
#include <slopio.h>
#include <stddef.h>
#include <unistd.h>

int slop_write_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            /* No progress and no error from write(): report EIO, not a stale errno. */
            errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}
