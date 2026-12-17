/*
 * Host regression test for the journal forwarder's partial-record drop path and
 * the optional uid=/gid= identity fields for non-root units. A fake server accepts
 * one 8-byte send and closes; the next send fails after a partial record, and
 * logfwd must count the unsent tail (Stage 3 #9, #136).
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

static int identity_mode(void)
{
    static const char payload[] = "unit line\n";
    int i;

    logfwd_init();
    logfwd_record_identity("unitsvc", 4242, "out", 1000, 1002, payload,
                           strlen(payload));
    logfwd_record("slopinit", 1, "err", payload, strlen(payload));
    for (i = 0; i < 20; i++) {
        logfwd_flush();
        sleep_ms(20);
    }
    return 0;
}

static int flood_mode(int quiet_first)
{
    logfwd_init();
    for (int pass = 0; pass < 2; pass++) {
        if (pass == quiet_first) {
            for (int i = 0; i < 3000; i++)
                logfwd_record_identity("noisy", 42, i % 2 ? "out" : "err",
                                       1000, 1000, "\n", 1);
        } else {
            for (int i = 0; i < 80; i++) {
                char line[16];
                int n = snprintf(line, sizeof line, "quiet %d\n", i);
                if (n <= 0 || (size_t)n >= sizeof line)
                    return 1;
                logfwd_record("quiet", 43, "out", line, (size_t)n);
            }
        }
    }
    if (!logfwd_test_dropped())
        return 1;
    for (int i = 0; i < 50; i++) {
        logfwd_flush();
        sleep_ms(10);
    }
    return 0;
}

int main(int argc, char **argv)
{
    static const char payload[] = "0123456789abcdef";
    size_t dropped;

    if (argc > 1 && strcmp(argv[1], "identity") == 0)
        return identity_mode();
    if (argc > 1 && strcmp(argv[1], "quiet-first") == 0)
        return flood_mode(1);
    if (argc > 1 && strcmp(argv[1], "flood-first") == 0)
        return flood_mode(0);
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
