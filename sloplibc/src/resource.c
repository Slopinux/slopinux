/* Resource limits: getrlimit and setrlimit over the x86_64 syscalls (D-112). */

#include <errno.h>
#include <stddef.h>
#include <sys/resource.h>

#include "slop_syscall.h"

_Static_assert(sizeof(struct rlimit) == 16, "struct rlimit is the kernel's two longs");

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int getrlimit(int resource, struct rlimit *limit)
{
    return (int)result(slop_syscall2(SLOP_SYS_getrlimit, (long)resource, (long)limit));
}

int setrlimit(int resource, const struct rlimit *limit)
{
    return (int)result(slop_syscall2(SLOP_SYS_setrlimit, (long)resource, (long)limit));
}
