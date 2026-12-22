#ifndef SLOPINIT_SUPERVISE_H
#define SLOPINIT_SUPERVISE_H

#include "service.h"

/* Start a unit. With wait_ready, a oneshot is waited for and a notify unit is
 * waited for READY=1 before returning. */
int supervise_start(struct service_table *table, struct service *svc,
                    int wait_ready);

/* Start a unit by index, first starting its required units recursively. */
int supervise_start_unit(struct service_table *table, int index,
                         int with_requires);

/* How supervise_start_unit_with starts one unit's process (supervise_start in PID 1). */
typedef int (*supervise_start_fn)(struct service_table *table, struct service *svc,
                                  int wait_ready);

/* supervise_start_unit with START in place of supervise_start. The host unit test
 * uses it to walk the required-unit recursion without forking (#59). */
int supervise_start_unit_with(struct service_table *table, int index,
                              int with_requires, supervise_start_fn start);

/* Start every enabled unit in the supplied topological order. Returns the number of
 * units that could not start. */
int supervise_start_enabled(struct service_table *table, const int *order,
                            int count);

/* Request SIGTERM, wait up to stop_timeout, then SIGKILL. Returns 0 when the process
 * is gone. The caller is responsible for dependent units. */
int supervise_stop(struct service_table *table, struct service *svc);

/* Stop a unit and every unit that requires it, in reverse dependency order. */
int supervise_stop_unit(struct service_table *table, int index);

/* Stop all units in reverse topological order for shutdown. */
void supervise_stop_all(struct service_table *table, const int *order, int count);

/* Reap every child and update known units; unknown children are logged as orphans. */
void supervise_reap(struct service_table *table, int shutting_down);

/* Drain both output pipes of a unit. */
void supervise_read(struct service *svc);

/* Emit buffered partial lines and close the pipes after the child exits. */
void supervise_close_output(struct service *svc);

/* Start units whose restart timer expired. */
void supervise_timers(struct service_table *table, int shutting_down);

/* True when the unit completed successfully or is running (for requires). */
int supervise_satisfies(const struct service *svc);

/* Read a readiness message from a notify unit's socket; sets it RUNNING on READY=1.
 * Returns 1 when the unit became ready, 0 otherwise. */
int supervise_notify_event(struct service *svc);
int supervise_notify_fd(const struct service *svc);

/* Stop every active unit that requires NAME (transitively and deepest first) and
 * mark it failed. Used when a required unit fails after starting. */
void supervise_fail_dependents(struct service_table *table, const char *name);

#endif
