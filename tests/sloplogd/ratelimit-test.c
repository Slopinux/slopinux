/*
 * Host unit tests for the /dev/log per-uid rate limiter (D-053, #69). Time is passed in
 * explicitly, so every case is deterministic. The Python sloplog integration suite runs
 * this binary before starting sloplogd; the unprivileged suite cannot send foreign
 * SCM_CREDENTIALS, so more than 64 distinct uids are only reachable here.
 */

#include <stdio.h>

#include "ratelimit.h"

#define SECOND 1000000000ULL
#define MS 1000000ULL

static int failures;
static struct rate_table table;

static void check(int condition, const char *what)
{
    if (condition) {
        (void)printf("ratelimit-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)printf("ratelimit-test: FAIL: %s\n", what);
    }
}

/* Sends count datagrams from uid at time now and returns how many were allowed. */
static unsigned int offer(uid_t uid, unsigned long long now, unsigned int count)
{
    unsigned int allowed = 0;

    while (count-- > 0)
        allowed += (unsigned int)rate_allow(&table, uid, now);
    return allowed;
}

static void test_single_uid(void)
{
    rate_init(&table, 1, 3);
    check(offer(1000, 1 * SECOND, 10) == 3, "a single noisy uid gets only its burst");
    check(offer(1000, 2 * SECOND, 10) == 1, "one second later it gets one token");
    check(offer(1000, 1000 * SECOND, 10) == 3, "an idle uid refills only to the burst");
}

static void test_many_uids(void)
{
    unsigned int allowed = 0;
    uid_t uid;
    char text[96];

    rate_init(&table, 1, 3);
    for (uid = 0; uid < 200; uid++)
        allowed += offer(uid, 5 * SECOND, 1);
    (void)snprintf(text, sizeof text,
                   "200 distinct uids are all accepted with a %d-slot table (%u)",
                   RATE_SLOTS, allowed);
    check(allowed == 200, text);
    check(offer(RATE_SLOTS, 5 * SECOND, 1) == 1, "uid number 65 is accepted again");
}

static void test_noisy_uid_under_churn(void)
{
    unsigned int newcomers = 0;
    unsigned int noisy = 0;
    unsigned int i;

    rate_init(&table, 1, 3);
    noisy += offer(7, 5 * SECOND, 3);
    for (i = 0; i < 200; i++) {
        newcomers += offer(3000 + i, 5 * SECOND, 1);
        noisy += offer(7, 5 * SECOND, 1);
    }
    check(newcomers == 200, "200 newcomers are accepted while the table churns");
    check(noisy == 3, "a noisy uid that keeps sending is never evicted and stays limited");
}

static void test_reclaim_before_evict(void)
{
    uid_t uid;
    unsigned int full = 0;

    rate_init(&table, 1, 3);
    /* L exhausts its bucket first, so it is the least recently used slot. */
    full += offer(1, 500 * MS, 3);
    for (uid = 100; uid < 162; uid++)
        full += offer(uid, 1 * SECOND, 3);
    /* R leaves two tokens and is full again one second later. */
    full += offer(2, 2 * SECOND, 1);
    check(full == 3 + 62 * 3 + 1, "64 uids fill the table");
    check(offer(500, 3200 * MS, 1) == 1, "a newcomer is accepted when the table is full");
    /* R's refilled bucket was reclaimed, not L's partly refilled one: L keeps its
     * 2.7 s of refill (two tokens) instead of getting a fresh burst of three. */
    check(offer(1, 3200 * MS, 3) == 2,
          "a refilled slot is reclaimed before the least recently used one");
}

static void test_one_burst_per_eviction(void)
{
    unsigned int allowed = 0;
    unsigned int over;
    unsigned int round;
    uid_t uid;

    rate_init(&table, 1, 3);
    for (uid = 1000; uid < 1000 + RATE_SLOTS; uid++)
        allowed += offer(uid, 10 * SECOND, 4);
    check(allowed == RATE_SLOTS * 3, "64 uids each get one burst");
    check(offer(2000, 10 * SECOND, 3) == 3, "a 65th uid evicts the least recently used");
    check(offer(1000, 10 * SECOND, 5) == 3,
          "the evicted uid returns with one fresh burst, not more");
    allowed = 0;
    for (uid = 1002; uid < 1000 + RATE_SLOTS; uid++)
        allowed += offer(uid, 10 * SECOND, 1);
    allowed += offer(2000, 10 * SECOND, 1);
    allowed += offer(1000, 10 * SECOND, 1);
    check(allowed == 0, "uids already in the table do not evict each other");

    /* 65 uids cycling through 64 slots: each visit misses, but between two fresh
     * bursts of one uid all 64 others have sent (the documented trade-off). */
    over = 0;
    for (round = 0; round < 3; round++) {
        for (uid = 5000; uid < 5000 + RATE_SLOTS + 1; uid++) {
            if (offer(uid, 20 * SECOND, 5) > 3)
                over++;
        }
    }
    check(over == 0, "a cycling uid gets at most one burst per eviction cycle");
}

static void test_steady_sender(void)
{
    unsigned long long now;
    unsigned int allowed = 0;
    char text[96];

    /* Defaults (100/s, burst 200), one datagram every 5 ms for 10 s: the burst plus
     * 100 tokens per second, not only the burst. Time between two datagrams is
     * shorter than one token, so the refill must keep the fractional remainder. */
    rate_init(&table, 100, 200);
    for (now = 1 * SECOND; now <= 11 * SECOND; now += 5 * MS)
        allowed += offer(9, now, 1);
    (void)snprintf(text, sizeof text,
                   "a steady sender faster than the rate gets burst + rate * time (%u)",
                   allowed);
    check(allowed >= 1199 && allowed <= 1201, text);
}

int main(void)
{
    test_single_uid();
    test_many_uids();
    test_noisy_uid_under_churn();
    test_reclaim_before_evict();
    test_one_burst_per_eviction();
    test_steady_sender();
    if (failures != 0) {
        (void)printf("ratelimit-test: FAIL (%d checks)\n", failures);
        return 1;
    }
    (void)printf("ratelimit-test: PASS\n");
    return 0;
}
