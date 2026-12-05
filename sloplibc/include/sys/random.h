#ifndef SLOP_SYS_RANDOM_H
#define SLOP_SYS_RANDOM_H

#include <stddef.h>
#include <sys/types.h>

/* Flags of getrandom(2). */
#define GRND_NONBLOCK 0x0001
#define GRND_RANDOM   0x0002

/*
 * Fill buf with up to len bytes from the kernel's random number generator
 * (getrandom(2)). Returns the number of bytes written (requests of up to 256 bytes are
 * never short once the generator is ready) or -1 with errno set (EAGAIN with
 * GRND_NONBLOCK before it is ready, EINVAL for unknown flags, EINTR).
 */
ssize_t getrandom(void *buf, size_t len, unsigned int flags);

#endif
