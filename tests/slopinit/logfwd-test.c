/*
 * Host regression test for the journal forwarder's partial-record drop path.
 * A fake server accepts one 8-byte send and closes; the next send fails after a
 * partial record, and logfwd must count the unsent tail (Stage 3 #9).
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "logfwd.h"

void logfwd_test_set_send_limit(size_t limit);
void logfwd_test_set_single_send(int enabled);
void logfwd_test_fail_next_send(void);
size_t logfwd_test_dropped(void);

static void sleep_ms(unsigned int ms)
{
    struct timespec req;

    req.tv_sec = (time_t)(ms / 1000U);
    req.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

int main(void)
{
    static const char payload[] = "0123456789abcdef";
    size_t dropped;

    logfwd_init();
    logfwd_test_set_send_limit(8);
    logfwd_test_set_single_send(1);
    logfwd_record("partial", (int)getpid(), "out", payload, strlen(payload));
    logfwd_flush();
    sleep_ms(50);
    logfwd_test_fail_next_send();
    logfwd_flush();
    dropped = logfwd_test_dropped();
    logfwd_test_set_single_send(0);
    for (int i = 0; i < 6; i++) {
        logfwd_flush();
        sleep_ms(50);
    }
    (void)printf("dropped=%lu\n", (unsigned long)dropped);
    return dropped != 0 ? 0 : 1;
}
