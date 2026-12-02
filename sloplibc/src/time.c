/*
 * Clocks and sleeping: time, clock, clock_gettime, nanosleep, sleep, difftime (C17
 * 7.27.2, POSIX), D-016. Thin wrappers over clock_gettime(2) and nanosleep(2).
 */

#include <errno.h>
#include <stddef.h>
#include <time.h>
#include <unistd.h>

#include "slop_syscall.h"

int clock_gettime(clockid_t clock_id, struct timespec *tp)
{
    long ret = slop_syscall2(SLOP_SYS_clock_gettime, (long)clock_id, (long)tp);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

time_t time(time_t *t)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return -1;
    if (t != NULL)
        *t = ts.tv_sec;
    return ts.tv_sec;
}

/* Processor time in microseconds (CLOCKS_PER_SEC is 10^6); (clock_t)-1 if it cannot
 * be read or does not fit. */
clock_t clock(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0)
        return (clock_t)-1;
    if (ts.tv_sec > (0x7fffffffffffffffL - 999999) / 1000000)
        return (clock_t)-1;
    return ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
    long ret = slop_syscall2(SLOP_SYS_nanosleep, (long)req, (long)rem);

    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}

unsigned int sleep(unsigned int seconds)
{
    struct timespec req;
    struct timespec rem;

    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;
    if (nanosleep(&req, &rem) == 0)
        return 0;
    /* Interrupted: report the time left, rounded up to whole seconds. */
    return (unsigned int)rem.tv_sec + (rem.tv_nsec > 0 ? 1u : 0u);
}

double difftime(time_t time1, time_t time0)
{
    /* Subtract in integers when that cannot overflow, so the result is exact for any
     * difference up to 2^53 seconds; otherwise in double. */
    if ((time0 >= 0) == (time1 >= 0) || (time1 >= 0 && time1 - 0x7fffffffffffffffL <= time0) ||
        (time1 < 0 && time1 >= (-0x7fffffffffffffffL - 1) + time0))
        return (double)(time1 - time0);
    return (double)time1 - (double)time0;
}
