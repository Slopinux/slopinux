/*
 * strftime for the "C" locale (C17 7.27.3.5, POSIX.1-2024), D-016.
 *
 * Supported: %a %A %b %B %c %C %d %D %e %F %g %G %h %H %I %j %m %M %n %p %r %R %s %S %t
 * %T %u %U %V %w %W %x %X %y %Y %z %Z %%, and the E and O modifiers on the conversions
 * C allows them on (they change nothing in the "C" locale). Any other conversion is
 * copied to the output unchanged. Fields are used as given; names are looked up only
 * for in-range tm_wday and tm_mon ("?" otherwise), so a bad struct tm cannot make
 * strftime read outside its tables.
 */

#include <stddef.h>
#include <string.h>
#include <time.h>

struct out {
    char *s;
    size_t max;
    size_t len;
    int full; /* something did not fit */
};

static void put(struct out *o, const char *p, size_t n)
{
    if (o->full || n >= o->max - o->len) {
        o->full = 1; /* the terminating NUL must fit too */
        return;
    }
    memcpy(o->s + o->len, p, n);
    o->len += n;
}

static void puts_(struct out *o, const char *p)
{
    put(o, p, strlen(p));
}

/* Decimal number, at least `width` digits, padded with `pad` ('0' or ' '). */
static void put_num(struct out *o, long v, int width, char pad)
{
    char buf[24];
    int n = 0;
    unsigned long u = v < 0 ? 0UL - (unsigned long)v : (unsigned long)v;
    char tmp[24];
    int k = 0;

    do {
        tmp[k++] = (char)('0' + u % 10);
        u /= 10;
    } while (u != 0);
    if (v < 0)
        buf[n++] = '-';
    while (k + n < width)
        buf[n++] = pad;
    while (k > 0)
        buf[n++] = tmp[--k];
    put(o, buf, (size_t)n);
}

static const char *const wday_name[7] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                         "Thursday", "Friday", "Saturday"};
static const char *const mon_name[12] = {"January", "February", "March", "April",
                                         "May", "June", "July", "August", "September",
                                         "October", "November", "December"};

static int is_leap(long y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int floor_mod7(long v)
{
    long r = v % 7;

    return (int)(r < 0 ? r + 7 : r);
}

/* ISO 8601 weeks: a year has 53 if it starts on a Thursday, or on a Wednesday in a
 * leap year. jan1 is the weekday (0 = Sunday) of 1 January of year y. */
static int iso_weeks(long y, int jan1)
{
    return jan1 == 4 || (jan1 == 3 && is_leap(y)) ? 53 : 52;
}

/* ISO week-based year and week number (%G, %V) from tm_year, tm_yday and tm_wday. */
static void iso_week(const struct tm *tm, long *iso_year, int *week)
{
    long y = (long)tm->tm_year + 1900;
    int wday_mon = floor_mod7((long)tm->tm_wday + 6); /* Monday = 0 */
    int jan1 = floor_mod7((long)tm->tm_wday - tm->tm_yday);
    long w = ((long)tm->tm_yday - wday_mon + 10) / 7;

    if (w < 1) {
        int prev_jan1 = floor_mod7(jan1 - (is_leap(y - 1) ? 366 : 365));

        *iso_year = y - 1;
        *week = iso_weeks(y - 1, prev_jan1);
    } else if (w > iso_weeks(y, jan1)) {
        *iso_year = y + 1;
        *week = 1;
    } else {
        *iso_year = y;
        *week = (int)w;
    }
}

static void format(struct out *o, const char *fmt, const struct tm *tm);

static void conversion(struct out *o, char c, const struct tm *tm)
{
    long year = (long)tm->tm_year + 1900;
    int wday_ok = tm->tm_wday >= 0 && tm->tm_wday <= 6;
    int mon_ok = tm->tm_mon >= 0 && tm->tm_mon <= 11;

    switch (c) {
    case 'a':
        if (wday_ok)
            put(o, wday_name[tm->tm_wday], 3);
        else
            puts_(o, "?");
        break;
    case 'A':
        puts_(o, wday_ok ? wday_name[tm->tm_wday] : "?");
        break;
    case 'b':
    case 'h':
        if (mon_ok)
            put(o, mon_name[tm->tm_mon], 3);
        else
            puts_(o, "?");
        break;
    case 'B':
        puts_(o, mon_ok ? mon_name[tm->tm_mon] : "?");
        break;
    case 'c':
        format(o, "%a %b %e %H:%M:%S %Y", tm);
        break;
    case 'C': {
        long century = year / 100 - (year % 100 < 0 ? 1 : 0);

        put_num(o, century, 2, '0');
        break;
    }
    case 'd':
        put_num(o, tm->tm_mday, 2, '0');
        break;
    case 'D':
        format(o, "%m/%d/%y", tm);
        break;
    case 'e':
        put_num(o, tm->tm_mday, 2, ' ');
        break;
    case 'F':
        format(o, "%Y-%m-%d", tm);
        break;
    case 'g':
    case 'G': {
        long iy;
        int w;

        iso_week(tm, &iy, &w);
        if (c == 'G')
            put_num(o, iy, 1, '0');
        else
            put_num(o, (iy % 100 + 100) % 100, 2, '0');
        break;
    }
    case 'H':
        put_num(o, tm->tm_hour, 2, '0');
        break;
    case 'I':
        put_num(o, tm->tm_hour % 12 == 0 ? 12 : tm->tm_hour % 12, 2, '0');
        break;
    case 'j':
        put_num(o, (long)tm->tm_yday + 1, 3, '0');
        break;
    case 'm':
        put_num(o, (long)tm->tm_mon + 1, 2, '0');
        break;
    case 'M':
        put_num(o, tm->tm_min, 2, '0');
        break;
    case 'n':
        puts_(o, "\n");
        break;
    case 'p':
        puts_(o, tm->tm_hour < 12 ? "AM" : "PM");
        break;
    case 'r':
        format(o, "%I:%M:%S %p", tm);
        break;
    case 'R':
        format(o, "%H:%M", tm);
        break;
    case 's': {
        /* Seconds since the epoch of the local time in tm, as mktime computes them. */
        struct tm copy = *tm;

        put_num(o, (long)mktime(&copy), 1, '0');
        break;
    }
    case 'S':
        put_num(o, tm->tm_sec, 2, '0');
        break;
    case 't':
        puts_(o, "\t");
        break;
    case 'T':
        format(o, "%H:%M:%S", tm);
        break;
    case 'u':
        put_num(o, tm->tm_wday == 0 ? 7 : tm->tm_wday, 1, '0');
        break;
    case 'U':
        put_num(o, ((long)tm->tm_yday + 7 - tm->tm_wday) / 7, 2, '0');
        break;
    case 'V': {
        long iy;
        int w;

        iso_week(tm, &iy, &w);
        put_num(o, w, 2, '0');
        break;
    }
    case 'w':
        put_num(o, tm->tm_wday, 1, '0');
        break;
    case 'W':
        put_num(o, ((long)tm->tm_yday + 7 - floor_mod7((long)tm->tm_wday + 6)) / 7, 2, '0');
        break;
    case 'x':
        format(o, "%m/%d/%y", tm);
        break;
    case 'X':
        format(o, "%H:%M:%S", tm);
        break;
    case 'y':
        put_num(o, (year % 100 + 100) % 100, 2, '0');
        break;
    case 'Y':
        put_num(o, year, 1, '0');
        break;
    case 'z': {
        long off = tm->tm_gmtoff;
        char sign = off < 0 ? '-' : '+';
        /* Take the magnitude unsigned so LONG_MIN does not overflow. The combined
         * hours/minutes value is below (LONG_MAX + 1) / 36 + 60, so it fits a long. */
        unsigned long a = off < 0 ? 0UL - (unsigned long)off : (unsigned long)off;

        put(o, &sign, 1);
        put_num(o, (long)(a / 3600 * 100 + a / 60 % 60), 4, '0');
        break;
    }
    case 'Z':
        if (tm->tm_zone != NULL)
            puts_(o, tm->tm_zone);
        break;
    case '%':
        puts_(o, "%");
        break;
    default: {
        /* Not a conversion: copy it as written. */
        char lit[2];

        lit[0] = '%';
        lit[1] = c;
        put(o, lit, c == '\0' ? 1 : 2);
        break;
    }
    }
}

/* Conversions the E and O modifiers may precede (C17 7.27.3.5p4). */
static int modifier_ok(char mod, char c)
{
    if (mod == 'E')
        return c != '\0' && strchr("cCxXyY", c) != NULL;
    return c != '\0' && strchr("deHImMSuUVwWy", c) != NULL;
}

static void format(struct out *o, const char *fmt, const struct tm *tm)
{
    while (*fmt != '\0' && !o->full) {
        const char *start = fmt;

        while (*fmt != '\0' && *fmt != '%')
            fmt++;
        put(o, start, (size_t)(fmt - start));
        if (*fmt == '\0')
            break;
        fmt++; /* past '%' */
        if ((*fmt == 'E' || *fmt == 'O') && modifier_ok(*fmt, fmt[1]))
            fmt++;
        conversion(o, *fmt, tm);
        if (*fmt != '\0')
            fmt++;
    }
}

size_t strftime(char *s, size_t maxsize, const char *fmt, const struct tm *tm)
{
    struct out o;

    if (maxsize == 0)
        return 0;
    o.s = s;
    o.max = maxsize;
    o.len = 0;
    o.full = 0;
    format(&o, fmt, tm);
    if (o.full)
        return 0; /* C17: the contents of the array are indeterminate */
    s[o.len] = '\0';
    return o.len;
}
