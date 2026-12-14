/*
 * Namespaces and root changes for SPAM's build sandbox (D-112): unshare, a fork that
 * starts the child in new namespaces, pivot_root, chroot and sethostname. Thin
 * wrappers over the x86_64 syscalls.
 */

#include <errno.h>
#include <sched.h>
#include <stddef.h>
#include <sys/mount.h>
#include <unistd.h>

#include "mutex.h"
#include "slop_syscall.h"

/* SIGCHLD: the exit signal of a clone child, as for fork(). */
#define SLOP_CLONE_SIGCHLD 17UL

#define SLOP_CLONE_NAMESPACES                                                        \
    ((unsigned long)(CLONE_NEWNS | CLONE_NEWCGROUP | CLONE_NEWUTS | CLONE_NEWIPC |   \
                     CLONE_NEWUSER | CLONE_NEWPID | CLONE_NEWNET))

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int unshare(int flags)
{
    return (int)result(slop_syscall1(SLOP_SYS_unshare, (long)flags));
}

pid_t slop_clone(unsigned long flags)
{
    if ((flags & ~SLOP_CLONE_NAMESPACES) != 0) {
        errno = EINVAL;
        return -1;
    }
    /* clone(flags, newsp, parent_tid, child_tid, tls) on x86_64. A null stack makes
     * the child run on a copy-on-write copy of this stack, as fork() does; nothing
     * else is shared, so returning through this frame in both processes is safe. */
    slop_mutex_lock(&slop_heap_mutex);
    long ret = slop_syscall5(SLOP_SYS_clone, (long)(flags | SLOP_CLONE_SIGCHLD), 0, 0, 0, 0);
    slop_mutex_unlock(&slop_heap_mutex);
    return (pid_t)result(ret);
}

int pivot_root(const char *new_root, const char *put_old)
{
    return (int)result(slop_syscall2(SLOP_SYS_pivot_root, (long)new_root, (long)put_old));
}

int chroot(const char *path)
{
    return (int)result(slop_syscall1(SLOP_SYS_chroot, (long)path));
}

int sethostname(const char *name, size_t len)
{
    return (int)result(slop_syscall2(SLOP_SYS_sethostname, (long)name, (long)len));
}
