/*
 * /dev/log rate limiter: one token bucket per sender uid (D-053), `rate` tokens per
 * second up to `burst`, in a table of RATE_SLOTS slots.
 *
 * Slot choice for a uid that has no slot (D-NEW-A1, #69):
 *   1. a free slot;
 *   2. else a slot whose bucket has refilled to `burst`. Dropping it loses no state:
 *      if that uid comes back it starts with a full burst, which it already had;
 *   3. else the least recently used slot (the uid whose last datagram, allowed or
 *      not, is the oldest). Ties cannot happen: every datagram takes a new tick.
 * Steps 2 and 3 pick the least recently used candidate, so the choice is
 * deterministic. A uid is therefore never refused only because the table is full.
 *
 * Trade-off: an evicted uid comes back with a fresh burst. It can only be evicted
 * again after RATE_SLOTS other uids have sent a datagram since its last one, so it
 * gets at most one fresh burst per such eviction cycle, and a uid that keeps sending
 * (even while refused) is never the least recently used. Cycling more than RATE_SLOTS
 * uids does get round the per-uid limit, but the uid is the kernel's SCM_CREDENTIALS
 * value: an unprivileged sender cannot claim another uid, so this needs root (or
 * CAP_SETUID) or control of more than RATE_SLOTS accounts. Root can already write to
 * the root-only ingest socket without any limit.
 */

#include <string.h>

#include "ratelimit.h"

#define NS_PER_SECOND 1000000000ULL
#define MAX_ELAPSED_NS 1000000000000ULL

void rate_init(struct rate_table *table, unsigned int rate, unsigned int burst)
{
    memset(table, 0, sizeof *table);
    table->rate = rate != 0 ? rate : 1;
    table->burst = burst != 0 ? burst : 1;
}

/* Tokens the slot holds at `now`, capped at the burst. Does not change the slot. */
static unsigned long long current_tokens(const struct rate_table *table,
                                         const struct rate_slot *slot,
                                         unsigned long long now)
{
    unsigned long long elapsed = now > slot->last_ns ? now - slot->last_ns : 0;
    unsigned long long tokens;

    /* rate <= 1,000,000 (config.c), so elapsed * rate stays below 2^64. */
    if (elapsed > MAX_ELAPSED_NS)
        elapsed = MAX_ELAPSED_NS;
    tokens = slot->tokens + elapsed * (unsigned long long)table->rate / NS_PER_SECOND;
    return tokens > table->burst ? table->burst : tokens;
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
        if (current_tokens(table, slot, now) == table->burst &&
            (refilled == NULL || slot->seen < refilled->seen))
            refilled = slot;
        if (slot->seen < oldest->seen)
            oldest = slot;
    }
    slot = free_slot != NULL ? free_slot : refilled != NULL ? refilled : oldest;
    slot->used = 1;
    slot->uid = uid;
    slot->tokens = table->burst;
    slot->last_ns = now;
    return slot;
}

int rate_allow(struct rate_table *table, uid_t uid, unsigned long long now)
{
    struct rate_slot *slot = find_slot(table, uid, now);

    table->tick++;
    slot->seen = table->tick;
    slot->tokens = current_tokens(table, slot, now);
    slot->last_ns = now;
    if (slot->tokens == 0)
        return 0;
    slot->tokens--;
    return 1;
}
