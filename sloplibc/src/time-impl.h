#ifndef SLOP_TIME_IMPL_H
#define SLOP_TIME_IMPL_H

/* Shared by the calendar, time-zone and strftime code. */

#include <time.h>

/* Days since 1970-01-01 of the proleptic Gregorian date y-m-d (m in 1..12). */
long slop_days_from_civil(long y, int m, int d);

/*
 * Fills the broken-down fields of tm for t + offset seconds (offset east of UTC), and
 * tm_gmtoff = offset. tm_isdst and tm_zone are left to the caller. Returns 0, or -1
 * with errno EOVERFLOW if the year does not fit in an int.
 */
int slop_fill_tm(long t, long offset, struct tm *tm);

/*
 * Normalises tm's fields (months beyond 11, negative days, ...) into seconds since the
 * epoch as if tm were UTC. Returns 0, or -1 with errno EOVERFLOW.
 */
int slop_tm_to_seconds(const struct tm *tm, long *out);

#endif
