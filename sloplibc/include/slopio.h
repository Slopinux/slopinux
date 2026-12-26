#ifndef SLOP_IO_H
#define SLOP_IO_H

#include <stddef.h>

/*
 * Write all len bytes of buf to fd (D-266). Short writes are continued and EINTR is
 * retried, so a signal does not end the write: use write() itself where one has to.
 * Returns 0, or -1 with errno: that of the write() that failed, or EIO if write()
 * returned 0. After a failure a part of the bytes may have been written; on a
 * non-blocking descriptor that is also the case with EAGAIN.
 */
int slop_write_all(int fd, const void *buf, size_t len);

#endif
