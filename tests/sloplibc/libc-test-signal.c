/*
 * Signal mask and signalfd tests (D-019). No asynchronous handlers are installed:
 * signals are blocked, delivered as signalfd records and decoded by the test.
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <sys/signalfd.h>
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

        expect(kill(getpid(), SIGUSR1) == 0, "kill queues SIGUSR1");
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
    expect(signalfd(-1, NULL, 0) == -1, "signalfd rejects a NULL mask");
    expect(errno == EINVAL, "signalfd with a NULL mask sets EINVAL");

    expect(kill(getpid(), 0) == 0, "kill(pid, 0) probes the process");
    errno = 0;
    expect(kill(2147483647, 0) == -1, "kill of a missing pid fails");
    expect(errno == ESRCH, "kill of a missing pid sets ESRCH");
}

void test_signals(void)
{
    test_signal_sets();
    test_signalfd();
}
