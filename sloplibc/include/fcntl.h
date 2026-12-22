#ifndef SLOP_FCNTL_H
#define SLOP_FCNTL_H

#include <sys/types.h>

/*
 * open(2) flags. Values are the x86_64 Linux ABI (octal, as in open(2) and the kernel's
 * generic fcntl flag definitions); defined here instead of UAPI headers (D-006).
 */
#define O_RDONLY    00
#define O_WRONLY    01
#define O_RDWR      02
#define O_ACCMODE   03
#define O_CREAT     0100
#define O_EXCL      0200
#define O_NOCTTY    0400
#define O_TRUNC     01000
#define O_APPEND    02000
#define O_NONBLOCK  04000
#define O_DIRECTORY 0200000
#define O_TMPFILE   (020000000 | O_DIRECTORY)
#define AT_SYMLINK_FOLLOW 0x400
#define O_NOFOLLOW  0400000
#define O_CLOEXEC   02000000
#define O_PATH      010000000

/* fcntl(2) commands used by the build. */
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_DUPFD_CLOEXEC 1030
#define F_ADD_SEALS 1033
#define F_GET_SEALS 1034
#define F_SEAL_SEAL   0x01
#define F_SEAL_SHRINK 0x02
#define F_SEAL_GROW   0x04
#define FD_CLOEXEC 1
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 0x100
#define AT_REMOVEDIR 0x200

/*
 * Open `path`. A third argument (mode_t) is read for O_CREAT or O_TMPFILE.
 * Returns a file descriptor, or -1 with errno set.
 */
int open(const char *path, int flags, ...);
int openat(int dirfd, const char *path, int flags, ...);

/* fcntl(2); the third argument is an int for every command Slopinux uses. */
int fcntl(int fd, int cmd, ...);

#endif
