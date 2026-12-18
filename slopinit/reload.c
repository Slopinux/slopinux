/*
 * Reload reconciliation (Stage 6 #8). Planning is pure: it compares the running
 * table with a freshly loaded one and decides, per unit, whether to leave it alone,
 * start it, stop it or restart it. The caller applies the plan (stops first, swaps
 * the table, then starts) so this half can be unit-tested on the host.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "reload.h"
#include "service.h"

static int can_keep_running_groups(const struct service *old,
                                   const struct service *fresh)
{
    if (!fresh->enabled || fresh->group_count >= 0 ||
        fresh->group_error == E2BIG)
        return 0;
    if (!fresh->has_user || !old->has_user || !service_is_active(old))
        return 0;
    if (old->group_count <= 0 || old->group_error != 0 ||
        old->group_count > (int)(sizeof old->groups / sizeof old->groups[0]))
        return 0;
    return strcmp(old->user, fresh->user) == 0 && old->gid == fresh->gid;
}

int reload_keep_running_groups(struct service_table *fresh,
                               const struct service_table *old, const char *only,
                               reload_group_kept_fn kept, void *context)
{
    int kept_count = 0;
    int i;

    for (i = 0; i < fresh->count; i++) {
        struct service *svc = &fresh->services[i];
        const struct service *running;
        char reason[sizeof svc->group_error_reason];
        int old_index;

        if (only != NULL && strcmp(svc->name, only) != 0)
            continue;
        old_index = service_find(old, svc->name);
        if (old_index < 0)
            continue;
        running = &old->services[old_index];
        if (!can_keep_running_groups(running, svc))
            continue;
        (void)snprintf(reason, sizeof reason, "%s", svc->group_error_reason);
        memcpy(svc->groups, running->groups,
               (size_t)running->group_count * sizeof running->groups[0]);
        svc->group_count = running->group_count;
        svc->group_error = 0;
        svc->group_error_reason[0] = '\0';
        kept_count++;
        if (kept != NULL)
            kept(context, svc->name, reason);
    }
    return kept_count;
}

static int add_entry(struct reload_plan *plan, const char *name,
                     enum reload_action action)
{
    if (plan->count >= SLOP_RELOAD_MAX)
        return -1;
    (void)snprintf(plan->entries[plan->count].name, SLOP_NAME_MAX, "%s", name);
    plan->entries[plan->count].action = action;
    plan->entries[plan->count].failed = 0;
    plan->count++;
    return 0;
}

static enum reload_action decide(const struct service *old,
                                 const struct service *fresh)
{
    if (!fresh->enabled)
        return old != NULL && service_is_active(old) ? RELOAD_STOP
                                                     : RELOAD_UNCHANGED;
    if (old == NULL)
        return RELOAD_START;
    if (!old->enabled)
        return service_is_active(old) ? RELOAD_RESTART : RELOAD_START;
    if (!service_definition_equal(old, fresh))
        return service_is_active(old) ? RELOAD_RESTART : RELOAD_UNCHANGED;
    return RELOAD_UNCHANGED;
}

struct reload_entry *reload_plan_find(struct reload_plan *plan, const char *name)
{
    int i;

    for (i = 0; i < plan->count; i++) {
        if (strcmp(plan->entries[i].name, name) == 0)
            return &plan->entries[i];
    }
    return NULL;
}

static int push_cascades(const struct service_table *old,
                         const struct service_table *fresh,
                         struct reload_plan *plan)
{
    int changed = 1;
    int rounds = 0;

    while (changed && rounds++ <= SLOP_MAX_SERVICES) {
        int i;
        int j;

        changed = 0;
        for (i = 0; i < old->count; i++) {
            const struct service *svc = &old->services[i];
            struct reload_entry *entry;
            int stop = 0;
            int restart = 0;

            if (!service_is_active(svc))
                continue;
            entry = reload_plan_find(plan, svc->name);
            if (entry == NULL || entry->action == RELOAD_STOP)
                continue;
            for (j = 0; j < svc->requires_count; j++) {
                struct reload_entry *dep = reload_plan_find(plan, svc->requires[j]);

                if (dep == NULL)
                    continue;
                if (dep->action == RELOAD_STOP)
                    stop = 1;
                else if (dep->action == RELOAD_RESTART)
                    restart = 1;
            }
            if (stop && entry->action != RELOAD_STOP) {
                entry->action = RELOAD_STOP;
                changed = 1;
            } else if (restart && entry->action == RELOAD_UNCHANGED) {
                int fresh_index = service_find(fresh, svc->name);

                if (fresh_index >= 0 && fresh->services[fresh_index].enabled) {
                    entry->action = RELOAD_RESTART;
                    changed = 1;
                }
            }
        }
    }
    return 0;
}

int reload_plan_all(const struct service_table *old,
                    const struct service_table *fresh, struct reload_plan *plan)
{
    int i;

    memset(plan, 0, sizeof *plan);
    for (i = 0; i < fresh->count; i++) {
        const struct service *svc = &fresh->services[i];
        int old_index = service_find(old, svc->name);
        enum reload_action action = decide(
            old_index >= 0 ? &old->services[old_index] : NULL, svc);

        if (add_entry(plan, svc->name, action) != 0)
            return -1;
    }
    for (i = 0; i < old->count; i++) {
        const struct service *svc = &old->services[i];

        if (service_find(fresh, svc->name) >= 0)
            continue;
        if (add_entry(plan, svc->name,
                      service_is_active(svc) ? RELOAD_STOP : RELOAD_UNCHANGED) != 0)
            return -1;
    }
    return push_cascades(old, fresh, plan);
}

int reload_plan_one(const struct service_table *old,
                    const struct service_table *fresh, const char *name,
                    struct reload_plan *plan, char *error, size_t cap)
{
    int fresh_index = service_find(fresh, name);
    int old_index;
    enum reload_action action;

    memset(plan, 0, sizeof *plan);
    if (fresh_index < 0) {
        (void)snprintf(error, cap, "unknown service");
        return -1;
    }
    if (!fresh->services[fresh_index].enabled) {
        (void)snprintf(error, cap, "service is disabled");
        return -1;
    }
    old_index = service_find(old, name);
    action = decide(old_index >= 0 ? &old->services[old_index] : NULL,
                    &fresh->services[fresh_index]);
    return add_entry(plan, name, action);
}

const char *reload_action_name(enum reload_action action)
{
    switch (action) {
    case RELOAD_UNCHANGED:
        return "unchanged";
    case RELOAD_START:
        return "start";
    case RELOAD_STOP:
        return "stop";
    case RELOAD_RESTART:
        return "restart";
    }
    return "unknown";
}

