#ifndef SLOP_SIGNAL_H
#define SLOP_SIGNAL_H

#include <stddef.h>
#include <sys/types.h>

/*
 * Signals and the kernel signal mask (signal(7), sigprocmask(2)). Slopinux components
 * that need events prefer signalfd(2) and poll(2). Asynchronous handlers
 * must only use async-signal-safe operations. fork() is not async-signal-safe
 * here: it takes the heap lock and other internal libc locks. POSIX listed it
 * as async-signal-safe until the 2024 edition.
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

#define SA_SIGINFO  4
#define SA_ONSTACK  0x08000000
#define SA_RESTART  0x10000000
#define SS_ONSTACK 1
#define SS_DISABLE 2
#define MINSIGSTKSZ 2048
#define SIGSTKSZ 65536

typedef int sig_atomic_t;
typedef struct {
    void *ss_sp;
    int ss_flags;
    size_t ss_size;
} stack_t;

/* Linux x86_64: only the fault address and sender fields are exposed. */
typedef struct {
    int si_signo, si_errno, si_code;
    union {
        void *si_addr;
        struct { pid_t si_pid; uid_t si_uid; };
        unsigned char reserved[112];
    };
} siginfo_t;

struct sigaction {
    union {
        void (*sa_handler)(int);
        void (*sa_sigaction)(int, siginfo_t *, void *);
    };
    sigset_t sa_mask;
    int sa_flags;
};

int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact);
int sigaltstack(const stack_t *stack, stack_t *old);
int raise(int sig);

/* Send `sig` to a process or process group (kill(2)). */
int kill(pid_t pid, int sig);

#endif
