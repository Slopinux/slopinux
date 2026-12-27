/*
 * Host regression test for the journal forwarder's partial-record drop path,
 * the optional uid=/gid= identity fields for non-root units, fairness between
 * services (#287) and bursts larger than one service's share.
 */

#include <errno.h>
#include <slopio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "logfwd.h"
#include "service.h"
#include "supervise.h"

unsigned logfwd_test_connects(void);
void logfwd_test_set_send_limit(size_t limit);
void logfwd_test_set_single_send(int enabled);
void logfwd_test_fail_next_send(void);
size_t logfwd_test_dropped(void);
size_t logfwd_test_queued(void);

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

static int wait_empty(void)
{
    /* Generous upper limit: a live daemon can take a while to drain a backlog. */
    for (int i = 0; i < 2000; i++) {
        logfwd_flush();
        if (logfwd_test_queued() == 0)
            return 0;
        sleep_ms(10);
    }
    return -1;
}

static int flood_mode(int quiet_first)
{
    logfwd_init();
    /* Even a fast daemon must see backpressure. Each pressure flush can
     * release at most one byte while the 3000 noisy records are queued.
     * Restore unrestricted sends for delivery and the loss report. */
    logfwd_test_set_send_limit(1);
    logfwd_test_set_single_send(1);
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
    logfwd_test_set_single_send(0);
    logfwd_test_set_send_limit(0);
    if (!logfwd_test_dropped())
        return 1;
    return wait_empty();
}

/* The whole burst is there before slopinit's code reads it. It is in a file: a pipe may hold only
 * 8 KiB if the user has many of them, and writing the rest would wait for ever (#536). */
static int supervise_mode(int close_output, size_t lines, int may_drop)
{
    struct service svc;
    int fd;

    memset(&svc, 0, sizeof svc);
    (void)snprintf(svc.name, sizeof svc.name, "svc");
    svc.console = SERVICE_CONSOLE_NO;
    svc.out_fd = -1;
    svc.err_fd = -1;
    fd = memfd_create("output", 0);
    if (fd < 0)
        return 1;
    svc.out_fd = fd;
    logfwd_init();
    for (size_t i = 0; i < lines; i++) {
        char line[80];
        int n = snprintf(line, sizeof line, "line-%03lu ", (unsigned long)i);

        if (n != 9)
            goto fail;
        memset(line + n, 'x', sizeof line - (size_t)n - 1);
        line[sizeof line - 1] = '\n';
        if (slop_write_all(fd, line, sizeof line) != 0)
            goto fail;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
        goto fail;
    if (close_output)
        supervise_close_output(&svc);
    else
        supervise_read(&svc);
    if (svc.out_fd >= 0)
        (void)close(svc.out_fd);
    if (logfwd_test_dropped() != 0 && !may_drop)
        return 1;
    return wait_empty();

fail:
    (void)close(fd);
    return 1;
}

int main(int argc, char **argv)
{
    static const char payload[] = "0123456789abcdef";
    size_t dropped;

    if (argc == 3 && strcmp(argv[1], "recover") == 0) {
        static const char block[1024] = "burst";
        logfwd_init();
        for (int i = 0; i < 20; i++)
            logfwd_record("svc", 42, "out", block, sizeof block);
        logfwd_flush(); /* End the offline pass. */
        if (!logfwd_test_dropped() || setenv("SLOPLOG_SOCKET_DIR", argv[2], 1))
            return 1;
        for (int i = 0; i < 20; i++)
            logfwd_record("svc", 42, "out", block, sizeof block);
        return logfwd_test_dropped() != 0 || wait_empty() != 0;
    }
    if (argc > 1 && strcmp(argv[1], "offline") == 0) {
        logfwd_init();
        for (int i = 0; i < 16384; i++)
            logfwd_record("noisy", 42, "out", "\n", 1);
        unsigned tries = logfwd_test_connects();
        logfwd_flush();
        (void)printf("pressure attempts=%u, after explicit flush=%u\n",
                     tries, logfwd_test_connects());
        return !logfwd_test_dropped() || tries > 1 || logfwd_test_connects() != tries + 1;
    }
    if (argc > 1 && strcmp(argv[1], "identity") == 0)
        return identity_mode();
    if (argc > 1 && strcmp(argv[1], "quiet-first") == 0)
        return flood_mode(1);
    if (argc > 1 && strcmp(argv[1], "flood-first") == 0)
        return flood_mode(0);
    if (argc > 1 && strcmp(argv[1], "supervise-read") == 0)
        return supervise_mode(0, 200, 0);
    if (argc > 1 && strcmp(argv[1], "supervise-close") == 0)
        return supervise_mode(1, 400, 0);
    if (argc > 1 && strcmp(argv[1], "supervise-large") == 0)
        return supervise_mode(1, 900, 1);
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
