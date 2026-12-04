/*
 * User and group identity syscalls (Stage 6 #2b): geteuid/getegid, the setuid and
 * setgid families, and supplementary groups. Thin wrappers over the x86_64 syscalls.
 */

#include <errno.h>
#include <stddef.h>
#include <unistd.h>

#include "slop_syscall.h"

static int result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

uid_t geteuid(void)
{
    return (uid_t)slop_syscall0(SLOP_SYS_geteuid);
}

gid_t getegid(void)
{
    return (gid_t)slop_syscall0(SLOP_SYS_getegid);
}

int setuid(uid_t uid)
{
    return result(slop_syscall1(SLOP_SYS_setuid, (long)uid));
}

int setgid(gid_t gid)
{
    return result(slop_syscall1(SLOP_SYS_setgid, (long)gid));
}

int seteuid(uid_t uid)
{
    return setresuid((uid_t)-1, uid, (uid_t)-1);
}

int setegid(gid_t gid)
{
    return setresgid((gid_t)-1, gid, (gid_t)-1);
}

int setreuid(uid_t ruid, uid_t euid)
{
    return result(slop_syscall2(SLOP_SYS_setreuid, (long)ruid, (long)euid));
}

int setregid(gid_t rgid, gid_t egid)
{
    return result(slop_syscall2(SLOP_SYS_setregid, (long)rgid, (long)egid));
}

int setresuid(uid_t ruid, uid_t euid, uid_t suid)
{
    return result(slop_syscall3(SLOP_SYS_setresuid, (long)ruid, (long)euid,
                                (long)suid));
}

int setresgid(gid_t rgid, gid_t egid, gid_t sgid)
{
    return result(slop_syscall3(SLOP_SYS_setresgid, (long)rgid, (long)egid,
                                (long)sgid));
}

int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid)
{
    return result(slop_syscall3(SLOP_SYS_getresuid, (long)ruid, (long)euid,
                                (long)suid));
}

int getresgid(gid_t *rgid, gid_t *egid, gid_t *sgid)
{
    return result(slop_syscall3(SLOP_SYS_getresgid, (long)rgid, (long)egid,
                                (long)sgid));
}

int getgroups(int size, gid_t list[])
{
    long ret = slop_syscall2(SLOP_SYS_getgroups, (long)size, (long)list);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

int setgroups(size_t size, const gid_t list[])
{
    if (size > 65536) {
        errno = EINVAL;
        return -1;
    }
    return result(slop_syscall2(SLOP_SYS_setgroups, (long)size, (long)list));
}
