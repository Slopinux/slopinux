#ifndef SLOP_SYS_MOUNT_H
#define SLOP_SYS_MOUNT_H

/* Mount flags and operations (mount(2), umount(2); D-006, D-019). */
#define MS_RDONLY      1UL
#define MS_NOSUID      2UL
#define MS_NODEV       4UL
#define MS_NOEXEC      8UL
#define MS_SYNCHRONOUS 16UL
#define MS_REMOUNT     32UL
#define MS_MANDLOCK    64UL
#define MS_DIRSYNC     128UL
#define MS_NOATIME     1024UL
#define MS_NODIRATIME  2048UL
#define MS_BIND        4096UL
#define MS_MOVE        8192UL
#define MS_REC         16384UL
#define MS_SILENT      32768UL
#define MS_PRIVATE     (1UL << 18)
#define MS_SLAVE       (1UL << 19)
#define MS_SHARED      (1UL << 20)
#define MS_RELATIME    (1UL << 21)
#define MS_STRICTATIME (1UL << 24)

#define MNT_FORCE       1
#define MNT_DETACH      2
#define MNT_EXPIRE      4
#define UMOUNT_NOFOLLOW 8

/*
 * Mount `source` on `target` as `filesystemtype` with `mountflags` and an optional
 * filesystem-specific data string. Returns 0, or -1 with errno set.
 */
int mount(const char *source, const char *target, const char *filesystemtype,
          unsigned long mountflags, const void *data);

int umount2(const char *target, int flags);

/*
 * Makes the mount at `new_root` the root mount of the caller's mount namespace and
 * moves the old root mount to `put_old` (pivot_root(2); "." for both, followed by
 * umount2(".", MNT_DETACH), detaches the old root). Returns 0, or -1 with errno set.
 */
int pivot_root(const char *new_root, const char *put_old);

#endif
