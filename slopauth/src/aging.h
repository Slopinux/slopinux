#ifndef SLOPUSER_AGING_H
#define SLOPUSER_AGING_H

#include <time.h>
#ifdef SLOPPASSWD_TEST
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#endif

/* Shadow checks and writes must see the same fixture day (#440). Leave
 * authentication delays, attempt policy and lock clocks alone. */
static inline time_t aging_time(void)
{
#ifdef SLOPPASSWD_TEST
    const char *day = getenv("SLOPUSER_TEST_AGING_DAY");
    if (day != NULL) {
        if (strcmp(day, "20000") == 0)
            return 20000L * 86400;
        if (strcmp(day, "20001") == 0)
            return 20001L * 86400;
        errno = EINVAL;
        return (time_t)-1;
    }
#endif
    return time(NULL);
}

#endif
