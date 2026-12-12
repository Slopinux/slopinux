/* Anonymous in-memory files (memfd_create(2)): SPAM's download sinks (D-118). */

#include <errno.h>
#include <sys/mman.h>

#include "slop_syscall.h"

int memfd_create(const char *name, unsigned int flags)
{
    long ret = slop_syscall2(SLOP_SYS_memfd_create, (long)name, (long)flags);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}
