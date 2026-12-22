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
#define O_TMPFILE   (020000000 | O_DIRECTORY)

/* fcntl(2) commands used by the build. */
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK 5
#define F_SETLK 6
#define F_SETLKW 7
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
#define AT_EMPTY_PATH 0x1000

/* Record-lock types and the kernel's x86_64 struct flock layout (fcntl(2)). */
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2
struct flock {
    short l_type;
    short l_whence;
    off_t l_start;
    off_t l_len;
    pid_t l_pid;
};

/*
 * Open `path`. A third argument (mode_t) is read for O_CREAT or O_TMPFILE.
 * Returns a file descriptor, or -1 with errno set.
 */
int open(const char *path, int flags, ...);
int openat(int dirfd, const char *path, int flags, ...);

/* fcntl(2); the third argument is an int for commands that take one and a
 * struct flock * for F_GETLK, F_SETLK and F_SETLKW. */
int fcntl(int fd, int cmd, ...);

#endif
