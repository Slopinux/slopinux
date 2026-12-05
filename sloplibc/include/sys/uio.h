#ifndef SLOP_SYS_UIO_H
#define SLOP_SYS_UIO_H

#include <stddef.h>

/* Scatter/gather buffer descriptor (readv(2), sendmsg(2)), x86_64 kernel layout. */
struct iovec {
    void *iov_base;
    size_t iov_len;
};

#endif
