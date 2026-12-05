/*
 * Signal masks and signalfd (signal(7), signalfd(2)), D-019. Slopinux blocks the
 * signals it cares about and reads them from a file descriptor instead of installing
 * asynchronous handlers.
 */

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <sys/signalfd.h>

#include "slop_syscall.h"

#define SLOP_NSIG 64
#define SLOP_SIGSET_SIZE 8UL

/* The kernel writes struct signalfd_siginfo directly; catch layout drift. */
_Static_assert(sizeof(struct signalfd_siginfo) == 128,
               "struct signalfd_siginfo is 128 bytes on x86_64");
_Static_assert(offsetof(struct signalfd_siginfo, ssi_status) == 40,
               "ssi_status offset");
_Static_assert(offsetof(struct signalfd_siginfo, ssi_ptr) == 48, "ssi_ptr offset");

static int valid_signal(int signum)
{
    return signum >= 1 && signum <= SLOP_NSIG;
}

int sigemptyset(sigset_t *set)
{
    if (set == NULL) {
        errno = EINVAL;
        return -1;
    }
    set->bits = 0;
    return 0;
}

int sigfillset(sigset_t *set)
{
    if (set == NULL) {
        errno = EINVAL;
        return -1;
    }
    set->bits = ~0UL;
    return 0;
}

int sigaddset(sigset_t *set, int signum)
{
    if (set == NULL || !valid_signal(signum)) {
        errno = EINVAL;
        return -1;
    }
    set->bits |= 1UL << (signum - 1);
    return 0;
}

int sigdelset(sigset_t *set, int signum)
{
    if (set == NULL || !valid_signal(signum)) {
        errno = EINVAL;
        return -1;
    }
    set->bits &= ~(1UL << (signum - 1));
    return 0;
}

int sigismember(const sigset_t *set, int signum)
{
    if (set == NULL || !valid_signal(signum)) {
        errno = EINVAL;
        return -1;
    }
    return (set->bits & (1UL << (signum - 1))) != 0;
}

int sigprocmask(int how, const sigset_t *set, sigset_t *oldset)
{
    long ret;

    if ((set == NULL && oldset == NULL) || how < SIG_BLOCK || how > SIG_SETMASK) {
        errno = EINVAL;
        return -1;
    }
    ret = slop_syscall4(SLOP_SYS_rt_sigprocmask, (long)how, (long)set,
                        (long)oldset, (long)SLOP_SIGSET_SIZE);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int sigpending(sigset_t *set)
{
    long ret;

    if (set == NULL) {
        errno = EINVAL;
        return -1;
    }
    ret = slop_syscall2(SLOP_SYS_rt_sigpending, (long)set, (long)SLOP_SIGSET_SIZE);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int signalfd(int fd, const sigset_t *mask, int flags)
{
    long ret;

    if (mask == NULL) {
        errno = EINVAL;
        return -1;
    }
    ret = slop_syscall4(SLOP_SYS_signalfd4, (long)fd, (long)mask,
                        (long)SLOP_SIGSET_SIZE, (long)flags);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

/* Kernel ABI for rt_sigaction(2) on x86_64 (D-006). */
struct kernel_sigaction {
    unsigned long handler;
    unsigned long flags;
    unsigned long restorer;
    unsigned long mask;
};

int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact)
{
    struct kernel_sigaction new_action = {0, 0, 0, 0};
    struct kernel_sigaction old_action = {0, 0, 0, 0};
    long ret;

    if (!valid_signal(signum)) {
        errno = EINVAL;
        return -1;
    }
    if (act != NULL) {
        if ((act->sa_handler != SIG_DFL && act->sa_handler != SIG_IGN) ||
            act->sa_flags != 0) {
            errno = EINVAL;
            return -1;
        }
        new_action.handler = act->sa_handler == SIG_IGN ? 1UL : 0UL;
    }
    ret = slop_syscall4(SLOP_SYS_rt_sigaction, (long)signum,
                        act != NULL ? (long)&new_action : 0L, (long)&old_action,
                        (long)SLOP_SIGSET_SIZE);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    if (oldact != NULL) {
        /* A handler can only come from outside Slopinux code; report it unchanged. */
        oldact->sa_handler = (void (*)(int))old_action.handler;
        oldact->sa_mask.bits = old_action.mask;
        oldact->sa_flags = (int)old_action.flags;
    }
    return 0;
}

int kill(pid_t pid, int sig)
{
    long ret = slop_syscall2(SLOP_SYS_kill, (long)pid, (long)sig);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
