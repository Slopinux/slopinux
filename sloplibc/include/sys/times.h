#ifndef SLOP_SYS_TIMES_H
#define SLOP_SYS_TIMES_H

#include <sys/types.h>

/* Process times in clock ticks (times(2)); Linux x86_64 counts 100 ticks a second
 * (USER_HZ, part of the kernel ABI). */
struct tms {
    clock_t tms_utime;                 /* user CPU time of the caller */
    clock_t tms_stime;                 /* system CPU time of the caller */
    clock_t tms_cutime;                /* user time of waited-for children */
    clock_t tms_cstime;                /* system time of waited-for children */
};

#define SLOP_CLOCK_TICKS 100L

/*
 * Fills `buffer` (which may be NULL) and returns the ticks since an arbitrary
 * point in the past, or -1 with errno set (EFAULT for a bad pointer).
 */
clock_t times(struct tms *buffer);

#endif
