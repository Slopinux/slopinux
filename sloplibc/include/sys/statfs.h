#ifndef SLOP_SYS_STATFS_H
#define SLOP_SYS_STATFS_H

#include <sys/types.h>

/*
 * Filesystem statistics (statfs(2), fstatfs(2)). Layout of the x86_64 Linux
 * `struct statfs`: 120 bytes, fixed by the kernel ABI (D-006).
 */
struct statfs {
    long f_type;
    long f_bsize;
    unsigned long f_blocks;
    unsigned long f_bfree;
    unsigned long f_bavail;
    unsigned long f_files;
    unsigned long f_ffree;
    int f_fsid[2];
    long f_namelen;
    long f_frsize;
    long f_flags;
    long f_spare[4];
};

/* Each returns 0, or -1 with errno set. */
int statfs(const char *path, struct statfs *buf);
int fstatfs(int fd, struct statfs *buf);

#endif
