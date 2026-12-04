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

/*
 * Build a reconciliation plan. The `fresh` table must already have been ordered
 * (service_order) so dependency cycles are marked. `old` is the running table.
 * reload_plan_all covers every unit; reload_plan_one restricts the plan to NAME
 * and rejects an unknown or disabled name with a message in error.
 */
int reload_plan_all(const struct service_table *old,
                    const struct service_table *fresh, struct reload_plan *plan);
int reload_plan_one(const struct service_table *old,
                    const struct service_table *fresh, const char *name,
                    struct reload_plan *plan, char *error, size_t cap);

struct reload_entry *reload_plan_find(struct reload_plan *plan, const char *name);
const char *reload_action_name(enum reload_action action);

#endif
