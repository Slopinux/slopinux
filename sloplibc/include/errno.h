#ifndef SLOP_ERRNO_H
#define SLOP_ERRNO_H

/* Slopinux errno storage. Every libc function that fails sets this and returns -1;
 * the raw syscall layer returns the negated errno value instead. */
extern int errno;

/*
 * Errno values: the x86_64 Linux numbers (errno(3), kernel generic errno lists; D-006).
 * More arrive with the functions that need them.
 */
#define ENOENT       2
#define EINTR        4
#define EIO          5
#define EBADF        9
#define ENOMEM       12
#define EACCES       13
#define EFAULT       14
#define EEXIST       17
#define ENOTDIR      20
#define EISDIR       21
#define EINVAL       22
#define EMFILE       24
#define ENOSPC       28
#define ESPIPE       29
#define EROFS        30
#define ENAMETOOLONG 36
#define ENOSYS       38
#define ELOOP        40
#define EOVERFLOW    75

#endif
