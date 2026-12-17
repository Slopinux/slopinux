/*
 * Proleptic Gregorian calendar arithmetic and the UTC conversions gmtime, gmtime_r and
 * timegm (C17 7.27.3, POSIX.1-2024), D-016.
 *
 * Dates are counted in 400-year eras of 146097 days, with years starting on 1 March
 * so that the leap day is the last day of the counting year; the day of the year is
 * then a fixed linear function of the month. All arithmetic is in 64-bit longs with
 * floor division, so negative times work.
 */

#include <errno.h>
#include <stddef.h>
#include <time.h>

#include "time-impl.h"

#define SECS_PER_DAY 86400L
#define DAYS_PER_ERA 146097L
/* Days from 0000-03-01 to 1970-01-01. */
#define EPOCH_SHIFT 719468L
#define INT_MAX_VALUE 2147483647L
#define INT_MIN_VALUE (-2147483647L - 1)

static long floor_div(long a, long b)
{
    long q = a / b;

    if ((a % b != 0) && ((a < 0) != (b < 0)))
        q--;
    return q;
}

long slop_days_from_civil(long y, int m, int d)
{
    long era;
    long yoe;
    long doy;
    long doe;

    if (m <= 2)
        y--; /* January and February belong to the previous counting year */
    era = floor_div(y, 400);
    yoe = y - era * 400;                                   /* 0..399 */
    doy = (153L * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1; /* 0..365, from 1 March */
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;           /* 0..146096 */
    return era * DAYS_PER_ERA + doe - EPOCH_SHIFT;
}

/* The inverse: year, month (1..12) and day (1..31) of a day number. */
static void civil_from_days(long z, long *y, int *m, int *d)
{
    long era;
    long doe;
    long yoe;
    long doy;
    long mp;

    z += EPOCH_SHIFT;
    era = floor_div(z, DAYS_PER_ERA);
    doe = z - era * DAYS_PER_ERA;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = yoe + era * 400 + (*m <= 2);
}

int slop_fill_tm(long t, long offset, struct tm *tm)
{
    long days;
    long secs;
    long y;
    int m;
    int d;

    /* |t| up to 2^63: adding an offset of at most a day only fails at the extremes. */
    if ((offset > 0 && t > 0x7fffffffffffffffL - offset) ||
        (offset < 0 && t < (-0x7fffffffffffffffL - 1) - offset)) {
        errno = EOVERFLOW;
        return -1;
    }
    t += offset;
    days = floor_div(t, SECS_PER_DAY);
    secs = t - days * SECS_PER_DAY;
    civil_from_days(days, &y, &m, &d);
    if (y - 1900 > INT_MAX_VALUE || y - 1900 < INT_MIN_VALUE) {
        errno = EOVERFLOW;
        return -1;
    }

    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = m - 1;
    tm->tm_mday = d;
    tm->tm_hour = (int)(secs / 3600);
    tm->tm_min = (int)(secs / 60 % 60);
    tm->tm_sec = (int)(secs % 60);
    tm->tm_wday = (int)(days - floor_div(days + 4, 7) * 7 + 4) % 7; /* 1970-01-01: Thu */
    tm->tm_yday = (int)(days - slop_days_from_civil(y, 1, 1));
    tm->tm_gmtoff = offset;
    return 0;
}

int slop_tm_to_seconds(const struct tm *tm, long *out)
{
    /* int fields: every product and sum below fits in a 64-bit long. */
    long mon = tm->tm_mon;
    long y = (long)tm->tm_year + 1900 + floor_div(mon, 12);
    long days;

    mon -= floor_div(mon, 12) * 12;
    days = slop_days_from_civil(y, (int)mon + 1, 1) + (long)tm->tm_mday - 1;
    *out = days * SECS_PER_DAY + (long)tm->tm_hour * 3600 + (long)tm->tm_min * 60 +
           (long)tm->tm_sec;
    return 0;
}

struct tm *gmtime_r(const time_t *timer, struct tm *result)
{
    if (slop_fill_tm(*timer, 0, result) != 0)
        return NULL;
    result->tm_isdst = 0;
    result->tm_zone = "UTC";
    return result;
}

struct tm *gmtime(const time_t *timer)
{
    static _Thread_local struct tm tm;

    return gmtime_r(timer, &tm);
}

time_t timegm(struct tm *tm)
{
    long t;
    struct tm out;

    if (slop_tm_to_seconds(tm, &t) != 0 || gmtime_r(&t, &out) == NULL)
        return -1;
    *tm = out;
    return t;
}
