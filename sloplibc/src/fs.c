/*
 * Filesystem and mount operations used by PID 1 (D-019): chdir, mkdir, mknod,
 * symlinks, readlink, umask, sync, mount and umount2; access for Slopsh `test` (D-029).
 */

#include <errno.h>
#include <stddef.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#include "slop_syscall.h"

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int chdir(const char *path)
{
    return (int)result(slop_syscall1(SLOP_SYS_chdir, (long)path));
}

int mkdir(const char *path, mode_t mode)
{
    return (int)result(slop_syscall2(SLOP_SYS_mkdir, (long)path, (long)mode));
}

int access(const char *path, int mode)
{
    return (int)result(slop_syscall2(SLOP_SYS_access, (long)path, (long)mode));
}

int rmdir(const char *path)
{
    return (int)result(slop_syscall1(SLOP_SYS_rmdir, (long)path));
}

int mknod(const char *path, mode_t mode, dev_t dev)
{
    /*
     * The kernel takes a 32-bit device number here and would silently drop the
     * high bits of a wider one (major above 4095), creating a different node.
     * For narrower numbers the 64-bit encoding of makedev() and the kernel's
     * 32-bit one are the same bits.
     */
    if (dev > 0xffffffffUL) {
        errno = EINVAL;
        return -1;
    }
    return (int)result(slop_syscall3(SLOP_SYS_mknod, (long)path, (long)mode,
                                    (long)dev));
}

int chmod(const char *path, mode_t mode)
{
    return (int)result(slop_syscall2(SLOP_SYS_chmod, (long)path, (long)mode));
}

int symlink(const char *target, const char *linkpath)
{
    return (int)result(slop_syscall2(SLOP_SYS_symlink, (long)target,
                                    (long)linkpath));
}

ssize_t readlink(const char *path, char *buf, size_t bufsiz)
{
    return (ssize_t)result(slop_syscall3(SLOP_SYS_readlink, (long)path, (long)buf,
                                         (long)bufsiz));
}

mode_t umask(mode_t mask)
{
    return (mode_t)slop_syscall1(SLOP_SYS_umask, (long)mask);
}

void sync(void)
{
    (void)slop_syscall0(SLOP_SYS_sync);
}

int mount(const char *source, const char *target, const char *filesystemtype,
          unsigned long mountflags, const void *data)
{
    return (int)result(slop_syscall5(SLOP_SYS_mount, (long)source, (long)target,
                                     (long)filesystemtype, (long)mountflags,
                                     (long)data));
}

int umount2(const char *target, int flags)
{
    return (int)result(slop_syscall2(SLOP_SYS_umount2, (long)target, (long)flags));
}

char *getcwd(char *buf, size_t size)
{
    long ret = slop_syscall2(SLOP_SYS_getcwd, (long)buf, (long)size);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return NULL;
    }
    return buf;
}

int rename(const char *oldpath, const char *newpath)
{
    return (int)result(slop_syscall2(SLOP_SYS_rename, (long)oldpath,
                                     (long)newpath));
}

int link(const char *oldpath, const char *newpath)
{
    return (int)result(slop_syscall2(SLOP_SYS_link, (long)oldpath,
                                     (long)newpath));
}

int chown(const char *path, uid_t owner, gid_t group)
{
    return (int)result(slop_syscall3(SLOP_SYS_chown, (long)path, (long)owner,
                                     (long)group));
}

int fchown(int fd, uid_t owner, gid_t group)
{
    return (int)result(slop_syscall3(SLOP_SYS_fchown, (long)fd, (long)owner,
                                     (long)group));
}

int fchmod(int fd, mode_t mode)
{
    return (int)result(slop_syscall2(SLOP_SYS_fchmod, (long)fd, (long)mode));
}

int utimensat(int dirfd, const char *path, const struct timespec times[2],
              int flags)
{
    return (int)result(slop_syscall4(SLOP_SYS_utimensat, (long)dirfd,
                                     (long)path, (long)times, (long)flags));
}
