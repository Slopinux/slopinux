#ifndef SLOPLOG_RATELIMIT_H
#define SLOPLOG_RATELIMIT_H

#include <sys/types.h>

/*
 * Per-uid token bucket for /dev/log (D-053). The table has a fixed number of slots;
 * when it is full a slot is reclaimed or evicted (D-078, see ratelimit.c), so a
 * uid is never refused only because the table is full.
 */

#define RATE_SLOTS 64

struct rate_slot {
    int used;
    uid_t uid;
    unsigned long long tokens;
    unsigned long long refill_ns; /* refill has been credited up to this time */
    unsigned long long seen; /* table tick of this uid's last datagram */
};

struct rate_table {
    unsigned int rate;
    unsigned int burst;
    unsigned long long tick;
    struct rate_slot slots[RATE_SLOTS];
};

/* rate is tokens per second, burst the bucket size; both are clamped to at least 1. */
void rate_init(struct rate_table *table, unsigned int rate, unsigned int burst);

/* Returns 1 if a datagram from uid at monotonic time now_ns may be stored, else 0. */
int rate_allow(struct rate_table *table, uid_t uid, unsigned long long now_ns);
int rate_charge(struct rate_table *table, uid_t uid, unsigned long long now_ns,
                unsigned int cost);

#endif
