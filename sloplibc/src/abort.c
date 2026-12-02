/*
 * abort (C17 7.22.4.1, POSIX), D-016.
 */

#include <stdlib.h>
#include <unistd.h>

#include "slop_syscall.h"

/* Kernel ABI for rt_sigprocmask(2) and rt_sigaction(2) on x86_64 (D-006). */
#define SLOP_SIGABRT 6
#define SLOP_SIG_UNBLOCK 1
#define SLOP_SIGSET_SIZE 8UL

struct slop_kernel_sigaction {
    unsigned long handler; /* 0 is SIG_DFL */
    unsigned long flags;
    unsigned long restorer;
    unsigned long mask;
};

static void raise_abort(void)
{
    long tid = slop_syscall0(SLOP_SYS_gettid);

    (void)slop_syscall3(SLOP_SYS_tgkill, slop_syscall0(SLOP_SYS_getpid), tid,
                        SLOP_SIGABRT);
}

/*
 * Ends the process with SIGABRT, even if SIGABRT is blocked, ignored or caught by a
 * handler that returns. stdio buffers are not flushed. A process the signal cannot
 * kill (PID 1 ignores default-action signals) exits with status 127 instead, which a
 * parent can tell apart from a death by SIGABRT.
 */
void abort(void)
{
    unsigned long set = 1UL << (SLOP_SIGABRT - 1);
    struct slop_kernel_sigaction dfl = {0, 0, 0, 0};

    (void)slop_syscall4(SLOP_SYS_rt_sigprocmask, SLOP_SIG_UNBLOCK, (long)&set, 0,
                        (long)SLOP_SIGSET_SIZE);
    raise_abort();

    /* Still here: the signal was ignored or a handler returned. Restore the default
     * action and try again. */
    (void)slop_syscall4(SLOP_SYS_rt_sigaction, SLOP_SIGABRT, (long)&dfl, 0,
                        (long)SLOP_SIGSET_SIZE);
    raise_abort();

    _exit(127);
}
