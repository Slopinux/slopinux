#ifndef SLOP_SYS_MMAN_H
#define SLOP_SYS_MMAN_H

#include <stddef.h>
#include <sys/types.h>

/*
 * Memory mapping and page protection. The constants are x86_64 Linux ABI values
 * (D-006); only the subset used by Slopinux is defined.
 */

#define PROT_NONE      0x0
#define PROT_READ      0x1
#define PROT_WRITE     0x2

#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20

#define MAP_FAILED ((void *)-1)

/* Map `length` bytes; returns the address, or MAP_FAILED with errno set. */
void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);

/* Change access to the pages starting at a page-aligned address. */
int mprotect(void *addr, size_t length, int prot);

/* Unmap a mapping; returns 0, or -1 with errno set. */
int munmap(void *addr, size_t length);

/* Flags of memfd_create(2). */
#define MFD_CLOEXEC 0x0001U
#define MFD_ALLOW_SEALING 0x0002U

/*
 * Create an anonymous file that lives in memory only (memfd_create(2)): a regular
 * file with no name in any directory, removed by the kernel when its last
 * descriptor is closed. name (at most 249 bytes) only labels it in /proc. Returns
 * the descriptor (read-write) or -1 with errno set (EINVAL for a long name or
 * unknown flags, EMFILE, ENFILE, ENOMEM, ENOSYS on a kernel without it).
 */
int memfd_create(const char *name, unsigned int flags);

#endif
