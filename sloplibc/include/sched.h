#ifndef SLOP_SCHED_H
#define SLOP_SCHED_H

#include <sys/types.h>

/*
 * Namespaces (namespaces(7), unshare(2), clone(2)). x86_64 Linux flag values,
 * defined here instead of the kernel UAPI headers (D-006).
 */
#define CLONE_VM        0x00000100
#define CLONE_FS        0x00000200
#define CLONE_FILES     0x00000400
#define CLONE_SIGHAND   0x00000800
#define CLONE_THREAD    0x00010000
#define CLONE_NEWNS     0x00020000
#define CLONE_SYSVSEM   0x00040000
#define CLONE_NEWCGROUP 0x02000000
#define CLONE_NEWUTS    0x04000000
#define CLONE_NEWIPC    0x08000000
#define CLONE_NEWUSER   0x10000000
#define CLONE_NEWPID    0x20000000
#define CLONE_NEWNET    0x40000000

/* Moves the calling process into new namespaces (or unshares CLONE_FILES/CLONE_FS/
 * CLONE_SYSVSEM state). Returns 0, or -1 with errno set. */
int unshare(int flags);

/*
 * Slopinux's fork with namespace flags (D-112): the child starts in new namespaces of
 * the kinds in `flags` and continues on a copy of the caller's stack, exactly like
 * fork(); its exit is reported to the parent with SIGCHLD. Only the CLONE_NEW* flags
 * above are accepted; any other bit (sharing memory, files, signal handlers, threads)
 * fails with EINVAL without a system call. Returns the child's pid in the parent and
 * 0 in the child, or -1 with errno set.
 */
pid_t slop_clone(unsigned long flags);

#endif
