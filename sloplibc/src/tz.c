/*
 * Time zones: tzset, localtime, localtime_r, mktime, tzname/timezone/daylight
 * (C17 7.27.3, POSIX), D-016.
 *
 * TZ selects the zone:
 *   unset            /etc/localtime if it is a valid TZif file, else UTC
 *   ""               UTC
 *   ":name"          a TZif file only
 *   anything else    a TZif file if one loads, else a POSIX TZ string
 * A file name is absolute, or relative to TZDIR (default /usr/share/zoneinfo); a
 * relative name with a ".." component is refused. TZif files (RFC 8536, versions 1-4)
 * are hostile input: every count, index, offset and abbreviation is validated, and a
 * file that fails any check, or carries leap-second records, is not used. Anything
 * that does not load or parse gives UTC.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "env.h"
#include "mutex.h"
#include "time-impl.h"

#define TZ_MAX_TIMES 2000   /* real zones have a few hundred */
#define TZ_MAX_TYPES 256    /* RFC 8536 limit */
#define TZ_MAX_CHARS 512
#define TZ_MAX_FILE 65536
#define TZ_MAX_NAME 32      /* zone abbreviation */
#define TZ_MAX_VALUE 1024   /* cached TZ value */
#define TZ_MAX_PATH 1024
#define UTOFF_MIN (-89999L) /* RFC 8536: utoff SHOULD be in [-89999, 93599] */
#define UTOFF_MAX 93599L
#define DEFAULT_TZDIR "/usr/share/zoneinfo"

struct rule_date {
    char kind; /* 'J': Jn, 'N': n, 'M': Mm.w.d */
    int a;     /* J/N day, or M month */
    int b;     /* M week */
    int c;     /* M weekday */
    long time; /* seconds after local midnight (may be negative or above 24h) */
};

struct posix_tz {
    char std[TZ_MAX_NAME + 1];
    char dst[TZ_MAX_NAME + 1];
    long std_off; /* seconds east of UTC */
    long dst_off;
    int has_dst;
    struct rule_date start;
    struct rule_date end;
};

static struct {
    int valid;                     /* state matches cached TZ */
    int tz_set;                    /* TZ was set when cached */
    char tz_value[TZ_MAX_VALUE];
    int tz_long;                   /* the TZ value was too long to cache */
    char dir[TZ_MAX_PATH];         /* effective TZDIR, empty if too long */

    int file;                      /* a TZif file is loaded */
    long times[TZ_MAX_TIMES];
    unsigned char idx[TZ_MAX_TIMES];
    int timecnt;
    long type_off[TZ_MAX_TYPES];
    unsigned char type_dst[TZ_MAX_TYPES];
    unsigned short type_abbr[TZ_MAX_TYPES];
    int typecnt;
    char chars[TZ_MAX_CHARS + 1];

    int has_rule;                  /* rule below is used (POSIX TZ or TZif footer) */
    struct posix_tz rule;
} tz;

static unsigned char file_buf[TZ_MAX_FILE + 1];
static char name_std[TZ_MAX_NAME + 1] = "UTC";
static char name_dst[TZ_MAX_NAME + 1] = "UTC";

char *tzname[2] = {name_std, name_dst};
long timezone;
int daylight;

/* ------------------------------------------------------------------------- */
/* POSIX TZ strings (POSIX XBD 8.3, with the RFC 8536 3.3.1 extensions). */

static int is_alpha(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Zone abbreviation: 3+ letters, or <...> with letters, digits, '+' and '-'. */
static const char *parse_name(const char *p, char *out)
{
    size_t n = 0;

    if (*p == '<') {
        p++;
        while (is_alpha(*p) || is_digit(*p) || *p == '+' || *p == '-') {
            if (n >= TZ_MAX_NAME)
                return NULL;
            out[n++] = *p++;
        }
        if (*p != '>' || n < 3)
            return NULL;
        p++;
    } else {
        while (is_alpha(*p)) {
            if (n >= TZ_MAX_NAME)
                return NULL;
            out[n++] = *p++;
        }
        if (n < 3)
            return NULL;
    }
    out[n] = '\0';
    return p;
}

/* Decimal number of at most `max_digits` digits, not above `max`. */
static const char *parse_number(const char *p, int max_digits, long max, long *out)
{
    long v = 0;
    int n = 0;

    while (is_digit(*p) && n < max_digits) {
        v = v * 10 + (*p++ - '0');
        n++;
    }
    if (n == 0 || is_digit(*p) || v > max)
        return NULL;
    *out = v;
    return p;
}

/* [+|-]hh[:mm[:ss]] in seconds; hours up to max_hours. */
static const char *parse_hms(const char *p, long max_hours, long *out)
{
    long sign = 1;
    long h;
    long m = 0;
    long s = 0;

    if (*p == '+' || *p == '-') {
        if (*p == '-')
            sign = -1;
        p++;
    }
    p = parse_number(p, 3, max_hours, &h);
    if (p == NULL)
        return NULL;
    if (*p == ':') {
        p = parse_number(p + 1, 2, 59, &m);
        if (p == NULL)
            return NULL;
        if (*p == ':') {
            p = parse_number(p + 1, 2, 59, &s);
            if (p == NULL)
                return NULL;
        }
    }
    *out = sign * (h * 3600 + m * 60 + s);
    return p;
}

static const char *parse_date(const char *p, struct rule_date *d)
{
    long a;
    long b;
    long c;

    if (*p == 'J') {
        p = parse_number(p + 1, 3, 365, &a);
        if (p == NULL || a < 1)
            return NULL;
        d->kind = 'J';
        d->a = (int)a;
    } else if (*p == 'M') {
        p = parse_number(p + 1, 2, 12, &a);
        if (p == NULL || a < 1 || *p != '.')
            return NULL;
        p = parse_number(p + 1, 1, 5, &b);
        if (p == NULL || b < 1 || *p != '.')
            return NULL;
        p = parse_number(p + 1, 1, 6, &c);
        if (p == NULL)
            return NULL;
        d->kind = 'M';
        d->a = (int)a;
        d->b = (int)b;
        d->c = (int)c;
    } else {
        p = parse_number(p, 3, 365, &a);
        if (p == NULL)
            return NULL;
        d->kind = 'N';
        d->a = (int)a;
    }
    d->time = 7200; /* default 02:00:00 */
    if (*p == '/') {
        /* RFC 8536 allows -167..167 hours here. */
        p = parse_hms(p + 1, 167, &d->time);
        if (p == NULL)
            return NULL;
    }
    return p;
}

/* Parses a complete TZ string into r; returns 0, or -1 if it is not valid. */
static int parse_posix(const char *p, struct posix_tz *r)
{
    long off;

    memset(r, 0, sizeof *r);
    p = parse_name(p, r->std);
    if (p == NULL)
        return -1;
    p = parse_hms(p, 24, &off);
    if (p == NULL)
        return -1;
    r->std_off = -off; /* POSIX offsets are west of UTC */
    if (*p == '\0')
        return 0;

    p = parse_name(p, r->dst);
    if (p == NULL)
        return -1;
    r->has_dst = 1;
    r->dst_off = r->std_off + 3600;
    if (*p != ',' && *p != '\0') {
        p = parse_hms(p, 24, &off);
        if (p == NULL)
            return -1;
        r->dst_off = -off;
    }
    if (*p == '\0') {
        /* No rule: the US rule since 2007, as other C libraries assume. */
        p = ",M3.2.0,M11.1.0";
    }
    if (*p != ',')
        return -1;
    p = parse_date(p + 1, &r->start);
    if (p == NULL || *p != ',')
        return -1;
    p = parse_date(p + 1, &r->end);
    if (p == NULL || *p != '\0')
        return -1;
    return 0;
}

static int is_leap(long y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

/* Local wall-clock seconds (as if UTC) at which the rule date occurs in year y. */
static long rule_local(long y, const struct rule_date *d)
{
    long jan1 = slop_days_from_civil(y, 1, 1);
    long day;

    if (d->kind == 'J') {
        day = jan1 + d->a - 1 + (is_leap(y) && d->a >= 60 ? 1 : 0);
    } else if (d->kind == 'N') {
        day = jan1 + d->a;
    } else {
        static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        long first = slop_days_from_civil(y, d->a, 1);
        int first_wday = (int)(((first + 4) % 7 + 7) % 7);
        int len = mdays[d->a - 1] + (d->a == 2 && is_leap(y) ? 1 : 0);
        int mday = 1 + (d->c - first_wday + 7) % 7 + 7 * (d->b - 1);

        if (mday > len)
            mday -= 7; /* week 5 means the last such weekday */
        day = first + mday - 1;
    }
    return day * 86400 + d->time;
}

enum { ABBR_UTC = -2, ABBR_RULE = -1 };

struct zone_info {
    long off;
    int isdst;
    int abbr; /* TZif character-table index or ABBR_* */
};

/*
 * The rule's state at t (UTC). Each year k has one DST period: [start_k, end_k) when
 * the end falls after the start, or [start_k, end_k+1) when it falls before (a
 * southern-hemisphere rule, where DST spans the new year). t is in DST if it lies in
 * any period that can reach it. Periods that overlap or touch simply merge, so an end
 * that runs past the next year's start (rule times go up to 167 hours) cannot cut a
 * later period short, and RFC 8536's "DST all year" (an end exactly at the next start)
 * stays in DST. A period whose end equals its start is empty.
 */
static int rule_in_dst(const struct posix_tz *r, long t, long y)
{
    long k;

    /* Rule times reach at most a week into a neighbouring year, so periods that
     * start in years y-2..y+1 are the only ones that can contain t. */
    for (k = y - 2; k <= y + 1; k++) {
        /* The start is in standard time, the end in daylight time. */
        long start = rule_local(k, &r->start) - r->std_off;
        long end = rule_local(k, &r->end) - r->dst_off;

        if (end < start)
            end = rule_local(k + 1, &r->end) - r->dst_off;
        if (end > start && start <= t && t < end)
            return 1;
    }
    return 0;
}

static void rule_info(const struct posix_tz *r, long t, struct zone_info *zi)
{
    struct tm tmp;

    zi->off = r->std_off;
    zi->isdst = 0;
    zi->abbr = ABBR_RULE;
    if (!r->has_dst)
        return;
    if (slop_fill_tm(t, r->std_off, &tmp) != 0)
        return;
    if (rule_in_dst(r, t, (long)tmp.tm_year + 1900)) {
        zi->off = r->dst_off;
        zi->isdst = 1;
    }
}

/* ------------------------------------------------------------------------- */
/* TZif files (RFC 8536). */

static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

static long be32s(const unsigned char *p)
{
    unsigned long u = be32(p);

    return u >= 0x80000000UL ? (long)u - 0x100000000L : (long)u;
}

static long be64s(const unsigned char *p)
{
    unsigned long u = (be32(p) << 32) | be32(p + 4);

    return (long)u;
}

/* Is there a NUL among the n bytes at p? */
static int has_nul(const unsigned char *p, unsigned long n)
{
    unsigned long i;

    for (i = 0; i < n; i++) {
        if (p[i] == 0)
            return 1;
    }
    return 0;
}

struct tzif_header {
    unsigned long isutcnt, isstdcnt, leapcnt, timecnt, typecnt, charcnt;
};

static void read_header(const unsigned char *p, struct tzif_header *h)
{
    h->isutcnt = be32(p + 20);
    h->isstdcnt = be32(p + 24);
    h->leapcnt = be32(p + 28);
    h->timecnt = be32(p + 32);
    h->typecnt = be32(p + 36);
    h->charcnt = be32(p + 40);
}

/* Size of a data block; counts are at most 2^32 - 1, so this cannot overflow. */
static unsigned long block_size(const struct tzif_header *h, unsigned long tsize)
{
    return h->timecnt * tsize + h->timecnt + h->typecnt * 6 + h->charcnt +
           h->leapcnt * (tsize + 4) + h->isstdcnt + h->isutcnt;
}

/* Validates and loads one data block (times of tsize bytes). Returns 0 or -1. */
static int load_block(const unsigned char *p, const struct tzif_header *h,
                      unsigned long tsize)
{
    unsigned long i;
    const unsigned char *types;
    const unsigned char *chars;

    if (h->typecnt == 0 || h->typecnt > TZ_MAX_TYPES || h->charcnt == 0 ||
        h->charcnt > TZ_MAX_CHARS || h->timecnt > TZ_MAX_TIMES ||
        (h->isutcnt != 0 && h->isutcnt != h->typecnt) ||
        (h->isstdcnt != 0 && h->isstdcnt != h->typecnt))
        return -1;
    if (h->leapcnt != 0)
        return -1; /* leap-second ("right/") zones are not supported */

    for (i = 0; i < h->timecnt; i++) {
        long t = tsize == 8 ? be64s(p + i * 8) : be32s(p + i * 4);

        if (i > 0 && t <= tz.times[i - 1])
            return -1; /* must be strictly ascending */
        tz.times[i] = t;
    }
    p += h->timecnt * tsize;
    for (i = 0; i < h->timecnt; i++) {
        if (p[i] >= h->typecnt)
            return -1;
        tz.idx[i] = p[i];
    }
    p += h->timecnt;
    types = p;
    chars = p + h->typecnt * 6;
    memcpy(tz.chars, chars, h->charcnt);
    tz.chars[h->charcnt] = '\0';
    for (i = 0; i < h->typecnt; i++) {
        long off = be32s(types + i * 6);
        unsigned char isdst = types[i * 6 + 4];
        unsigned char ai = types[i * 6 + 5];

        if (off < UTOFF_MIN || off > UTOFF_MAX || isdst > 1 || ai >= h->charcnt)
            return -1;
        /* The abbreviation must end with a NUL inside the character block. */
        if (!has_nul(chars + ai, h->charcnt - ai))
            return -1;
        tz.type_off[i] = off;
        tz.type_dst[i] = isdst;
        tz.type_abbr[i] = ai;
    }
    p = chars + h->charcnt + h->leapcnt * (tsize + 4);
    for (i = 0; i < h->isstdcnt + h->isutcnt; i++) {
        if (p[i] > 1)
            return -1;
    }
    tz.timecnt = (int)h->timecnt;
    tz.typecnt = (int)h->typecnt;
    return 0;
}

/* Parses the TZif image in file_buf[0..len). Returns 0 or -1; on success tz holds
 * the zone (and tz.has_rule its footer). */
static int parse_tzif(unsigned long len)
{
    const unsigned char *p = file_buf;
    struct tzif_header h;
    unsigned long need;
    unsigned char version;

    if (len < 44 || memcmp(p, "TZif", 4) != 0)
        return -1;
    version = p[4];
    if (version != 0 && (version < '2' || version > '4'))
        return -1;
    read_header(p, &h);
    need = 44 + block_size(&h, 4);
    if (need > len)
        return -1;

    if (version == 0) {
        if (need != len)
            return -1;
        return load_block(p + 44, &h, 4);
    }

    /* Version 2+: skip the 32-bit block and use the 64-bit one and the footer. */
    p += need;
    len -= need;
    if (len < 44 || memcmp(p, "TZif", 4) != 0 || p[4] != version)
        return -1;
    read_header(p, &h);
    need = 44 + block_size(&h, 8);
    if (need > len)
        return -1;
    if (load_block(p + 44, &h, 8) != 0)
        return -1;
    p += need;
    len -= need;

    /* Footer: "\n" TZ-string "\n", nothing after it. */
    {
        char footer[TZ_MAX_VALUE];
        unsigned long n = 0;

        if (len < 2 || p[0] != '\n' || p[len - 1] != '\n' || len - 2 >= sizeof footer)
            return -1;
        for (n = 0; n < len - 2; n++) {
            char c = (char)p[1 + n];

            if (c == '\n' || c == '\0')
                return -1;
            footer[n] = c;
        }
        footer[n] = '\0';
        if (n > 0) {
            if (parse_posix(footer, &tz.rule) != 0)
                return -1;
            tz.has_rule = 1;
        }
    }
    return 0;
}

/* Reads path into file_buf; returns the length, or -1. */
static long read_file(const char *path)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    unsigned long len = 0;

    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(fd);
        return -1;
    }
    for (;;) {
        ssize_t r = read(fd, file_buf + len, sizeof file_buf - len);

        if (r < 0) {
            if (errno == EINTR)
                continue;
            (void)close(fd);
            return -1;
        }
        if (r == 0)
            break;
        len += (unsigned long)r;
        if (len == sizeof file_buf) {
            (void)close(fd);
            return -1; /* larger than TZ_MAX_FILE */
        }
    }
    (void)close(fd);
    return (long)len;
}

/* A relative name may not leave TZDIR. */
static int has_dotdot(const char *name)
{
    const char *p = name;

    while (*p != '\0') {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0'))
            return 1;
        while (*p != '\0' && *p != '/')
            p++;
        while (*p == '/')
            p++;
    }
    return 0;
}

static int load_file(const char *name)
{
    char path[TZ_MAX_PATH];
    long len;

    if (name[0] == '\0')
        return -1;
    if (name[0] == '/') {
        if (strlen(name) >= sizeof path)
            return -1;
        strcpy(path, name);
    } else {
        const char *dir = tz.dir;
        size_t dl;
        size_t nl = strlen(name);

        if (dir[0] == '\0')
            return -1;
        dl = strlen(dir);
        if (has_dotdot(name) || dl + 1 + nl >= sizeof path)
            return -1;
        memcpy(path, dir, dl);
        path[dl] = '/';
        memcpy(path + dl + 1, name, nl + 1);
    }
    len = read_file(path);
    if (len < 0)
        return -1;
    tz.file = 1;
    tz.has_rule = 0;
    if (parse_tzif((unsigned long)len) != 0) {
        tz.file = 0;
        tz.has_rule = 0;
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Zone state. */

static void set_utc(void)
{
    tz.file = 0;
    tz.has_rule = 0;
    tz.timecnt = 0;
    tz.typecnt = 0;
}

/* Offset, DST flag and abbreviation in effect at t (UTC). */
static void zone_at(long t, struct zone_info *zi)
{
    if (tz.file) {
        int i;

        if (tz.timecnt == 0 || t >= tz.times[tz.timecnt - 1]) {
            if (tz.has_rule) {
                rule_info(&tz.rule, t, zi);
                return;
            }
        }
        if (tz.timecnt == 0 || t < tz.times[0]) {
            i = 0; /* before the first transition: time type 0 */
        } else {
            int lo = 0;
            int hi = tz.timecnt - 1;

            while (lo < hi) { /* last transition at or before t */
                int mid = lo + (hi - lo + 1) / 2;

                if (tz.times[mid] <= t)
                    lo = mid;
                else
                    hi = mid - 1;
            }
            i = tz.idx[lo];
        }
        zi->off = tz.type_off[i];
        zi->isdst = tz.type_dst[i];
        zi->abbr = tz.type_abbr[i];
        return;
    }
    if (tz.has_rule) {
        rule_info(&tz.rule, t, zi);
        return;
    }
    zi->off = 0;
    zi->isdst = 0;
    zi->abbr = ABBR_UTC;
}

static void copy_name(char *dst, const char *src)
{
    size_t n = strlen(src);

    if (n > TZ_MAX_NAME)
        n = TZ_MAX_NAME;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* tzname, timezone and daylight from the loaded zone. */
static void set_globals(void)
{
    const char *std = "UTC";
    const char *dst = NULL;
    long std_off = 0;
    int any_dst = 0;

    if (tz.file) {
        int i;

        /* The types of the latest transitions name the zone; type 0 if none. */
        std = tz.chars + tz.type_abbr[0];
        std_off = tz.type_off[0];
        for (i = 0; i < tz.typecnt; i++)
            any_dst |= tz.type_dst[i];
        for (i = tz.timecnt - 1; i >= 0; i--) {
            int k = tz.idx[i];

            if (!tz.type_dst[k]) {
                std = tz.chars + tz.type_abbr[k];
                std_off = tz.type_off[k];
                break;
            }
        }
        for (i = tz.timecnt - 1; i >= 0; i--) {
            int k = tz.idx[i];

            if (tz.type_dst[k]) {
                dst = tz.chars + tz.type_abbr[k];
                break;
            }
        }
    }
    if (tz.has_rule) {
        std = tz.rule.std;
        std_off = tz.rule.std_off;
        if (tz.rule.has_dst) {
            dst = tz.rule.dst;
            any_dst = 1;
        }
    }
    copy_name(name_std, std);
    copy_name(name_dst, dst != NULL ? dst : std);
    timezone = -std_off;
    daylight = any_dst;
}

/*
 * Loads the zone TZ names. With force 0 (the implicit call in localtime, mktime and
 * strftime) nothing happens if TZ and TZDIR are unchanged; tzset() always re-reads,
 * so a program can pick up a replaced zone file.
 */
static void tz_update(int force)
{
    /* Hold the environment lock only while taking a consistent snapshot.
     * File I/O and parsing use the copies under the outer zone lock. */
    slop_mutex_lock(&slop_env_mutex);
    const char *value = slop_getenv_locked("TZ");
    const char *dir = slop_getenv_locked("TZDIR");
    if (dir == NULL || dir[0] == '\0')
        dir = DEFAULT_TZDIR;
    if (strlen(dir) >= sizeof tz.dir)
        dir = "";

    if (!force && tz.valid && !tz.tz_long && (value != NULL) == tz.tz_set &&
        (value == NULL || strcmp(value, tz.tz_value) == 0) && strcmp(dir, tz.dir) == 0) {
        slop_mutex_unlock(&slop_env_mutex);
        return;
    }

    tz.tz_set = value != NULL;
    tz.tz_long = value != NULL && strlen(value) >= sizeof tz.tz_value;
    if (value != NULL && !tz.tz_long)
        strcpy(tz.tz_value, value);
    strcpy(tz.dir, dir);
    slop_mutex_unlock(&slop_env_mutex);
    value = tz.tz_value;
    tz.valid = 1;
    set_utc();

    if (!tz.tz_set) {
        if (load_file("/etc/localtime") != 0)
            set_utc();
    } else if (tz.tz_long || value[0] == '\0') {
        set_utc();
    } else if (value[0] == ':') {
        if (load_file(value + 1) != 0)
            set_utc();
    } else if (load_file(value) != 0) {
        set_utc();
        if (parse_posix(value, &tz.rule) == 0)
            tz.has_rule = 1;
    }
    set_globals();
}

void tzset(void)
{
    slop_mutex_lock(&slop_tz_mutex);
    tz_update(1);
    slop_mutex_unlock(&slop_tz_mutex);
}

/* Never return a pointer into the mutable cache. Keep different names from
 * the same zone distinct, including TZif abbreviations that share suffixes. */
static const char *thread_abbr(const struct zone_info *zi)
{
    static _Thread_local char rules[2][TZ_MAX_NAME + 1];
    static _Thread_local char chars[TZ_MAX_CHARS + 1];

    if (zi->abbr == ABBR_UTC)
        return "UTC";
    if (zi->abbr == ABBR_RULE) {
        char *name = rules[zi->isdst];
        copy_name(name, zi->isdst ? tz.rule.dst : tz.rule.std);
        return name;
    }
    /* load_block validated the index and a NUL within the source table.
     * The destination has identical capacity and starts at the same offset. */
    return strcpy(chars + zi->abbr, tz.chars + zi->abbr);
}

/* Caller holds slop_tz_mutex and has updated the zone. */
static struct tm *localtime_locked(const time_t *timer, struct tm *result)
{
    struct zone_info zi;

    zone_at(*timer, &zi);
    if (slop_fill_tm(*timer, zi.off, result) != 0)
        return NULL;
    result->tm_isdst = zi.isdst;
    result->tm_zone = thread_abbr(&zi);
    return result;
}

struct tm *localtime_r(const time_t *timer, struct tm *result)
{
    slop_mutex_lock(&slop_tz_mutex);
    tz_update(0);
    struct tm *out = localtime_locked(timer, result);
    slop_mutex_unlock(&slop_tz_mutex);
    return out;
}

struct tm *localtime(const time_t *timer)
{
    static _Thread_local struct tm tm;

    return localtime_r(timer, &tm);
}

/* ------------------------------------------------------------------------- */
/* mktime: the inverse of localtime. */

#define MAX_CANDIDATES 64
#define NEAR_WINDOW (2 * 93600L)          /* twice the largest |offset| */
#define HINT_WINDOW (536L * 86400L)       /* search for a tm_isdst-matching offset */

struct candidate {
    long off;
    int isdst;
    long at; /* an instant where it is in effect */
};

static void add_candidate(struct candidate *c, int *n, long off, int isdst, long at,
                          long target)
{
    int i;

    for (i = 0; i < *n; i++) {
        if (c[i].off == off && c[i].isdst == isdst) {
            /* Keep the instant nearest the target. */
            long d_old = c[i].at > target ? c[i].at - target : target - c[i].at;
            long d_new = at > target ? at - target : target - at;

            if (d_new < d_old)
                c[i].at = at;
            return;
        }
    }
    if (*n < MAX_CANDIDATES) {
        c[*n].off = off;
        c[*n].isdst = isdst;
        c[*n].at = at;
        (*n)++;
    }
}

/* Every (offset, isdst) in effect at some instant in [lo, hi]. */
static void collect(long lo, long hi, long target, struct candidate *c, int *n)
{
    struct zone_info zi;

    zone_at(lo, &zi);
    add_candidate(c, n, zi.off, zi.isdst, lo, target);
    if (tz.file) {
        int i;

        for (i = 0; i < tz.timecnt; i++) {
            if (tz.times[i] > lo && tz.times[i] <= hi)
                add_candidate(c, n, tz.type_off[tz.idx[i]], tz.type_dst[tz.idx[i]],
                              tz.times[i], target);
        }
        if (tz.has_rule && (tz.timecnt == 0 || hi >= tz.times[tz.timecnt - 1])) {
            add_candidate(c, n, tz.rule.std_off, 0, target, target);
            if (tz.rule.has_dst)
                add_candidate(c, n, tz.rule.dst_off, 1, target, target);
        }
    } else if (tz.has_rule) {
        add_candidate(c, n, tz.rule.std_off, 0, target, target);
        if (tz.rule.has_dst)
            add_candidate(c, n, tz.rule.dst_off, 1, target, target);
    }
}

/* Is local - c->off an instant whose zone has exactly c's offset and flag? */
static int is_solution(long local, const struct candidate *c)
{
    struct zone_info zi;

    zone_at(local - c->off, &zi);
    return zi.off == c->off && zi.isdst == c->isdst;
}

/*
 * Wall-clock time L can match zero instants (skipped by a forward jump), one, or two
 * (repeated by a backward jump). Every offset in effect within two days of L is a
 * candidate; t = L - off is a solution when localtime(t) has that offset and flag.
 *  - tm_isdst >= 0: the earliest solution with that DST flag. If there is none, the
 *    flag is taken as a statement about the offset (POSIX: mktime "presumes" DST is
 *    or is not in effect): t = L - off for the offset with that flag nearest in time,
 *    looking up to 536 days away. A zone with no such offset at all gets the
 *    conventional one: an hour ahead of the offset found for DST, an hour behind for
 *    standard time.
 *  - Otherwise: the earliest solution; in a gap, the offset in effect just before
 *    it, so the result lands after the gap.
 */
static time_t mktime_locked(struct tm *tm)
{
    struct candidate c[MAX_CANDIDATES];
    int n = 0;
    long local;
    long t = 0;
    int found = 0;
    int i;
    struct tm out;
    int presume = 0; /* hour to add to the offset: +1 / -1 for an absent DST kind */

    tz_update(0);
    if (slop_tm_to_seconds(tm, &local) != 0)
        return -1;
    collect(local - NEAR_WINDOW, local + NEAR_WINDOW, local, c, &n);

    if (tm->tm_isdst >= 0) {
        int want = tm->tm_isdst > 0;

        for (i = 0; i < n; i++) {
            if (c[i].isdst == want && is_solution(local, &c[i]) &&
                (!found || local - c[i].off < t)) {
                t = local - c[i].off;
                found = 1;
            }
        }
        if (!found) {
            struct candidate wide[MAX_CANDIDATES];
            int wn = 0;
            long best_dist = 0;

            collect(local - HINT_WINDOW, local + HINT_WINDOW, local, wide, &wn);
            for (i = 0; i < wn; i++) {
                long dist = wide[i].at > local ? wide[i].at - local : local - wide[i].at;

                if (wide[i].isdst == want && (!found || dist < best_dist)) {
                    t = local - wide[i].off;
                    best_dist = dist;
                    found = 1;
                }
            }
            if (!found)
                presume = want ? 1 : -1;
        }
    }
    for (i = 0; i < n && !found; i++) {
        int j;

        if (!is_solution(local, &c[i]))
            continue;
        t = local - c[i].off;
        for (j = i + 1; j < n; j++) {
            if (is_solution(local, &c[j]) && local - c[j].off < t)
                t = local - c[j].off;
        }
        found = 1;
    }
    if (!found) {
        /* A gap: before the jump, the offset in effect at L - (largest offset). */
        long max_off = c[0].off;
        struct zone_info zi;

        for (i = 1; i < n; i++) {
            if (c[i].off > max_off)
                max_off = c[i].off;
        }
        zone_at(local - max_off, &zi);
        t = local - zi.off;
    }
    t -= presume * 3600L;

    if (localtime_locked(&t, &out) == NULL)
        return -1;
    *tm = out;
    return t;
}

time_t mktime(struct tm *tm)
{
    slop_mutex_lock(&slop_tz_mutex);
    time_t result = mktime_locked(tm);
    slop_mutex_unlock(&slop_tz_mutex);
    return result;
}
