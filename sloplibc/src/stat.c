#include <errno.h>
#include <stddef.h>
#include <sys/stat.h>

#include "slop_syscall.h"

/* The kernel writes this structure directly: catch any layout drift at build time. */
_Static_assert(sizeof(struct stat) == 144, "struct stat is 144 bytes on x86_64");
_Static_assert(offsetof(struct stat, st_mode) == 24, "st_mode offset");
_Static_assert(offsetof(struct stat, st_rdev) == 40, "st_rdev offset");
_Static_assert(offsetof(struct stat, st_size) == 48, "st_size offset");
_Static_assert(offsetof(struct stat, st_blocks) == 64, "st_blocks offset");
_Static_assert(offsetof(struct stat, st_atim) == 72, "st_atim offset");
_Static_assert(offsetof(struct stat, st_ctim) == 104, "st_ctim offset");

static int stat_result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int stat(const char *path, struct stat *buf)
{
    return stat_result(slop_syscall2(SLOP_SYS_stat, (long)path, (long)buf));
}

int fstat(int fd, struct stat *buf)
{
    return stat_result(slop_syscall2(SLOP_SYS_fstat, (long)fd, (long)buf));
}

int lstat(const char *path, struct stat *buf)
{
    return stat_result(slop_syscall2(SLOP_SYS_lstat, (long)path, (long)buf));
}
