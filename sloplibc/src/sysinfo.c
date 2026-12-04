/*
 * Uname and process identity (uname(2), getuid(2), geteuid(2), getgid(2)).
 */

#include <errno.h>
#include <stddef.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "slop_syscall.h"

_Static_assert(sizeof(struct utsname) == 390, "struct utsname is 390 bytes");

int uname(struct utsname *buf)
{
    long ret = slop_syscall1(SLOP_SYS_uname, (long)buf);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

uid_t getuid(void)
{
    long ret = slop_syscall0(SLOP_SYS_getuid);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return (uid_t)-1;
    }
    return (uid_t)ret;
}

uid_t geteuid(void)
{
    long ret = slop_syscall0(SLOP_SYS_geteuid);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return (uid_t)-1;
    }
    return (uid_t)ret;
}

gid_t getgid(void)
{
    long ret = slop_syscall0(SLOP_SYS_getgid);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return (gid_t)-1;
    }
    return (gid_t)ret;
}
