/*
 * System-information commands for slopbox (Stage 4, D-021).
 */

#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

extern char **environ;

int cmd_uname(int argc, char **argv)
{
    struct utsname u;
    int all = 0;
    int show_s = 0, show_n = 0, show_r = 0, show_v = 0, show_m = 0;
    int printed = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0)
            all = 1;
        else if (strcmp(argv[i], "-s") == 0)
            show_s = 1;
        else if (strcmp(argv[i], "-n") == 0)
            show_n = 1;
        else if (strcmp(argv[i], "-r") == 0)
            show_r = 1;
        else if (strcmp(argv[i], "-v") == 0)
            show_v = 1;
        else if (strcmp(argv[i], "-m") == 0)
            show_m = 1;
        else
            return box_usage("[-a] [-s] [-n] [-r] [-v] [-m]");
    }
    if (uname(&u) != 0) {
        box_perror("uname");
        return 1;
    }
    if (all) {
        show_s = show_n = show_r = show_v = show_m = 1;
    } else if (!show_s && !show_n && !show_r && !show_v && !show_m) {
        show_s = 1;
    }
#define PRINT_FIELD(flag, field)                                      \
    do {                                                              \
        if (flag) {                                                   \
            if (printed)                                              \
                (void)fputc(' ', stdout);                             \
            (void)fputs(field, stdout);                               \
            printed = 1;                                              \
        }                                                             \
    } while (0)
    PRINT_FIELD(show_s, u.sysname);
    PRINT_FIELD(show_n, u.nodename);
    PRINT_FIELD(show_r, u.release);
    PRINT_FIELD(show_v, u.version);
    PRINT_FIELD(show_m, u.machine);
#undef PRINT_FIELD
    (void)fputc('\n', stdout);
    return 0;
}

int cmd_env(int argc, char **argv)
{
    (void)argv;
    if (argc != 1)
        return box_usage("");
    for (char **entry = environ; entry != NULL && *entry != NULL; entry++)
        (void)puts(*entry);
    return 0;
}

int cmd_date(int argc, char **argv)
{
    int utc = 0;
    const char *format = "%Y-%m-%d %H:%M:%S %Z";
    time_t now;
    struct tm tm;
    char buffer[512];

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-u") == 0) {
            utc = 1;
        } else if (argv[i][0] == '+') {
            format = argv[i] + 1;
        } else {
            return box_usage("[-u] [+FORMAT]");
        }
    }
    now = time(NULL);
    if (now == (time_t)-1) {
        box_perror("time");
        return 1;
    }
    if (utc ? gmtime_r(&now, &tm) == NULL : localtime_r(&now, &tm) == NULL) {
        box_error("cannot convert the current time");
        return 1;
    }
    if (strftime(buffer, sizeof buffer, format, &tm) == 0)
        return 1;
    (void)puts(buffer);
    return 0;
}

int cmd_id(int argc, char **argv)
{
    int only_uid = 0;
    int only_gid = 0;
    uid_t uid = getuid();
    gid_t gid = getgid();

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-u") == 0)
            only_uid = 1;
        else if (strcmp(argv[i], "-g") == 0)
            only_gid = 1;
        else
            return box_usage("[-u] [-g]");
    }
    if (only_uid && only_gid)
        return box_usage("[-u] [-g]");
    if (only_uid) {
        (void)printf("%u\n", (unsigned int)uid);
    } else if (only_gid) {
        (void)printf("%u\n", (unsigned int)gid);
    } else {
        struct passwd *pw = getpwuid(uid);
        struct group *gr = getgrgid(gid);
        gid_t groups[256];
        int count = getgroups(256, groups);

        (void)printf("uid=%u", (unsigned int)uid);
        if (pw != NULL)
            (void)printf("(%s)", pw->pw_name);
        (void)printf(" gid=%u", (unsigned int)gid);
        if (gr != NULL)
            (void)printf("(%s)", gr->gr_name);
        (void)printf(" groups=%u", (unsigned int)gid);
        if (gr != NULL)
            (void)printf("(%s)", gr->gr_name);
        for (int i = 0; count > 0 && i < count; i++) {
            struct group *extra;
            int duplicate = groups[i] == gid;

            for (int j = 0; !duplicate && j < i; j++) {
                if (groups[j] == groups[i])
                    duplicate = 1;
            }
            if (duplicate)
                continue;
            extra = getgrgid(groups[i]);
            (void)printf(",%u", (unsigned int)groups[i]);
            if (extra != NULL)
                (void)printf("(%s)", extra->gr_name);
        }
        (void)fputc('\n', stdout);
    }
    return 0;
}

int cmd_whoami(int argc, char **argv)
{
    uid_t uid;
    struct passwd *pw;

    (void)argv;
    if (argc != 1)
        return box_usage("");
    uid = getuid();
    pw = getpwuid(uid);
    if (pw != NULL)
        (void)puts(pw->pw_name);
    else
        (void)printf("%u\n", (unsigned int)uid);
    return 0;
}

/*
 * sleep SECONDS: wait a whole number of seconds (POSIX sleep without fractions or
 * suffixes; at most 100000000). A signal that does not end the process does not
 * shorten the wait.
 */
int cmd_sleep(int argc, char **argv)
{
    struct timespec left = { 0, 0 };
    const char *s;

    if (argc != 2 || argv[1][0] == '\0')
        return box_usage("SECONDS");
    for (s = argv[1]; *s != '\0'; s++) {
        if (*s < '0' || *s > '9' || left.tv_sec > 100000000 / 10) {
            box_error("%s: expected a whole number of seconds up to 100000000", argv[1]);
            return 2;
        }
        left.tv_sec = left.tv_sec * 10 + (*s - '0');
    }
    if (left.tv_sec > 100000000) {
        box_error("%s: expected a whole number of seconds up to 100000000", argv[1]);
        return 2;
    }
    while (nanosleep(&left, &left) != 0) {
        if (errno != EINTR) {
            box_perror("nanosleep");
            return 1;
        }
    }
    return 0;
}
