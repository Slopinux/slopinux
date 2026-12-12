/* The --hold wait of slopgfx, kept apart from main.c so it can be tested. */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include "hold.h"

int gfx_hold_wait(int fd, unsigned int seconds, long long (*now_ms)(void))
{
    long long start = now_ms();
    long long deadline;

    /* #151: without a working clock the deadline can never be reached. If the
     * clock fails at the start, sleep instead; the held signals stay blocked
     * and are delivered once the caller has restored KD_TEXT. */
    if (start < 0) {
        (void)sleep(seconds);
        return 0;
    }
    deadline = start + (long long)seconds * 1000LL;
    for (;;) {
        struct pollfd p = {.fd = fd, .events = POLLIN, .revents = 0};
        long long now = now_ms();
        long long remaining;
        int timeout;
        int ready;

        /* If the clock fails during the hold, end it rather than poll forever. */
        if (now < 0)
            return 0;
        remaining = deadline - now;
        if (remaining <= 0)
            return 0;
        timeout = remaining > 3600000LL ? 3600000 : (int)remaining;
        ready = poll(&p, 1, timeout);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (ready == 0)
            continue;
        if (p.revents & POLLIN) {
            struct signalfd_siginfo info;

            if (read(fd, &info, sizeof info) == (ssize_t)sizeof info)
                return (int)info.ssi_signo;
            return SIGTERM;
        }
        return 0;
    }
}
