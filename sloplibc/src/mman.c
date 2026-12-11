/* Memory mapping for the framebuffer/tooling (mmap(2), munmap(2)); D-006. */

#include <errno.h>
#include <sys/mman.h>

#include "slop_syscall.h"

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset)
{
    long ret = slop_syscall6(SLOP_SYS_mmap, (long)addr, (long)length, (long)prot,
                             (long)flags, (long)fd, (long)offset);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return MAP_FAILED;
    }
    return (void *)ret;
}

int munmap(void *addr, size_t length)
{
    long ret = slop_syscall2(SLOP_SYS_munmap, (long)addr, (long)length);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
