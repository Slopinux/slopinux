#ifndef SLOP_SYS_UIO_H
#define SLOP_SYS_UIO_H

#include <stddef.h>
#include <sys/types.h>

#define IOV_MAX 1024

/* Scatter/gather buffer descriptor (readv(2), sendmsg(2)), x86_64 kernel layout. */
struct iovec {
    void *iov_base;
    size_t iov_len;
};

ssize_t readv(int fd, const struct iovec *iov, int count);
ssize_t writev(int fd, const struct iovec *iov, int count);
ssize_t preadv(int fd, const struct iovec *iov, int count, off_t offset);
ssize_t pwritev(int fd, const struct iovec *iov, int count, off_t offset);

#endif
