#ifndef SLOPINIT_SERVICE_H
#define SLOPINIT_SERVICE_H

#include <stddef.h>
#include <sys/types.h>

#include "util.h"

#define SLOP_MAX_SERVICES 64
#define SLOP_NAME_MAX 64
#define SLOP_PATH_MAX 256
#define SLOP_ARG_MAX 32
#define SLOP_DEP_MAX 16
#define SLOP_DESC_MAX 128
#define SLOP_LINE_MAX 2048
#define SLOP_ACCOUNT_MAX 257
#define SLOP_ID_PATH_MAX 512

enum service_type {
    SERVICE_SIMPLE,
    SERVICE_ONESHOT
};

enum restart_policy {
    RESTART_NO,
    RESTART_ON_FAILURE,
    RESTART_ALWAYS
};

enum service_state {
    SERVICE_STOPPED,
    SERVICE_STARTING,
    SERVICE_RUNNING,
    SERVICE_STOPPING,
    SERVICE_EXITED,
    SERVICE_FAILED,
    SERVICE_RESTARTING
};

/*
 * console = no: output goes to the journal only; yes: also echoed to the console;
 * interactive: stdin, stdout and stderr are /dev/console itself, which becomes the
 * service's controlling terminal (simple units only; output is not journaled).
 */
#define SERVICE_CONSOLE_NO          0
#define SERVICE_CONSOLE_YES         1
#define SERVICE_CONSOLE_INTERACTIVE 2

struct service {
    char name[SLOP_NAME_MAX];
    char description[SLOP_DESC_MAX];
    char exec[SLOP_PATH_MAX];
    char args[SLOP_ARG_MAX][SLOP_PATH_MAX];
    int arg_count;
    char *argv[SLOP_ARG_MAX + 2];
    char workdir[SLOP_PATH_MAX];
    /* user/group are unit-file names; uid/gid, home and shell are resolved from the
     * passwd/group databases when the unit is loaded (D-048). */
    char user[SLOP_ACCOUNT_MAX];
    char group[SLOP_ACCOUNT_MAX];
    int has_user;
    int has_group;
    uid_t uid;
    gid_t gid;
    char home[SLOP_ID_PATH_MAX];
    char shell[SLOP_ID_PATH_MAX];
    enum service_type type;
    enum restart_policy restart;
    unsigned int restart_delay_ms;
    unsigned int stop_timeout_ms;
    unsigned int start_timeout_ms;
    char after[SLOP_DEP_MAX][SLOP_NAME_MAX];
    int after_count;
    char requires[SLOP_DEP_MAX][SLOP_NAME_MAX];
    int requires_count;
    int enabled;
    int config_error;
    int cycle;
    int console;            /* SERVICE_CONSOLE_NO, _YES or _INTERACTIVE */
    enum service_state state;
    pid_t pid;
    int exit_status;
    int manual_stop;
    slop_u64 start_time_ms;
    slop_u64 restart_at_ms;
    unsigned int restart_attempts;
    int out_fd;
    int err_fd;
    char out_line[SLOP_LINE_MAX];
    size_t out_len;
    char err_line[SLOP_LINE_MAX];
    size_t err_len;
};

struct service_table {
    struct service services[SLOP_MAX_SERVICES];
    int count;
    char last_error[SLOP_PATH_MAX + 128];
    int errors;
};

/* Load available units and mark those linked from the enabled directory. Returns
 * the number of units, or -1 when a directory itself cannot be read. Per-unit errors
 * are counted in table->errors and the last one is in table->last_error. */
int service_load(struct service_table *table, const char *available,
                 const char *enabled);

int service_find(const struct service_table *table, const char *name);

/* Topological order over after/requires. Units in a cycle are marked and excluded;
 * returns the number ordered, or -1 on error. */
int service_order(struct service_table *table, int *order, int max);

const char *service_state_name(enum service_state state);

#endif
