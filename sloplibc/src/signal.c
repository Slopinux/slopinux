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
#define SA_RESTORER 0x04000000UL
extern void slop_sigreturn(void);
_Static_assert(sizeof(siginfo_t) == 128 && offsetof(siginfo_t, si_addr) == 16, "siginfo ABI");
_Static_assert(sizeof(stack_t) == 24 && offsetof(stack_t, ss_size) == 16, "stack ABI");

int sigaltstack(const stack_t *stack, stack_t *old)
{
    long ret = slop_syscall2(SLOP_SYS_sigaltstack, (long)stack, (long)old);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

int raise(int sig)
{
    long pid = slop_syscall0(SLOP_SYS_getpid);
    long tid = slop_syscall0(SLOP_SYS_gettid);
    long ret = slop_syscall3(SLOP_SYS_tgkill, pid, tid, sig);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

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
        if (act->sa_flags & ~(SA_SIGINFO | SA_ONSTACK | SA_RESTART)) {
            errno = EINVAL;
            return -1;
        }
        new_action.handler = (unsigned long)act->sa_handler;
        new_action.mask = act->sa_mask.bits;
        new_action.flags = act->sa_flags | SA_RESTORER;
        new_action.restorer = (unsigned long)slop_sigreturn;
    }
    ret = slop_syscall4(SLOP_SYS_rt_sigaction, (long)signum,
                        act != NULL ? (long)&new_action : 0L, (long)&old_action,
                        (long)SLOP_SIGSET_SIZE);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    if (oldact != NULL) {
        oldact->sa_handler = (void (*)(int))old_action.handler;
        oldact->sa_mask.bits = old_action.mask;
        oldact->sa_flags = (int)(old_action.flags & ~SA_RESTORER);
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
