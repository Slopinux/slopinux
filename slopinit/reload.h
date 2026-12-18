#ifndef SLOPINIT_RELOAD_H
#define SLOPINIT_RELOAD_H

#include <stddef.h>

#include "service.h"

#define SLOP_RELOAD_MAX (SLOP_MAX_SERVICES * 2)

enum reload_action {
    RELOAD_UNCHANGED,
    RELOAD_START,
    RELOAD_STOP,
    RELOAD_RESTART
};

struct reload_entry {
    char name[SLOP_NAME_MAX];
    enum reload_action action;
    int failed;         /* a requested start/stop/restart did not complete */
};

struct reload_plan {
    struct reload_entry entries[SLOP_RELOAD_MAX];
    int count;
};

typedef void (*reload_group_kept_fn)(void *context, const char *name,
                                     const char *reason);

/*
 * Reconcile fresh group snapshots with the running table before planning. When an
 * enabled unit's new group-list lookup failed for a reason other than E2BIG and the
 * active old unit has the same user and primary gid with a valid list, the fresh
 * definition adopts that list and clears its saved error, so the plan leaves the
 * process alone and a later restart keeps working. `only` restricts the pass to one
 * unit (NULL for every enabled unit). `kept` receives each adopted unit and the
 * lookup failure reason before it is cleared; it may be NULL. Returns the number of
 * adopted snapshots.
 */
int reload_keep_running_groups(struct service_table *fresh,
                               const struct service_table *old, const char *only,
                               reload_group_kept_fn kept, void *context);

/*
 * Build a reconciliation plan. The `fresh` table must already have been ordered
 * (service_order) so dependency cycles are marked and reconciled with
 * reload_keep_running_groups. `old` is the running table. reload_plan_all covers
 * every unit; reload_plan_one restricts the plan to NAME and rejects an unknown or
 * disabled name with a message in error.
 */
int reload_plan_all(const struct service_table *old,
                    const struct service_table *fresh, struct reload_plan *plan);
int reload_plan_one(const struct service_table *old,
                    const struct service_table *fresh, const char *name,
                    struct reload_plan *plan, char *error, size_t cap);

struct reload_entry *reload_plan_find(struct reload_plan *plan, const char *name);
const char *reload_action_name(enum reload_action action);

#endif
