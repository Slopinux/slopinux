#ifndef SLOP_SYS_TYPES_H
#define SLOP_SYS_TYPES_H

/*
 * POSIX system data types, sized for the x86_64 Linux syscall ABI (the kernel's
 * __kernel_* types on that architecture; D-006).
 */

typedef long ssize_t;
typedef long off_t;
typedef long time_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef int pid_t;
typedef unsigned int socklen_t;
typedef unsigned int mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef unsigned long dev_t;
typedef unsigned long ino_t;
typedef unsigned long nlink_t;
typedef long clock_t;
typedef int clockid_t;

#endif
