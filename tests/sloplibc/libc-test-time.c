/*
 * Tests for <time.h> (Stage 2 #5, D-016): clocks and sleeping, the generated tables in
 * time-cases.h (gmtime, strftime, tzset globals, localtime and mktime for POSIX TZ
 * strings and TZif files), hostile TZif files, and a TZif fuzz loop.
 *
 * TZif files are written to the current directory (build/ on the host, the initramfs
 * root in QEMU) and selected with TZDIR="." and TZ=":<name>". POSIX TZ strings are
 * tested with TZDIR pointing at a directory that does not exist, so no file lookup
 * can succeed.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
#include "thread.h"
#include "time-cases.h"

static char what[256];
static size_t failures_named;

/* Reports a failure with a formatted message; names only the first few per table. */
static void fail_case(const char *fmt, long a, long b)
{
    if (failures_named < 12) {
        (void)snprintf(what, sizeof what, fmt, a, b);
        expect(0, what);
    }
    failures_named++;
}

static int tm_equal(const struct tm *got, const struct tm_want *w)
{
    return got->tm_sec == w->sec && got->tm_min == w->min && got->tm_hour == w->hour &&
           got->tm_mday == w->mday && got->tm_mon == w->mon && got->tm_year == w->year &&
           got->tm_wday == w->wday && got->tm_yday == w->yday &&
           got->tm_isdst == w->isdst && got->tm_gmtoff == w->gmtoff &&
           got->tm_zone != NULL && strcmp(got->tm_zone, w->zone) == 0;
}

static int write_file(const char *name, const unsigned char *data, unsigned long len)
{
    int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int ok;

    if (fd < 0)
        return -1;
    ok = write(fd, data, len) == (ssize_t)len;
    if (close(fd) != 0 || !ok)
        return -1;
    return 0;
}

static void select_zone(const struct tz_zone *z)
{
    static char value[256];

    if (z->is_file) {
        (void)setenv("TZDIR", ".", 1);
        (void)snprintf(value, sizeof value, ":%s", z->value);
        (void)setenv("TZ", value, 1);
    } else {
        (void)setenv("TZDIR", "./slop-no-zoneinfo", 1);
        (void)setenv("TZ", z->value, 1);
    }
    tzset();
}

static void *change_calendar(void *arg)
{
    time_t later = 86400;
    char text[] = "worker:next";
    char *first = strtok(text, ":");
    char *second = strtok(NULL, ":");
    struct tm *utc = gmtime(&later);
    tzset();
    struct tm *local = localtime(&later);

    return first == text && second == text + 7 && utc != NULL && utc->tm_mday == 2 &&
           local != NULL && local->tm_hour == 2 && strcmp(local->tm_zone, "NEW") == 0
               ? arg : NULL;
}

static void test_calendar_isolation(void)
{
    struct slop_thread thread = {0};
    time_t epoch = 0;
    char text[] = "parent:rest";
    void *result = NULL;
    struct tm saved;

    expect(setenv("TZDIR", "./slop-no-zoneinfo", 1) == 0 && setenv("TZ", "OLD0", 1) == 0,
           "select creator zone");
    expect(strtok(text, ":") == text, "start creator token stream");
    struct tm *utc = gmtime(&epoch);
    struct tm *local = localtime(&epoch);
    if (utc == NULL || local == NULL || localtime_r(&epoch, &saved) == NULL ||
        setenv("TZ", "NEW-2", 1) != 0 ||
        slop_thread_start(&thread, change_calendar, &thread) != 0) {
        expect(0, "start calendar isolation worker");
        return;
    }
    if (slop_thread_join(&thread, &result) != 0)
        _exit(1);
    expect(result == &thread, "worker has its own token stream and calendar");
    expect(strtok(NULL, ":") == text + 7, "worker preserves creator strtok position");
    expect(utc->tm_mday == 1, "worker preserves creator gmtime result");
    expect(local->tm_mday == 1 && local->tm_hour == 0, "worker preserves creator localtime result");
    expect(strcmp(saved.tm_zone, "OLD") == 0 && strcmp(local->tm_zone, "OLD") == 0,
           "worker zone reload preserves creator tm_zone");
}

static void test_clocks(void)
{
    struct timespec a;
    struct timespec b;
    struct timespec req;
    time_t t1;
    time_t t2;
    clock_t c1;
    clock_t c2;
    volatile unsigned long spin = 0;
    long elapsed;

    expect(clock_gettime(CLOCK_REALTIME, &a) == 0 && a.tv_sec > 1600000000L,
           "CLOCK_REALTIME is after 2020");
    expect(a.tv_nsec >= 0 && a.tv_nsec < 1000000000L, "tv_nsec is in range");
    t1 = time(NULL);
    expect(time(&t2) >= t1 && t2 >= t1 && t1 >= a.tv_sec, "time() agrees with the clock");

    expect(clock_gettime(CLOCK_MONOTONIC, &a) == 0, "CLOCK_MONOTONIC");
    req.tv_sec = 0;
    req.tv_nsec = 20000000L; /* 20 ms */
    expect(nanosleep(&req, NULL) == 0, "nanosleep 20 ms");
    expect(clock_gettime(CLOCK_MONOTONIC, &b) == 0, "CLOCK_MONOTONIC again");
    elapsed = (b.tv_sec - a.tv_sec) * 1000000000L + (b.tv_nsec - a.tv_nsec);
    expect(elapsed >= 20000000L, "nanosleep sleeps at least the requested time");
    expect(sleep(0) == 0, "sleep(0) returns 0");

    c1 = clock();
    while (spin < 30000000UL)
        spin++;
    c2 = clock();
    expect(c1 >= 0 && c2 > c1, "clock() advances with CPU work");

    errno = 0;
    req.tv_sec = 0;
    req.tv_nsec = 1000000000L;
    expect(nanosleep(&req, NULL) == -1 && errno == EINVAL,
           "nanosleep with tv_nsec = 10^9 fails with EINVAL");
    errno = 0;
    req.tv_sec = -1;
    req.tv_nsec = 0;
    expect(nanosleep(&req, NULL) == -1 && errno == EINVAL,
           "nanosleep with a negative time fails with EINVAL");
    errno = 0;
    expect(clock_gettime(12345, &a) == -1 && errno == EINVAL,
           "clock_gettime of an unknown clock fails with EINVAL");
    errno = 0;
    expect(clock_gettime(CLOCK_REALTIME, NULL) == -1 && errno == EFAULT,
           "clock_gettime into NULL fails with EFAULT");

    expect(difftime(10, 3) == 7.0 && difftime(3, 10) == -7.0, "difftime");
    expect(difftime(0x7fffffffffffffffL, -1) == 9223372036854775808.0,
           "difftime past LONG_MAX is computed in double");
    expect(difftime(1L << 53, -(1L << 53)) == 18014398509481984.0, "difftime of 2^54");
}

static void test_gmtime(void)
{
    size_t n = sizeof gmtime_cases / sizeof gmtime_cases[0];
    size_t i;
    size_t bad = 0;

    failures_named = 0;
    for (i = 0; i < n; i++) {
        const struct gmtime_case *c = &gmtime_cases[i];
        struct tm tm;
        struct tm *r;
        time_t t = c->t;
        struct tm_want w = c->want;

        errno = 0;
        r = gmtime_r(&t, &tm);
        if (!c->ok) {
            if (r != NULL || errno != EOVERFLOW) {
                fail_case("gmtime_r(%ld) must fail with EOVERFLOW", c->t, 0);
                bad++;
            }
            continue;
        }
        w.zone = "UTC"; /* glibc says "GMT"; Slopinux says "UTC" (D-016) */
        if (r != &tm || !tm_equal(&tm, &w)) {
            fail_case("gmtime_r(%ld) fields", c->t, 0);
            bad++;
            continue;
        }
        /* timegm inverts it. */
        {
            struct tm copy = tm;

            if (timegm(&copy) != t || !tm_equal(&copy, &w)) {
                fail_case("timegm of gmtime_r(%ld)", c->t, 0);
                bad++;
            }
        }
    }
    expect(bad == 0, "every gmtime case matches");
    expect(gmtime(&(time_t){0}) != NULL && gmtime(&(time_t){0})->tm_year == 70,
           "gmtime(0) is 1970");
}

static void test_strftime(void)
{
    static const char *const fmt =
        "%a|%A|%b|%B|%c|%C|%d|%D|%e|%F|%g|%G|%h|%H|%I|%j|%m|%M|%n|%p|%r|%R|%S|%t|%T|"
        "%u|%U|%V|%w|%W|%x|%X|%y|%Y|%z|%Z|%%|%Ec|%EC|%Ex|%EX|%Ey|%EY|%Od|%Oe|%OH|%OI|"
        "%Om|%OM|%OS|%Ou|%OU|%OV|%Ow|%OW|%Oy|%q|%Ed|%s";
    size_t n = sizeof strftime_cases / sizeof strftime_cases[0];
    size_t i;
    size_t bad = 0;
    char buf[1024];
    struct tm tm;

    failures_named = 0;
    (void)setenv("TZDIR", "./slop-no-zoneinfo", 1);
    (void)setenv("TZ", "UTC0", 1); /* %s uses mktime */
    for (i = 0; i < n; i++) {
        const struct strftime_case *c = &strftime_cases[i];
        size_t len;

        memset(&tm, 0, sizeof tm);
        tm.tm_sec = c->tm.sec;
        tm.tm_min = c->tm.min;
        tm.tm_hour = c->tm.hour;
        tm.tm_mday = c->tm.mday;
        tm.tm_mon = c->tm.mon;
        tm.tm_year = c->tm.year;
        tm.tm_wday = c->tm.wday;
        tm.tm_yday = c->tm.yday;
        tm.tm_isdst = c->tm.isdst;
        tm.tm_gmtoff = c->tm.gmtoff;
        tm.tm_zone = c->tm.zone;
        len = strftime(buf, sizeof buf, fmt, &tm);
        if (len != strlen(c->want) || strcmp(buf, c->want) != 0) {
            if (failures_named < 4) {
                (void)snprintf(what, sizeof what, "strftime at %ld: got [%.200s]", c->t, buf);
                expect(0, what);
                (void)snprintf(what, sizeof what, "                   want [%.200s]", c->want);
                expect(0, what);
            }
            failures_named++;
            bad++;
        }
    }
    expect(bad == 0, "every strftime case matches");

    /* Too small a buffer: 0, as C requires; exactly enough room works. */
    memset(&tm, 0, sizeof tm);
    tm.tm_year = 124;
    tm.tm_mday = 2;
    expect(strftime(buf, 10, "%Y-%m-%d", &tm) == 0, "strftime into a short buffer is 0");
    expect(strftime(buf, 11, "%Y-%m-%d", &tm) == 10 && strcmp(buf, "2024-01-02") == 0,
           "strftime into an exact buffer");
    expect(strftime(buf, 0, "x", &tm) == 0, "strftime with maxsize 0");
    expect(strftime(buf, sizeof buf, "", &tm) == 0 && buf[0] == '\0',
           "strftime of an empty format");
    /* Out-of-range names never index outside the tables. */
    tm.tm_wday = 9;
    tm.tm_mon = -3;
    expect(strftime(buf, sizeof buf, "%a %A %b %B", &tm) == 7 && strcmp(buf, "? ? ? ?") == 0,
           "strftime prints ? for out-of-range names");
    /* A caller-supplied LONG_MIN offset must not be negated in signed arithmetic. */
    memset(&tm, 0, sizeof tm);
    tm.tm_gmtoff = -9223372036854775807L - 1; /* LONG_MIN (sloplibc has no limits.h) */
    expect(strftime(buf, sizeof buf, "%z", &tm) == 19 &&
               strcmp(buf, "-256204778801521530") == 0,
           "strftime %z of the LONG_MIN gmtoff does not overflow");
}

static void test_zones(void)
{
    size_t nz = sizeof tz_zones / sizeof tz_zones[0];
    size_t nl = sizeof local_cases / sizeof local_cases[0];
    size_t nm = sizeof mktime_cases / sizeof mktime_cases[0];
    size_t i;
    size_t bad_globals = 0;
    size_t bad_local = 0;
    size_t bad_mktime = 0;

    for (i = 0; i < sizeof tz_files / sizeof tz_files[0]; i++) {
        expect(write_file(tz_files[i].name, tz_files[i].data, tz_files[i].len) == 0,
               "write a test TZif file");
    }

    failures_named = 0;
    for (i = 0; i < nz; i++) {
        select_zone(&tz_zones[i]);
        if (strcmp(tzname[0], tz_zones[i].tzname0) != 0 ||
            strcmp(tzname[1], tz_zones[i].tzname1) != 0 ||
            timezone != tz_zones[i].timezone || daylight != tz_zones[i].daylight) {
            fail_case("tzname/timezone/daylight of zone %ld (timezone %ld)", (long)i, timezone);
            bad_globals++;
        }
    }
    expect(bad_globals == 0, "tzname, timezone and daylight match for every zone");

    failures_named = 0;
    for (i = 0; i < nl; i++) {
        const struct local_case *c = &local_cases[i];
        struct tm tm;
        time_t t = c->t;

        if (i == 0 || c->zone != local_cases[i - 1].zone)
            select_zone(&tz_zones[c->zone]);
        if (localtime_r(&t, &tm) != &tm || !tm_equal(&tm, &c->want)) {
            fail_case("localtime_r in zone %ld at %ld", c->zone, c->t);
            bad_local++;
        }
    }
    expect(bad_local == 0, "every localtime case matches");

    failures_named = 0;
    for (i = 0; i < nm; i++) {
        const struct mktime_case *c = &mktime_cases[i];
        struct tm tm;
        time_t t;

        if (i == 0 || c->zone != mktime_cases[i - 1].zone)
            select_zone(&tz_zones[c->zone]);
        memset(&tm, 0, sizeof tm);
        tm.tm_sec = c->sec;
        tm.tm_min = c->min;
        tm.tm_hour = c->hour;
        tm.tm_mday = c->mday;
        tm.tm_mon = c->mon;
        tm.tm_year = c->year;
        tm.tm_isdst = c->isdst;
        t = mktime(&tm);
        if (t != c->want_t || !tm_equal(&tm, &c->want)) {
            fail_case("mktime case %ld (zone %ld)", (long)i, c->zone);
            bad_mktime++;
        }
    }
    expect(bad_mktime == 0, "every mktime case matches");
}

/* Local time of t in the current TZ; checks offset, DST flag and abbreviation. */
static int zone_is(time_t t, long off, int isdst, const char *abbr)
{
    struct tm tm;

    return localtime_r(&t, &tm) == &tm && tm.tm_gmtoff == off && tm.tm_isdst == isdst &&
           strcmp(tm.tm_zone, abbr) == 0;
}

static void use_file(const char *name)
{
    static char value[128];

    (void)setenv("TZDIR", ".", 1);
    (void)snprintf(value, sizeof value, ":%s", name);
    (void)setenv("TZ", value, 1);
    tzset();
}

static void use_posix(const char *value)
{
    (void)setenv("TZDIR", "./slop-no-zoneinfo", 1);
    (void)setenv("TZ", value, 1);
    tzset();
}

/* Keep TZ fixed while a worker forces reloads of the same file. Each pair
 * of returned names must stay usable across the other conversion. */
static int check_seasons(void)
{
    const time_t winter = 1700000000L, summer = 1720000000L;
    struct tm a, b;

    return localtime_r(&winter, &a) == &a && localtime_r(&summer, &b) == &b &&
           strcmp(a.tm_zone, "CET") == 0 && strcmp(b.tm_zone, "CEST") == 0 &&
           mktime(&a) == winter && mktime(&b) == summer;
}

struct zone_worker {
    int started;
    int stop;
    int failed;
};

static void *reload_zone(void *arg)
{
    struct zone_worker *w = arg;

    for (;;) {
        tzset();
        if (!check_seasons()) {
            __atomic_store_n(&w->failed, 1, __ATOMIC_RELEASE);
            break;
        }
        __atomic_store_n(&w->started, 1, __ATOMIC_RELEASE);
        if (__atomic_load_n(&w->stop, __ATOMIC_ACQUIRE))
            break;
    }
    return arg;
}

static void test_zone_workers(void)
{
    struct slop_thread thread = {0};
    struct zone_worker worker = {0};
    void *result = NULL;
    int ok = 1;

    use_posix("CET-1CEST,M3.5.0,M10.5.0/3");
    expect(check_seasons(), "POSIX standard and daylight names stay distinct");
    use_file("slop-tz-warsawish");
    expect(setenv("TZDIR", "./slop-no-zoneinfo", 1) == 0 &&
           zone_is(1700000000L, 0, 0, "UTC") &&
           setenv("TZDIR", ".", 1) == 0 && check_seasons(),
           "TZDIR changes invalidate the zone cache even with unchanged TZ");
    if (slop_thread_start(&thread, reload_zone, &worker) != 0) {
        expect(0, "start TZif reload worker");
        return;
    }
    for (int i = 0; i < 3000; i++) {
        const struct timespec tick = {0, 1000000};

        if (__atomic_load_n(&worker.started, __ATOMIC_ACQUIRE))
            break;
        if (nanosleep(&tick, NULL) != 0 && errno != EINTR)
            break;
    }
    /* Keep both threads active together: the worker reloads until stop, and the
     * creator yields the CPU periodically so a one-CPU run still interleaves. */
    for (int i = 0; i < 4096 && ok; i++) {
        ok &= check_seasons();
        if ((i & 63) == 63) {
            const struct timespec tick = {0, 100000};

            (void)nanosleep(&tick, NULL);
        }
    }
    __atomic_store_n(&worker.stop, 1, __ATOMIC_RELEASE);
    if (slop_thread_join(&thread, &result) != 0)
        _exit(1);
    expect(ok && result == &worker &&
           !__atomic_load_n(&worker.failed, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&worker.started, __ATOMIC_ACQUIRE),
           "localtime_r and mktime during TZif reloads");
}

/* RFC 8536 behaviour where glibc differs (D-016). */
static void test_rfc8536(void)
{
    /* "DST all year" (RFC 8536 3.3.1), as a footer and as a TZ string: daylight
     * time at every instant, including the last hours of the year. */
    use_file("slop-tz-allyear");
    expect(zone_is(1672531200L, -14400, 1, "EDT") && zone_is(1672549199L, -14400, 1, "EDT") &&
           zone_is(1688169600L, -14400, 1, "EDT"), "all-year DST footer: always EDT");
    expect(strcmp(tzname[0], "EST") == 0 && strcmp(tzname[1], "EDT") == 0 &&
           timezone == 18000 && daylight == 1, "all-year DST footer: globals");
    use_posix("EST5EDT,0/0,J365/25");
    expect(zone_is(0, -14400, 1, "EDT") && zone_is(1672531200L, -14400, 1, "EDT") &&
           zone_is(1704067199L, -14400, 1, "EDT"), "all-year DST string: always EDT");

    /* No transitions: the footer rule applies to every time (RFC 8536 3.2). */
    use_file("slop-tz-notrans");
    expect(zone_is(1808620775L, 0, 1, "+00") && zone_is(1704067200L, -3600, 0, "-01"),
           "footer without transitions applies");
    expect(strcmp(tzname[0], "-01") == 0 && strcmp(tzname[1], "+00") == 0 &&
           timezone == 3600 && daylight == 1, "footer without transitions: globals");

    /* Before the first transition, time type 0 applies (here a DST type). */
    use_file("slop-tz-type0dst");
    expect(zone_is(0, 7200, 1, "XDT") && zone_is(1700000000L, 3600, 0, "XST"),
           "time type 0 before the first transition");
    expect(strcmp(tzname[0], "XST") == 0 && timezone == -3600 && daylight == 1,
           "type-0 DST zone: globals (daylight: DST was used)");
}

/*
 * POSIX rules as DST periods (D-016, PR #10 review). Expected values are glibc's,
 * except where noted.
 */
static void test_rule_periods(void)
{
    /* A period whose end (Dec 31 + 26 h, + 48 h, day 365 + 25 h) runs past the next
     * year's start must not cut that year's period short: before the fix these were
     * reported as standard time for most of the year. */
    use_posix("EST5EDT,0/0,J365/26");
    expect(zone_is(1720000000L, -14400, 1, "EDT"), "J365/26: July is EDT");
    use_posix("EST5EDT,0/0,J365/48");
    expect(zone_is(1736000000L, -14400, 1, "EDT"), "J365/48: January is EDT");
    use_posix("AAA-14:45BBB,0/0,365/25");
    expect(zone_is(1720000000L, 56700, 1, "BBB"), "365/25 with a +14:45 zone: July is BBB");

    /* Across the new year the periods overlap, so DST continues. glibc evaluates each
     * UTC year on its own and reports a few hours of EST here. */
    use_posix("EST5EDT,0/0,J365/26");
    expect(zone_is(1735696800L, -14400, 1, "EDT"), "J365/26: DST continues over 1 January");

    /* A southern period crossing the new year (Dec 31 23:00 to Jan 1 + 50 h). */
    use_posix("AAA-10BBB,J365/23,J1/50");
    expect(zone_is(1704024000L, 36000, 0, "AAA") && zone_is(1704027600L, 39600, 1, "BBB") &&
           zone_is(1704204000L, 39600, 1, "BBB") && zone_is(1704207600L, 36000, 0, "AAA"),
           "southern period over the new year: both edges");

    /* Periods reach into neighbouring years: one starting 48 hours before 1 January
     * already covers 31 December (glibc only consults that year's own rule and says
     * standard time), and a period from 6 January to 4 January of the next year
     * covers 2 January two calendar years after the year it began in. */
    use_posix("AAA-10BBB,J1/-48,J100");
    expect(zone_is(1735596000L, 39600, 1, "BBB"), "a period starting before 1 January");
    use_posix("AAA-10BBB,J365/150,J365/100");
    expect(zone_is(1735743600L, 39600, 1, "BBB"), "a period that began two years earlier");

    /* A rule whose start and end swap order between years: in 2016 the end (Aug 22
     * 02:00) precedes the start (Aug 22 23:00), so DST runs until the end in August
     * 2017. glibc judges 2017 on its own and says standard time. */
    use_posix("AAA1:45BBB,235/-1,M8.4.1");
    expect(zone_is(1497688915L, -2700, 1, "BBB"), "order-swapping rule: DST until the next end");
}

static time_t mk(int y, int mon, int d, int h, int mi, int isdst, struct tm *out)
{
    memset(out, 0, sizeof *out);
    out->tm_year = y - 1900;
    out->tm_mon = mon - 1;
    out->tm_mday = d;
    out->tm_hour = h;
    out->tm_min = mi;
    out->tm_isdst = isdst;
    return mktime(out);
}

/* Repeated and skipped wall-clock times without a DST hint (D-016): the earliest
 * instant, and after a gap. */
static void test_mktime_unclear(void)
{
    struct tm tm;

    use_posix("CET-1CEST,M3.5.0,M10.5.0/3");
    expect(mk(2022, 10, 30, 2, 30, -1, &tm) == 1667089800L && tm.tm_isdst == 1,
           "repeated 02:30 in autumn: the earlier, CEST instant");
    expect(mk(2022, 10, 30, 2, 30, 0, &tm) == 1667093400L && tm.tm_isdst == 0,
           "repeated 02:30 with tm_isdst 0: the CET instant");
    expect(mk(2022, 3, 27, 2, 30, -1, &tm) == 1648344600L && tm.tm_hour == 3 &&
           tm.tm_min == 30 && tm.tm_isdst == 1, "skipped 02:30 in spring lands at 03:30 CEST");
    use_posix("AEST-10AEDT,M10.1.0,M4.1.0/3");
    expect(mk(2022, 4, 3, 2, 30, -1, &tm) == 1648913400L && tm.tm_isdst == 1,
           "southern repeated hour: the earlier, AEDT instant");
    use_posix("IST-1GMT0,M10.5.0,M3.5.0/1");
    expect(mk(2022, 3, 27, 1, 0, -1, &tm) == 1648342800L && tm.tm_hour == 2,
           "negative-DST zone: a skipped hour lands after the gap");
    /* No DST in the zone, DST requested: the conventional hour ahead. */
    use_posix("UTC0");
    expect(mk(2024, 6, 1, 12, 0, 1, &tm) == 1717239600L && tm.tm_hour == 11 &&
           tm.tm_isdst == 0, "tm_isdst 1 in a zone without DST presumes an hour ahead");
}

static void test_tz_selection(void)
{
    static const char *const invalid[] = {"garbage", "AB1", "EST", "EST5EDT,M3", "EST25",
                                          "EST5EDT,M13.1.0,M11.1.0", "<AB>5", "EST5EDT,J0,J5",
                                          ":slop-tz-missing", ":../etc/x", ""};
    static char longtz[2000];
    struct tm tm;
    time_t t = 1700000000L;
    size_t i;

    for (i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        use_posix(invalid[i]);
        expect(zone_is(t, 0, 0, "UTC") && strcmp(tzname[0], "UTC") == 0 && timezone == 0 &&
               daylight == 0, "an invalid TZ falls back to UTC");
    }
    memset(longtz, 'A', sizeof longtz - 1);
    longtz[sizeof longtz - 1] = '\0';
    use_posix(longtz);
    expect(zone_is(t, 0, 0, "UTC"), "a 2000-byte TZ falls back to UTC");

    /* A changed TZ is picked up without an explicit tzset. */
    (void)setenv("TZ", "XXX-14", 1);
    expect(localtime_r(&t, &tm) != NULL && tm.tm_gmtoff == 50400, "TZ change seen (1)");
    (void)setenv("TZ", "YYY+12", 1);
    expect(localtime_r(&t, &tm) != NULL && tm.tm_gmtoff == -43200, "TZ change seen (2)");
    expect(localtime(&t) != NULL && localtime(&t)->tm_gmtoff == -43200, "localtime()");

    /* TZ unset: /etc/localtime, else UTC (the image has no /etc/localtime yet). */
    (void)unsetenv("TZ");
    tzset();
    if (libc_test_is_init) {
        expect(zone_is(t, 0, 0, "UTC"), "TZ unset without /etc/localtime is UTC");
    } else {
        struct tm a;
        struct tm b;
        int fd = open("/etc/localtime", O_RDONLY);

        if (fd >= 0) {
            (void)close(fd);
            expect(localtime_r(&t, &a) != NULL, "localtime with TZ unset");
            (void)setenv("TZ", ":/etc/localtime", 1);
            expect(localtime_r(&t, &b) != NULL && a.tm_gmtoff == b.tm_gmtoff &&
                   strcmp(a.tm_zone, b.tm_zone) == 0, "TZ unset reads /etc/localtime");
        }
    }

    /* A relative zone name may not leave TZDIR, even when the file exists: the copy
     * one directory up (still under build/ on the host, / in QEMU) is refused. */
    expect(write_file("../slop-tz-dotdot", tz_files[0].data, tz_files[0].len) == 0,
           "write a zone file in the parent directory");
    (void)setenv("TZDIR", ".", 1);
    (void)setenv("TZ", ":../slop-tz-dotdot", 1);
    tzset();
    expect(zone_is(t, 0, 0, "UTC"), "a relative name with .. is refused");
    (void)setenv("TZ", ":./slop-tz-warsawish", 1);
    tzset();
    expect(zone_is(t, 3600, 0, "CET"), "a relative name without .. loads");
    expect(unlink("../slop-tz-dotdot") == 0, "remove the parent-directory zone file");

    use_posix("UTC0");
    {
        char buf[16];

        memset(&tm, 0, sizeof tm);
        tm.tm_year = 1 - 1900;
        expect(strftime(buf, sizeof buf, "%C|%Y", &tm) == 4 && strcmp(buf, "00|1") == 0,
               "%C of year 1 is 00 (C17: two digits)");
        tm.tm_year = 999 - 1900;
        expect(strftime(buf, sizeof buf, "%C", &tm) == 2 && strcmp(buf, "09") == 0,
               "%C of year 999 is 09");
    }
}

/* Offsets inside a TZif image: version-2+ data block parts. */
struct tzif_layout {
    unsigned long v2;    /* start of the second header */
    unsigned long times, idx, types, chars, footer;
    unsigned long timecnt, typecnt, charcnt;
};

static unsigned long rd32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | p[3];
}

static void layout(const unsigned char *d, struct tzif_layout *l)
{
    unsigned long tc = rd32(d + 32), ty = rd32(d + 36), ch = rd32(d + 40);
    unsigned long v1 = tc * 5 + ty * 6 + ch + rd32(d + 28) * 8 + rd32(d + 20) + rd32(d + 24);

    l->v2 = 44 + v1;
    l->timecnt = rd32(d + l->v2 + 32);
    l->typecnt = rd32(d + l->v2 + 36);
    l->charcnt = rd32(d + l->v2 + 40);
    l->times = l->v2 + 44;
    l->idx = l->times + l->timecnt * 8;
    l->types = l->idx + l->timecnt;
    l->chars = l->types + l->typecnt * 6;
    l->footer = l->chars + l->charcnt + 2 * l->typecnt;
}

static unsigned char image[8192];

/* Writes the corrupted image and checks that the zone falls back to UTC. */
static void expect_rejected(unsigned long len, const char *what)
{
    expect(write_file("slop-tz-bad", image, len) == 0, "write a corrupted TZif file");
    use_file("slop-tz-bad");
    expect(zone_is(1700000000L, 0, 0, "UTC") && strcmp(tzname[0], "UTC") == 0, what);
}

static void test_hostile_files(void)
{
    const struct tz_file *f = &tz_files[0]; /* slop-tz-warsawish, version 2 */
    unsigned long len = f->len;
    struct tzif_layout l;

    expect(len < sizeof image && f->data[4] == '2', "the base TZif file is version 2");
    if (len >= sizeof image)
        return;
    layout(f->data, &l);

#define RESET() memcpy(image, f->data, len)
    RESET();
    expect(write_file("slop-tz-bad", image, len) == 0, "write the intact copy");
    use_file("slop-tz-bad");
    expect(zone_is(1700000000L, 3600, 0, "CET"), "the intact copy loads");

    RESET(); image[0] = 'X';                      expect_rejected(len, "bad magic is rejected");
    RESET(); image[4] = '5';                      expect_rejected(len, "unknown version is rejected");
    RESET();                                      expect_rejected(len - 1, "a truncated file is rejected");
    RESET(); image[len] = 'x';                    expect_rejected(len + 1, "trailing bytes are rejected");
    RESET();                                      expect_rejected(40, "a short header is rejected");
    RESET(); image[l.v2 + 31] = 1;                expect_rejected(len, "leap-second records are rejected");
    RESET(); image[l.v2 + 35] = 0xff;             expect_rejected(len, "an oversized timecnt is rejected");
    RESET(); image[l.v2 + 36] = 1;                expect_rejected(len, "typecnt above 256 is rejected");
    RESET(); memcpy(image + l.times + 8, f->data + l.times, 8);
                                                  expect_rejected(len, "unsorted transition times are rejected");
    RESET(); image[l.idx] = (unsigned char)l.typecnt;
                                                  expect_rejected(len, "a type index out of range is rejected");
    RESET(); image[l.types + 5] = (unsigned char)l.charcnt;
                                                  expect_rejected(len, "an abbreviation index out of range is rejected");
    RESET(); image[l.types + 4] = 2;              expect_rejected(len, "an isdst value of 2 is rejected");
    RESET(); image[l.types] = 0x7f;               expect_rejected(len, "an offset beyond 26 hours is rejected");
    RESET(); image[l.chars + l.charcnt - 1] = 'Z'; expect_rejected(len, "an unterminated abbreviation is rejected");
    RESET(); image[l.footer + l.typecnt * 0] = 2; expect_rejected(len, "an isstd value of 2 is rejected");
    RESET(); image[len - 1] = 'x';                expect_rejected(len, "a footer without its newline is rejected");
    RESET(); image[len - 2] = '!';                expect_rejected(len, "an invalid footer TZ string is rejected");
    /* A NUL after "CET-1CEST" would leave a valid, shorter TZ string. */
    RESET(); image[l.footer + 1 + 9] = '\0';     expect_rejected(len, "a NUL inside the footer is rejected");
    RESET(); image[l.v2 + 4] = '3';               expect_rejected(len, "mismatched header versions are rejected");
#undef RESET
}

static unsigned char big_image[2 * 44 + 7 + 2001 * 9 + 20 + 2];

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/*
 * Writes a minimal version-2 TZif file with n transitions alternating between AAA
 * (+1h) and BBB (+2h, DST), 1000 s apart from t = 10^6. Built here rather than stored
 * because the data is large and regular.
 */
static int write_many_transitions(const char *name, unsigned long n)
{
    unsigned char *p = big_image;
    unsigned long i;
    static const unsigned char types[12] = {0, 0, 0x0e, 0x10, 0, 0, 0, 0, 0x1c, 0x20, 1, 4};

    /* Header 1 and a minimal version-1 block (one type, one character). */
    memset(p, 0, 44);
    memcpy(p, "TZif2", 5);
    put32(p + 36, 1);
    put32(p + 40, 1);
    p += 44;
    memset(p, 0, 7);
    p += 7;
    /* Header 2 and the 64-bit block. */
    memset(p, 0, 44);
    memcpy(p, "TZif2", 5);
    put32(p + 32, n);
    put32(p + 36, 2);
    put32(p + 40, 8);
    p += 44;
    for (i = 0; i < n; i++, p += 8) {
        put32(p, 0);
        put32(p + 4, 1000000UL + i * 1000UL);
    }
    for (i = 0; i < n; i++)
        *p++ = (unsigned char)(i % 2);
    memcpy(p, types, sizeof types);
    p += sizeof types;
    memcpy(p, "AAA\0BBB\0", 8);
    p += 8;
    *p++ = '\n';
    *p++ = '\n';
    return write_file(name, big_image, (unsigned long)(p - big_image));
}

/* Well-formed files one step beyond a limit are refused (each would otherwise
 * overflow a table); one step inside loads. */
static void test_limits(void)
{
    static const char *const over[] = {"slop-tz-leap", "slop-tz-257types", "slop-tz-2001times",
                                       "slop-tz-513chars"};
    size_t i;

    expect(write_many_transitions("slop-tz-2000times", 2000) == 0 &&
           write_many_transitions("slop-tz-2001times", 2001) == 0,
           "write the 2000- and 2001-transition files");
    for (i = 0; i < sizeof over / sizeof over[0]; i++) {
        use_file(over[i]);
        expect(zone_is(1700000000L, 0, 0, "UTC"), "a file beyond a limit falls back to UTC");
    }
    use_file("slop-tz-256types");
    expect(zone_is(1000255L, 255 * 60, 0, "ZZZ"), "256 time types load");
    use_file("slop-tz-2000times");
    expect(zone_is(1000000L + 1999L * 1000L, 7200, 1, "BBB") &&
           zone_is(1000000L + 1998L * 1000L, 3600, 0, "AAA"), "2000 transitions load");
    use_file("slop-tz-512chars");
    expect(zone_is(1700000000L, 3600, 0, "AAA"), "512 abbreviation bytes load");
}

/* Every table file fits the image buffer: 14 files, 300 mutations each. */
#define FUZZ_FILES 14UL

/* Random corruption must never crash, hang or produce out-of-range fields. */
static void test_fuzz(void)
{
    unsigned long state = 0x9e3779b97f4a7c15UL;
    size_t file;
    int iter;
    int ok = 1;
    unsigned long runs = 0;

    for (file = 0; file < sizeof tz_files / sizeof tz_files[0]; file++) {
        const struct tz_file *f = &tz_files[file];

        if (f->len > sizeof image)
            continue;
        for (iter = 0; iter < 300; iter++) {
            int k;
            int flips;
            unsigned long len = f->len;

            memcpy(image, f->data, len);
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            flips = 1 + (int)(state % 4);
            for (k = 0; k < flips; k++) {
                state ^= state << 13;
                state ^= state >> 7;
                state ^= state << 17;
                image[state % len] ^= (unsigned char)(1u << ((state >> 32) % 8));
            }
            if (state % 7 == 0)
                len = (state >> 20) % len; /* sometimes truncate as well */
            if (write_file("slop-tz-fuzz", image, len) != 0) {
                ok = 0;
                continue;
            }
            runs++;
            use_file("slop-tz-fuzz");
            {
                static const time_t probes[] = {-2000000000L, 0, 1700000000L, 4000000000L};
                size_t p;

                for (p = 0; p < 4; p++) {
                    struct tm tm;
                    time_t back;

                    if (localtime_r(&probes[p], &tm) == NULL || tm.tm_sec < 0 ||
                        tm.tm_sec > 59 || tm.tm_min < 0 || tm.tm_min > 59 ||
                        tm.tm_hour < 0 || tm.tm_hour > 23 || tm.tm_zone == NULL ||
                        tm.tm_gmtoff < -89999 || tm.tm_gmtoff > 93599)
                        ok = 0;
                    back = mktime(&tm);
                    (void)back;
                }
            }
        }
    }
    expect(ok, "corrupted TZif files: no crash, sane fields");
    expect(runs == 300 * FUZZ_FILES, "every fuzz iteration ran");
}

void test_time(void)
{
    test_clocks();
    test_calendar_isolation();
    test_gmtime();
    test_strftime();
    test_zones();
    test_zone_workers();
    test_rfc8536();
    test_rule_periods();
    test_mktime_unclear();
    test_tz_selection();
    test_hostile_files();
    test_limits();
    test_fuzz();
    (void)unsetenv("TZ");
    (void)unsetenv("TZDIR");
}
