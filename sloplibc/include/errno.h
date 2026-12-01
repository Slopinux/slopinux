#ifndef SLOP_ERRNO_H
#define SLOP_ERRNO_H

/* Slopinux errno storage. Every libc function that fails sets this and returns -1;
 * the raw syscall layer returns the negated errno value instead. */
extern int errno;

/* Errno values used so far (more arrive with the functions that need them). */
#define EBADF  9
#define ENOMEM 12
#define EINVAL 22
#define ENOSYS 38

#endif
