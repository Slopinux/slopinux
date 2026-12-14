#ifndef SLOP_TIME_H
#define SLOP_TIME_H

#include <stddef.h>
#include <sys/types.h>

/*
 * Slopinux <time.h> (C17 7.27, POSIX), D-016, D-159. gmtime and localtime
 * each return per-thread storage. Time zones come from TZ (POSIX TZ strings and
 * RFC 8536 TZif files), defaulting to /etc/localtime, then UTC.
 */

#ifndef SLOP_TIMESPEC_DEFINED
#define SLOP_TIMESPEC_DEFINED
struct timespec {
    time_t tv_sec;
    long tv_nsec;
};
#endif

/* tm_gmtoff and tm_zone are POSIX.1-2024 members: seconds east of UTC, and the zone
 * abbreviation in effect. */
struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
};

#define CLOCKS_PER_SEC 1000000L

/* Kernel clock ids (clock_gettime(2); D-006). */
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3

time_t time(time_t *t);
clock_t clock(void);
int clock_gettime(clockid_t clock_id, struct timespec *tp);
int nanosleep(const struct timespec *req, struct timespec *rem);
double difftime(time_t time1, time_t time0);

/* UTC calendar. A time whose year does not fit in an int fails with EOVERFLOW. */
struct tm *gmtime(const time_t *timer);
struct tm *gmtime_r(const time_t *timer, struct tm *result);
time_t timegm(struct tm *tm);

/* Local time, following TZ. tm_zone can refer to thread-local storage:
 * copy before thread exit or a conversion with different zone rules.
 * Serialize environment changes and direct reads of these globals against
 * zone updates. Conversion functions synchronize the shared cache internally. */
extern char *tzname[2];
extern long timezone; /* seconds west of UTC of standard time */
extern int daylight;  /* nonzero if the zone ever uses daylight saving time */

void tzset(void);
struct tm *localtime(const time_t *timer);
struct tm *localtime_r(const time_t *timer, struct tm *result);
time_t mktime(struct tm *tm);

size_t strftime(char *s, size_t maxsize, const char *format, const struct tm *tm);

#endif
