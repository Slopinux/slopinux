/*
 * Test both synchronous signalfd delivery and asynchronous handler return.
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"

static void test_signal_sets(void)
{
    sigset_t set;
    sigset_t all;

    expect(sigemptyset(&set) == 0, "sigemptyset succeeds");
    expect(set.bits == 0, "sigemptyset clears every bit");
    expect(sigaddset(&set, SIGUSR1) == 0, "sigaddset adds SIGUSR1");
    expect(sigismember(&set, SIGUSR1) == 1, "SIGUSR1 is in the set");
    expect(sigismember(&set, SIGUSR2) == 0, "SIGUSR2 is not in the set");
    expect(sigdelset(&set, SIGUSR1) == 0, "sigdelset removes SIGUSR1");
    expect(sigismember(&set, SIGUSR1) == 0, "SIGUSR1 left the set");

    expect(sigfillset(&all) == 0, "sigfillset succeeds");
    expect(sigismember(&all, SIGTERM) == 1, "sigfillset contains SIGTERM");
    expect(sigismember(&all, SIGKILL) == 1, "sigfillset contains SIGKILL");

    errno = 0;
    expect(sigaddset(&set, 0) == -1, "sigaddset rejects signal 0");
    expect(errno == EINVAL, "sigaddset with signal 0 sets EINVAL");
    errno = 0;
    expect(sigaddset(&set, 65) == -1, "sigaddset rejects signal 65");
    expect(errno == EINVAL, "sigaddset with signal 65 sets EINVAL");
    errno = 0;
    expect(sigemptyset(NULL) == -1, "sigemptyset rejects NULL");
    expect(errno == EINVAL, "sigemptyset with NULL sets EINVAL");
}

static void test_signalfd(void)
{
    sigset_t set;
    sigset_t old;
    struct signalfd_siginfo info;
    struct pollfd pfd;
    int fd;

    expect(sigemptyset(&set) == 0, "signalfd: empty set");
    expect(sigaddset(&set, SIGUSR1) == 0, "signalfd: add SIGUSR1");
    expect(sigprocmask(SIG_BLOCK, &set, &old) == 0,
           "signalfd: block SIGUSR1");

    fd = signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    expect(fd >= 0, "signalfd creates a descriptor");
    if (fd >= 0) {
        errno = 0;
        expect(read(fd, &info, sizeof info) == -1,
               "an idle signalfd read fails");
        expect(errno == EAGAIN, "an idle non-blocking signalfd sets EAGAIN");

        {
            sigset_t pending;

            expect(sigpending(&pending) == 0, "sigpending succeeds");
            expect(sigismember(&pending, SIGUSR1) == 0,
                   "sigpending: SIGUSR1 is not pending yet");
            expect(kill(getpid(), SIGUSR1) == 0, "kill queues SIGUSR1");
            expect(sigpending(&pending) == 0, "sigpending succeeds again");
            expect(sigismember(&pending, SIGUSR1) == 1,
                   "sigpending reports the blocked SIGUSR1");
        }
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        expect(poll(&pfd, 1, 1000) == 1, "poll sees the pending signal");
        expect((pfd.revents & POLLIN) != 0, "poll reports POLLIN");
        expect(read(fd, &info, sizeof info) == (ssize_t)sizeof info,
               "signalfd read returns one record");
        expect(info.ssi_signo == SIGUSR1, "signalfd reports SIGUSR1");
        expect(info.ssi_pid == (unsigned int)getpid(),
               "signalfd reports the sender pid");
        expect(close(fd) == 0, "signalfd descriptor closes");
    }

    expect(sigprocmask(SIG_SETMASK, &old, NULL) == 0,
           "signalfd: restore the old mask");

    errno = 0;
    expect(sigprocmask(99, &set, NULL) == -1, "sigprocmask rejects a bad how");
    expect(errno == EINVAL, "sigprocmask with a bad how sets EINVAL");

    errno = 0;
    expect(sigpending(NULL) == -1 && errno == EINVAL,
           "sigpending rejects a NULL set");

    errno = 0;
    expect(signalfd(-1, NULL, 0) == -1, "signalfd rejects a NULL mask");
    expect(errno == EINVAL, "signalfd with a NULL mask sets EINVAL");

    expect(kill(getpid(), 0) == 0, "kill(pid, 0) probes the process");
    errno = 0;
    expect(kill(2147483647, 0) == -1, "kill of a missing pid fails");
    expect(errno == ESRCH, "kill of a missing pid sets ESRCH");
}

static volatile sig_atomic_t caught;
static unsigned char alternate[SIGSTKSZ];

static void handler(int signum)
{
    caught = signum;
}

static void detailed(int sig, siginfo_t *info, void *ctx)
{
    int saved = errno;
    stack_t current;
    sigset_t mask;
    if (sig == SIGUSR1 && info->si_signo == sig && info->si_pid == getpid() && ctx &&
        (uintptr_t)&current - (uintptr_t)alternate < sizeof alternate &&
        sigaltstack(NULL, &current) == 0 && (current.ss_flags & SS_ONSTACK) &&
        sigprocmask(SIG_SETMASK, NULL, &mask) == 0 && sigismember(&mask, SIGUSR2) == 1)
        caught = 1;
    errno = saved;
}

static int interrupt_read(int restart)
{
    int fds[2], status;
    if (pipe(fds) != 0)
        return 0;
    pid_t parent = getpid(), child = fork();
    if (child == 0) {
        const struct timespec delay = {0, 10000000};
        for (int i = 0; i < 3; i++)
            if (nanosleep(&delay, NULL) != 0 || kill(parent, SIGUSR1) != 0)
                _exit(1);
        _exit(!restart || write(fds[1], "x", 1) == 1 ? 0 : 1);
    }
    if (close(fds[1]) != 0 || child < 0) {
        if (close(fds[0]) != 0)
            _exit(1);
        return 0;
    }
    char byte;
    ssize_t n = read(fds[0], &byte, 1);
    int ok = (restart ? n == 1 && byte == 'x' : n == -1 && errno == EINTR) && caught == SIGUSR1;
    pid_t ret;
    do {
        ret = waitpid(child, &status, 0);
    } while (ret < 0 && errno == EINTR);
    return close(fds[0]) == 0 && ok && ret == child && WIFEXITED(status) && !WEXITSTATUS(status);
}

static void test_sigaction(void)
{
    struct sigaction ignore = {.sa_handler = SIG_IGN};
    struct sigaction defaults = {.sa_handler = SIG_DFL};
    struct sigaction old;
    struct sigaction catcher = {.sa_handler = handler};
    struct sigaction flagged = {.sa_handler = SIG_IGN, .sa_flags = 1};

    expect(sigaction(SIGUSR1, NULL, &old) == 0, "sigaction reads a disposition");
    expect(old.sa_handler == SIG_DFL, "SIGUSR1 starts with SIG_DFL");
    expect(sigaction(SIGUSR1, &ignore, &old) == 0, "sigaction installs SIG_IGN");
    expect(old.sa_handler == SIG_DFL, "sigaction returns the previous SIG_DFL");
    expect(kill(getpid(), SIGUSR1) == 0, "an ignored SIGUSR1 is sent");
    expect(sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_handler == SIG_IGN,
           "the process survives an ignored SIGUSR1 and reads SIG_IGN back");

    pid_t pid = fork();
    if (pid == 0)                      /* SIG_IGN is inherited by a child */
        _exit(sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_handler == SIG_IGN ? 0 : 1);
    int status = -1;
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "a forked child inherits SIG_IGN");

    expect(sigaction(SIGUSR1, &defaults, &old) == 0 && old.sa_handler == SIG_IGN,
           "sigaction restores SIG_DFL and returns SIG_IGN");
    pid = fork();
    if (pid == 0) {
        (void)kill(getpid(), SIGUSR1);
        _exit(0);
    }
    status = -1;
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) &&
           WTERMSIG(status) == SIGUSR1, "SIG_DFL SIGUSR1 terminates a child");

    errno = 0;
    expect(sigaction(SIGUSR1, &catcher, NULL) == 0 && interrupt_read(0),
           "returning handler interrupts blocking read with EINTR");
    catcher.sa_flags = SA_RESTART;
    caught = 0;
    expect(sigaction(SIGUSR1, &catcher, NULL) == 0 && interrupt_read(1),
           "SA_RESTART lets the same read complete after signals");
    stack_t stack = {alternate, 0, sizeof alternate}, previous;
    struct sigaction detail = {.sa_sigaction = detailed, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    caught = 0;
    if (sigaltstack(&stack, &previous) == 0) {
        expect(sigaddset(&detail.sa_mask, SIGUSR2) == 0 &&
               sigaction(SIGUSR1, &detail, &old) == 0 && old.sa_handler == handler &&
               raise(SIGUSR1) == 0 && caught == 1 &&
               sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_flags == detail.sa_flags &&
               old.sa_sigaction == detailed && old.sa_mask.bits == detail.sa_mask.bits,
               "SA_SIGINFO receives sender, mask and alternate stack");
        expect(sigaltstack(&previous, NULL) == 0, "restore signal stack");
    } else {
        expect(0, "install signal stack");
    }
    expect(sigaction(SIGUSR1, &defaults, NULL) == 0, "remove handler");
    errno = 0;
    expect(sigaction(SIGUSR1, &flagged, NULL) == -1 && errno == EINVAL,
           "sigaction refuses sa_flags with EINVAL");
    errno = 0;
    expect(sigaction(SIGKILL, &ignore, NULL) == -1 && errno == EINVAL,
           "sigaction of SIGKILL sets EINVAL");
    errno = 0;
    expect(sigaction(0, NULL, &old) == -1 && errno == EINVAL,
           "sigaction of signal 0 sets EINVAL");
    errno = 0;
    expect(sigaction(65, NULL, &old) == -1 && errno == EINVAL,
           "sigaction of signal 65 sets EINVAL");
    expect(sigaction(SIGKILL, NULL, &old) == 0 && old.sa_handler == SIG_DFL,
           "sigaction reads SIGKILL's disposition");
}

void test_signals(void)
{
    test_signal_sets();
    test_signalfd();
    test_sigaction();
}
