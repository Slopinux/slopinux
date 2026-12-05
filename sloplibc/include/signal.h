#ifndef SLOP_SIGNAL_H
#define SLOP_SIGNAL_H

#include <sys/types.h>

/*
 * Signals and the kernel signal mask (signal(7), sigprocmask(2)). Slopinux components
 * that need events use signalfd(2) and poll(2) instead of asynchronous handlers, so
 * sigaction() only sets or reads the dispositions SIG_DFL and SIG_IGN (D-030).
 */

typedef struct {
    unsigned long bits;
} sigset_t;

#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

/* x86_64 Linux signal numbers (signal(7), D-006). */
#define SIGHUP   1
#define SIGINT   2
#define SIGQUIT  3
#define SIGILL   4
#define SIGTRAP  5
#define SIGABRT  6
#define SIGBUS   7
#define SIGFPE   8
#define SIGKILL  9
#define SIGUSR1  10
#define SIGSEGV  11
#define SIGUSR2  12
#define SIGPIPE  13
#define SIGALRM  14
#define SIGTERM  15
#define SIGSTKFLT 16
#define SIGCHLD  17
#define SIGCONT  18
#define SIGSTOP  19
#define SIGTSTP  20
#define SIGTTIN  21
#define SIGTTOU  22
#define SIGURG   23
#define SIGXCPU  24
#define SIGXFSZ  25
#define SIGVTALRM 26
#define SIGPROF  27
#define SIGWINCH 28
#define SIGIO    29
#define SIGPWR   30
#define SIGSYS   31

#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)

int sigemptyset(sigset_t *set);
int sigfillset(sigset_t *set);
int sigaddset(sigset_t *set, int signum);
int sigdelset(sigset_t *set, int signum);
int sigismember(const sigset_t *set, int signum);

/* Change the calling process's signal mask. Returns 0, or -1 with errno set. */
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset);

/* Store the blocked signals that are pending for the caller in `set` (sigpending(2));
 * they stay pending. Returns 0, or -1 with errno set (EINVAL for a NULL set). */
int sigpending(sigset_t *set);

/*
 * Signal dispositions (sigaction(2)). Only sa_handler SIG_DFL or SIG_IGN with an empty
 * sa_flags can be installed; a function handler is refused with EINVAL because
 * Slopinux has no asynchronous handlers (use signalfd). sa_mask is ignored for
 * SIG_DFL/SIG_IGN. `act` may be NULL to read the current disposition into `oldact`.
 * Returns 0, or -1 with errno set (EINVAL also for SIGKILL/SIGSTOP or a bad number).
 */
struct sigaction {
    void (*sa_handler)(int);
    sigset_t sa_mask;
    int sa_flags;
};

int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact);

/* Send `sig` to a process or process group (kill(2)). */
int kill(pid_t pid, int sig);

#endif
