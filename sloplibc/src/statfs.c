/*
 * Filesystem statistics (statfs(2), fstatfs(2)) for slopbox df.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/statfs.h>

#include "slop_syscall.h"

_Static_assert(sizeof(struct statfs) == 120, "struct statfs is 120 bytes");
_Static_assert(offsetof(struct statfs, f_blocks) == 16,
               "struct statfs f_blocks offset");
_Static_assert(offsetof(struct statfs, f_fsid) == 56,
               "struct statfs f_fsid offset");
_Static_assert(offsetof(struct statfs, f_frsize) == 72,
               "struct statfs f_frsize offset");

static int result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int statfs(const char *path, struct statfs *buf)
{
    return result(slop_syscall2(SLOP_SYS_statfs, (long)path, (long)buf));
}

int fstatfs(int fd, struct statfs *buf)
{
    return result(slop_syscall2(SLOP_SYS_fstatfs, (long)fd, (long)buf));
}
