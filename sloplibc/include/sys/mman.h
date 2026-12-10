#ifndef SLOP_SYS_MMAN_H
#define SLOP_SYS_MMAN_H

#include <stddef.h>
#include <sys/types.h>

/*
 * Memory mapping (mmap(2), munmap(2)). The constants are the x86_64 Linux ABI values
 * (D-006); only the subset the framebuffer and test tooling use is defined.
 */

#define PROT_NONE      0x0
#define PROT_READ      0x1
#define PROT_WRITE     0x2
#define PROT_EXEC      0x4

#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_FIXED      0x10
#define MAP_ANONYMOUS  0x20

#define MAP_FAILED ((void *)-1)

/* Map `length` bytes; returns the address, or MAP_FAILED with errno set. */
void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);

/* Unmap a mapping; returns 0, or -1 with errno set. */
int munmap(void *addr, size_t length);

#endif
