/*
 * Shared /dev/log and non-root managed limiter: one token bucket per sender uid (D-053), `rate` tokens per
 * second up to `burst`, in a table of RATE_SLOTS slots.
 *
 * Slot choice for a uid that has no slot (D-078, #69):
 *   1. a free slot;
 *   2. else a slot whose bucket has refilled to `burst`. Dropping it loses no state:
 *      if that uid comes back it starts with a full burst, which it already had;
 *   3. else the least recently used slot (the uid whose last record, allowed or
 *      not, is the oldest). Ties cannot happen: every record takes a new tick.
 * Steps 2 and 3 pick the least recently used candidate, so the choice is
 * deterministic. A uid is therefore never refused only because the table is full.
 *
 * Trade-off: an evicted uid comes back with a fresh burst. It can only be evicted
 * again after RATE_SLOTS other uids have sent a record since its last one, so it
 * gets at most one fresh burst per such eviction cycle, and a uid that keeps sending
 * (even while refused) is never the least recently used. Cycling more than RATE_SLOTS
 * uids does get round the per-uid limit, but /dev/log uses kernel
 * SCM_CREDENTIALS and managed records use the unit identity from PID 1 on
 * the root-only socket. A sender cannot freely choose another uid. Managed
 * records with no identity or uid 0 bypass the bucket (D-171).
 */

#include <string.h>

#include "ratelimit.h"

#define NS_PER_SECOND 1000000000ULL

void rate_init(struct rate_table *table, unsigned int rate, unsigned int burst)
{
    memset(table, 0, sizeof *table);
    table->rate = rate != 0 ? rate : 1;
    table->burst = burst != 0 ? burst : 1;
}

/* Nanoseconds after refill_ns at which the slot holds a full burst again. */
static unsigned long long ns_to_full(const struct rate_table *table,
                                     const struct rate_slot *slot)
{
    unsigned long long missing =
        slot->tokens < table->burst ? table->burst - slot->tokens : 0;

    /* burst <= 1,000,000 (config.c), so missing * 10^9 stays far below 2^64. */
    return (missing * NS_PER_SECOND + table->rate - 1) / table->rate;
}

static unsigned long long elapsed_ns(const struct rate_slot *slot,
                                     unsigned long long now)
{
    return now > slot->refill_ns ? now - slot->refill_ns : 0;
}

static int refilled_at(const struct rate_table *table, const struct rate_slot *slot,
                       unsigned long long now)
{
    return elapsed_ns(slot, now) >= ns_to_full(table, slot);
}

/*
 * Adds the whole tokens earned since refill_ns and advances refill_ns only by the
 * time those tokens cost, so a sender that arrives more often than one token per
 * interval still earns `rate` tokens per second.
 */
static void refill(const struct rate_table *table, struct rate_slot *slot,
                   unsigned long long now)
{
    unsigned long long elapsed = elapsed_ns(slot, now);
    unsigned long long added;

    if (elapsed >= ns_to_full(table, slot)) {
        slot->tokens = table->burst;
        slot->refill_ns = now;
        return;
    }
    /* elapsed < ns_to_full, so elapsed * rate < (missing + 1) * 10^9: no overflow. */
    added = elapsed * (unsigned long long)table->rate / NS_PER_SECOND;
    slot->tokens += added;
    /* Rounded up, so never more than elapsed: the remainder carries over. */
    slot->refill_ns += (added * NS_PER_SECOND + table->rate - 1) / table->rate;
}

static struct rate_slot *find_slot(struct rate_table *table, uid_t uid,
                                   unsigned long long now)
{
    struct rate_slot *free_slot = NULL;
    struct rate_slot *refilled = NULL;
    struct rate_slot *oldest = &table->slots[0];
    struct rate_slot *slot;
    unsigned int i;

    for (i = 0; i < RATE_SLOTS; i++) {
        slot = &table->slots[i];
        if (!slot->used) {
            if (free_slot == NULL)
                free_slot = slot;
            continue;
        }
        if (slot->uid == uid)
            return slot;
        if (refilled_at(table, slot, now) &&
            (refilled == NULL || slot->seen < refilled->seen))
            refilled = slot;
        if (slot->seen < oldest->seen)
            oldest = slot;
    }
    slot = free_slot != NULL ? free_slot : refilled != NULL ? refilled : oldest;
    slot->used = 1;
    slot->uid = uid;
    slot->tokens = table->burst;
    slot->refill_ns = now;
    return slot;
}

int rate_charge(struct rate_table *table, uid_t uid, unsigned long long now,
                unsigned int cost)
{
    struct rate_slot *slot = find_slot(table, uid, now);

    table->tick++;
    slot->seen = table->tick;
    refill(table, slot, now);
    if (slot->tokens < cost)
        return 0;
    slot->tokens -= cost;
    return 1;
}

int rate_allow(struct rate_table *table, uid_t uid, unsigned long long now)
{
    return rate_charge(table, uid, now, 1);
}
