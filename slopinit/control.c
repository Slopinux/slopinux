/*
 * PID 1 control socket (D-019). include/slopinit.h describes the requests and answers.
 * The socket is root-only; slopctl is the intended client.
 */

#include <errno.h>
#include <fcntl.h>
#include <slopio.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "control.h"
#include "logfwd.h"
#include "reload.h"
#include "service.h"
#include "slopinit.h"
#include "supervise.h"
#include "util.h"

#define CONTROL_CLIENTS 8
#define RESPONSE_MAX 16384
#define SERVICES_AVAILABLE "/etc/slop/services/available"
#define SERVICES_ENABLED "/etc/slop/services/enabled"

static struct service_table fresh_table;

struct control_client {
    int fd;
    size_t len;
    char input[SLOPINIT_CONTROL_LINE_MAX];
};

static int listener = -1;
static struct control_client clients[CONTROL_CLIENTS];

static int out_printf(char *out, size_t cap, size_t *used, const char *format, ...)
{
    va_list ap;
    int n;

    if (*used >= cap)
        return -1;
    va_start(ap, format);
    n = vsnprintf(out + *used, cap - *used, format, ap);
    va_end(ap);
    if (n < 0)
        return -1;
    if ((size_t)n >= cap - *used)
        return -1;
    *used += (size_t)n;
    return 0;
}

int control_init(void)
{
    struct sockaddr_un addr;
    socklen_t len;
    int i;

    for (i = 0; i < CONTROL_CLIENTS; i++)
        clients[i].fd = -1;
    if (slop_mkdir_p("/run/slop") != 0) {
        slop_log("slopinit: cannot create /run/slop: errno %d\n", errno);
        return -1;
    }
    (void)unlink(SLOPINIT_CONTROL_SOCKET);
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listener < 0) {
        slop_log("slopinit: cannot create the control socket: errno %d\n", errno);
        return -1;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(SLOPINIT_CONTROL_SOCKET) >= sizeof addr.sun_path) {
        slop_log("slopinit: control socket path too long\n");
        (void)close(listener);
        listener = -1;
        return -1;
    }
    (void)strcpy(addr.sun_path, SLOPINIT_CONTROL_SOCKET);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                      strlen(SLOPINIT_CONTROL_SOCKET) + 1);
    if (bind(listener, (struct sockaddr *)&addr, len) != 0 ||
        chmod(SLOPINIT_CONTROL_SOCKET, 0600) != 0 || listen(listener, 8) != 0) {
        slop_log("slopinit: cannot set up the control socket: errno %d\n", errno);
        (void)close(listener);
        listener = -1;
        return -1;
    }
    return listener;
}

int control_fd(void)
{
    return listener;
}

int control_client_fds(int *fds, int max)
{
    int count = 0;
    int i;

    for (i = 0; i < CONTROL_CLIENTS && count < max; i++) {
        if (clients[i].fd >= 0)
            fds[count++] = clients[i].fd;
    }
    return count;
}

static int enable_unit(struct service_table *table, const char *name, int now,
                       char *out, size_t cap, size_t *used)
{
    char available[SLOP_PATH_MAX];
    char enabled[SLOP_PATH_MAX];
    char expected[SLOP_PATH_MAX];
    char target[SLOP_PATH_MAX];
    struct stat st;
    ssize_t n;
    int index = service_find(table, name);

    if (index < 0) {
        (void)out_printf(out, cap, used, "ERR unknown service\n");
        return -1;
    }
    if (snprintf(available, sizeof available, "%s/%s.conf",
                 "/etc/slop/services/available", name) >= (int)sizeof available ||
        snprintf(enabled, sizeof enabled, "%s/%s.conf",
                 "/etc/slop/services/enabled", name) >= (int)sizeof enabled ||
        snprintf(expected, sizeof expected, "../available/%s.conf", name) >=
            (int)sizeof expected) {
        (void)out_printf(out, cap, used, "ERR path too long\n");
        return -1;
    }
    if (stat(available, &st) != 0) {
        (void)out_printf(out, cap, used, "ERR available unit is missing: errno %d\n",
                         errno);
        return -1;
    }
    if (lstat(enabled, &st) == 0) {
        if (!S_ISLNK(st.st_mode)) {
            (void)out_printf(out, cap, used, "ERR enabled entry is not a symlink\n");
            return -1;
        }
        n = readlink(enabled, target, sizeof target - 1);
        if (n < 0 || (size_t)n >= sizeof target - 1) {
            (void)out_printf(out, cap, used, "ERR cannot read enabled symlink\n");
            return -1;
        }
        target[n] = '\0';
        if (strcmp(target, expected) != 0) {
            (void)out_printf(out, cap, used, "ERR enabled symlink has a wrong target\n");
            return -1;
        }
    } else if (errno != ENOENT) {
        (void)out_printf(out, cap, used, "ERR cannot inspect enabled path: errno %d\n",
                         errno);
        return -1;
    } else {
        if (symlink(expected, enabled) != 0) {
            (void)out_printf(out, cap, used, "ERR cannot create enabled symlink: errno %d\n",
                             errno);
            return -1;
        }
    }
    table->services[index].enabled = 1;
    if (now && supervise_start_unit(table, index, 1) != 0) {
        (void)out_printf(out, cap, used, "ERR cannot start %s\n", name);
        return -1;
    }
    (void)out_printf(out, cap, used, "OK\n");
    return 0;
}

static int disable_unit(struct service_table *table, const char *name, char *out,
                        size_t cap, size_t *used)
{
    char enabled[SLOP_PATH_MAX];
    int index = service_find(table, name);

    if (index < 0) {
        (void)out_printf(out, cap, used, "ERR unknown service\n");
        return -1;
    }
    if (snprintf(enabled, sizeof enabled, "%s/%s.conf",
                 "/etc/slop/services/enabled", name) >= (int)sizeof enabled) {
        (void)out_printf(out, cap, used, "ERR path too long\n");
        return -1;
    }
    if (unlink(enabled) != 0 && errno != ENOENT) {
        (void)out_printf(out, cap, used, "ERR cannot remove enabled symlink: errno %d\n",
                         errno);
        return -1;
    }
    table->services[index].enabled = 0;
    (void)out_printf(out, cap, used, "OK\n");
    return 0;
}

static void carry_runtime(struct service *dst, const struct service *src)
{
    dst->state = src->state;
    dst->pid = src->pid;
    dst->exit_status = src->exit_status;
    dst->manual_stop = src->manual_stop;
    dst->stop_failed = src->stop_failed;
    dst->notify_fd = src->notify_fd;
    dst->notify_peer = src->notify_peer;
    dst->notify_used = src->notify_used;
    memcpy(dst->notify_message, src->notify_message, src->notify_used);
    dst->start_time_ms = src->start_time_ms;
    dst->restart_at_ms = src->restart_at_ms;
    dst->restart_attempts = src->restart_attempts;
    dst->out_fd = src->out_fd;
    dst->err_fd = src->err_fd;
    memcpy(dst->out_line, src->out_line, sizeof dst->out_line);
    dst->out_len = src->out_len;
    memcpy(dst->err_line, src->err_line, sizeof dst->err_line);
    dst->err_len = src->err_len;
}

/*
 * Apply a reload plan: stop what must stop (dependents first), swap in the new
 * definitions, carry the runtime state of untouched units and start the start/restart
 * entries in dependency order. `only` is NULL for a full reload or the single NAME
 * otherwise. Updates plan entries' failed flag.
 */
static int reload_apply(struct control_context *context,
                        const struct service_table *fresh,
                        struct reload_plan *plan, const char *only)
{
    static struct service_table final_table;
    struct service_table *table = context->table;
    int *order = context->order;
    int *order_count = context->order_count;
    int i;

    for (i = *order_count - 1; i >= 0; i--) {
        struct service *svc = &table->services[order[i]];
        struct reload_entry *entry = reload_plan_find(plan, svc->name);

        if (entry == NULL ||
            (entry->action != RELOAD_STOP && entry->action != RELOAD_RESTART))
            continue;
        if (!service_is_active(svc))
            continue;
        if (supervise_stop(table, svc) != 0) {
            entry->failed = 1;
            slop_log("slopinit: reload: cannot stop %s\n", svc->name);
            return -1;
        }
    }

    memset(&final_table, 0, sizeof final_table);
    if (only == NULL) {
        for (i = 0; i < fresh->count; i++) {
            const struct service *svc = &fresh->services[i];
            int old_index = service_find(table, svc->name);
            struct reload_entry *entry = reload_plan_find(plan, svc->name);
            struct service *dst;

            if (final_table.count >= SLOP_MAX_SERVICES)
                return -1;
            dst = &final_table.services[final_table.count++];
            *dst = *svc;
            if (old_index >= 0 && entry != NULL &&
                entry->action == RELOAD_UNCHANGED)
                carry_runtime(dst, &table->services[old_index]);
        }
        final_table.errors = fresh->errors;
        (void)snprintf(final_table.last_error, sizeof final_table.last_error,
                       "%s", fresh->last_error);
    } else {
        int old_index = service_find(table, only);
        int fresh_index = service_find(fresh, only);
        struct reload_entry *entry = reload_plan_find(plan, only);

        final_table = *table;
        if (fresh_index < 0)
            return -1;
        if (old_index >= 0) {
            final_table.services[old_index] = fresh->services[fresh_index];
        } else {
            if (final_table.count >= SLOP_MAX_SERVICES)
                return -1;
            final_table.services[final_table.count++] =
                fresh->services[fresh_index];
        }
        service_sort(&final_table);
        if (entry != NULL && entry->action == RELOAD_UNCHANGED && old_index >= 0) {
            int dst_index = service_find(&final_table, only);

            if (dst_index >= 0)
                carry_runtime(&final_table.services[dst_index],
                              &table->services[old_index]);
        }
    }

    for (i = 0; i < final_table.count; i++)
        service_build_argv(&final_table.services[i]);
    *table = final_table;
    {
        int ordered = service_order(table, order, SLOP_MAX_SERVICES);

        *order_count = ordered < 0 ? 0 : ordered;
    }

    for (i = 0; i < *order_count; i++) {
        struct service *svc = &table->services[order[i]];
        struct reload_entry *entry = reload_plan_find(plan, svc->name);
        int j;
        int blocked = 0;

        if (entry == NULL ||
            (entry->action != RELOAD_START && entry->action != RELOAD_RESTART))
            continue;
        if (!svc->enabled || svc->config_error || svc->cycle) {
            entry->failed = 1;
            svc->state = SERVICE_FAILED;
            continue;
        }
        for (j = 0; j < svc->requires_count; j++) {
            int dep = service_find(table, svc->requires[j]);

            if (dep < 0 || !supervise_satisfies(&table->services[dep])) {
                blocked = 1;
                break;
            }
        }
        if (blocked) {
            entry->failed = 1;
            svc->state = SERVICE_FAILED;
            slop_log("slopinit: reload: %s: a required unit is not running\n",
                     svc->name);
            continue;
        }
        svc->restart_attempts = 0;
        if (supervise_start(table, svc, svc->type != SERVICE_SIMPLE) != 0)
            entry->failed = 1;
    }
    return 0;
}

static const char *reload_result_name(const struct reload_entry *entry)
{
    if (entry->failed)
        return "failed";
    switch (entry->action) {
    case RELOAD_START:
        return "started";
    case RELOAD_STOP:
        return "stopped";
    case RELOAD_RESTART:
        return "restarted";
    case RELOAD_UNCHANGED:
        return "unchanged";
    }
    return "unknown";
}

static void log_kept_group_snapshot(void *context, const char *name,
                                    const char *reason)
{
    (void)context;
    slop_log("slopinit: reload: %s: group list lookup failed: %s; "
             "keeping the running group list\n",
             name, reason[0] != '\0' ? reason : "unknown error");
}

/*
 * RELOAD [NAME]: re-read available/ and enabled/ and reconcile the running table.
 * From the reloaded definitions a unit gets one of: started (new or newly enabled),
 * stopped (disabled or removed), restarted (running definition changed, or an active
 * dependent of one; a change to a stopped unit only updates its definition) or
 * unchanged. NAME restricts the whole reconciliation to that unit and is rejected
 * for an unknown or disabled name.
 */
static void handle_reload(struct control_context *context, const char *name,
                          char *out, size_t cap, size_t *used)
{
    int fresh_order[SLOP_MAX_SERVICES];
    struct reload_plan plan;
    char error[128];
    int i;

    if (service_load(&fresh_table, SERVICES_AVAILABLE, SERVICES_ENABLED) < 0) {
        (void)out_printf(out, cap, used, "ERR cannot re-read the service units: %s\n",
                         fresh_table.last_error[0] != '\0'
                             ? fresh_table.last_error
                             : "directory error");
        return;
    }
    (void)service_order(&fresh_table, fresh_order, SLOP_MAX_SERVICES);
    /* As at boot, configuration errors go to the console and journal: a unit whose
     * user or group cannot be resolved names the reason, e.g. FILE:LINE (D-077). */
    if (fresh_table.errors != 0)
        slop_log("slopinit: reload: %d service configuration error(s); last: %s\n",
                 fresh_table.errors, fresh_table.last_error);
    (void)reload_keep_running_groups(&fresh_table, context->table, name,
                                     log_kept_group_snapshot, NULL);
    memset(&plan, 0, sizeof plan);
    if (name == NULL) {
        if (reload_plan_all(context->table, &fresh_table, &plan) != 0) {
            (void)out_printf(out, cap, used, "ERR cannot plan the reload\n");
            return;
        }
        slop_log("slopinit: control reload\n");
        if (reload_apply(context, &fresh_table, &plan, NULL) != 0) {
            (void)out_printf(out, cap, used, "ERR cannot apply the reload\n");
            return;
        }
    } else {
        if (reload_plan_one(context->table, &fresh_table, name, &plan, error,
                            sizeof error) != 0) {
            (void)out_printf(out, cap, used, "ERR %s\n", error);
            return;
        }
        slop_log("slopinit: control reload %s\n", name);
        if (reload_apply(context, &fresh_table, &plan, name) != 0) {
            (void)out_printf(out, cap, used, "ERR cannot apply the reload\n");
            return;
        }
    }
    (void)out_printf(out, cap, used, "OK\n");
    for (i = 0; i < plan.count; i++)
        (void)out_printf(out, cap, used, "%s\t%s\n", plan.entries[i].name,
                         reload_result_name(&plan.entries[i]));
    (void)out_printf(out, cap, used, "END\n");
}

static void handle_command(struct control_context *context, char *line, char *out,
                           size_t cap, size_t *used)
{
    struct service_table *table = context->table;
    char *save = NULL;
    char *command = strtok_r(line, " \t\r", &save);
    char *name = strtok_r(NULL, " \t\r", &save);
    char *extra = strtok_r(NULL, " \t\r", &save);
    int index;
    int i;

    if (command == NULL) {
        (void)out_printf(out, cap, used, "ERR empty command\n");
        return;
    }
    if (strcmp(command, "LIST") == 0) {
        if (name != NULL) {
            (void)out_printf(out, cap, used, "ERR LIST takes no argument\n");
            return;
        }
        (void)out_printf(out, cap, used, "OK\n");
        for (i = 0; i < table->count; i++) {
            struct service *svc = &table->services[i];

            (void)out_printf(out, cap, used, "%s\t%s\t%s\t%d\t%s\n",
                             svc->name, service_state_name(svc->state),
                             svc->enabled ? "enabled" : "disabled",
                             (int)svc->pid, svc->description);
        }
        (void)out_printf(out, cap, used, "END\n");
        return;
    }
    if (strcmp(command, "POWEROFF") == 0) {
        if (name != NULL) {
            (void)out_printf(out, cap, used, "ERR POWEROFF takes no argument\n");
            return;
        }
        context->shutdown_request = 1;
        (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "REBOOT") == 0) {
        if (name != NULL) {
            (void)out_printf(out, cap, used, "ERR REBOOT takes no argument\n");
            return;
        }
        context->shutdown_request = 2;
        (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "RELOAD") == 0) {
        if (extra != NULL) {
            (void)out_printf(out, cap, used, "ERR RELOAD takes at most one name\n");
            return;
        }
        if (name != NULL && !slop_valid_name(name)) {
            (void)out_printf(out, cap, used,
                             "ERR a valid service name is required\n");
            return;
        }
        handle_reload(context, name, out, cap, used);
        return;
    }
    if (name == NULL || !slop_valid_name(name)) {
        (void)out_printf(out, cap, used, "ERR a valid service name is required\n");
        return;
    }
    if (extra != NULL && strcmp(command, "ENABLE") != 0) {
        (void)out_printf(out, cap, used, "ERR unexpected argument\n");
        return;
    }
    index = service_find(table, name);
    if (index < 0) {
        (void)out_printf(out, cap, used, "ERR unknown service\n");
        return;
    }
    slop_log("slopinit: control %s %s\n", command, name);
    if (strcmp(command, "STATUS") == 0) {
        struct service *svc = &table->services[index];

        (void)out_printf(out, cap, used,
                         "OK\nname=%s\nstate=%s\nenabled=%s\npid=%d\nexit=%d\n"
                         "description=%s\nEND\n",
                         svc->name, service_state_name(svc->state),
                         svc->enabled ? "yes" : "no", (int)svc->pid,
                         svc->exit_status, svc->description);
        return;
    }
    if (strcmp(command, "START") == 0) {
        if (supervise_start_unit(table, index, 1) != 0)
            (void)out_printf(out, cap, used, "ERR cannot start %s\n", name);
        else
            (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "STOP") == 0) {
        if (supervise_stop_unit(table, index) != 0)
            (void)out_printf(out, cap, used, "ERR cannot stop %s\n", name);
        else
            (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "RESTART") == 0) {
        if (supervise_stop_unit(table, index) != 0 ||
            supervise_start_unit(table, index, 1) != 0)
            (void)out_printf(out, cap, used, "ERR cannot restart %s\n", name);
        else
            (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "ENABLE") == 0) {
        if (extra != NULL && strcmp(extra, "NOW") != 0) {
            (void)out_printf(out, cap, used, "ERR ENABLE takes only --now\n");
            return;
        }
        (void)enable_unit(table, name, extra != NULL, out, cap, used);
        return;
    }
    if (strcmp(command, "DISABLE") == 0) {
        (void)disable_unit(table, name, out, cap, used);
        return;
    }
    (void)out_printf(out, cap, used, "ERR unknown command\n");
}

static void process_client(struct control_context *context, int slot)
{
    struct control_client *client = &clients[slot];
    char response[RESPONSE_MAX];
    size_t used = 0;
    int flags;

    client->input[client->len] = '\0';
    slop_log("slopinit: control command '%s'\n", client->input);
    handle_command(context, client->input, response, sizeof response, &used);
    if (used == 0)
        (void)out_printf(response, sizeof response, &used, "ERR internal\n");
    flags = fcntl(client->fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(client->fd, F_SETFL, flags & ~O_NONBLOCK);
    (void)slop_write_all(client->fd, response, used);
    (void)close(client->fd);
    client->fd = -1;
    client->len = 0;
}

void control_handle(struct control_context *context)
{
    int i;

    for (;;) {
        int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        int slot = -1;

        if (fd < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        for (i = 0; i < CONTROL_CLIENTS; i++) {
            if (clients[i].fd < 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            (void)close(fd);
            continue;
        }
        clients[slot].fd = fd;
        clients[slot].len = 0;
    }

    for (i = 0; i < CONTROL_CLIENTS; i++) {
        struct control_client *client = &clients[i];

        if (client->fd < 0)
            continue;
        for (;;) {
            char buffer[128];
            ssize_t n = read(client->fd, buffer, sizeof buffer);
            size_t j;

            if (n > 0) {
                for (j = 0; j < (size_t)n; j++) {
                    if (client->len + 1 >= sizeof client->input) {
                        (void)close(client->fd);
                        client->fd = -1;
                        client->len = 0;
                        break;
                    }
                    client->input[client->len++] = buffer[j];
                    if (buffer[j] == '\n') {
                        client->input[client->len - 1] = '\0';
                        process_client(context, i);
                        break;
                    }
                }
                if (client->fd < 0)
                    break;
                continue;
            }
            if (n == 0) {
                (void)close(client->fd);
                client->fd = -1;
                client->len = 0;
                break;
            }
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            (void)close(client->fd);
            client->fd = -1;
            client->len = 0;
            break;
        }
    }
}

void control_close(void)
{
    int i;

    if (listener >= 0) {
        (void)close(listener);
        listener = -1;
    }
    for (i = 0; i < CONTROL_CLIENTS; i++) {
        if (clients[i].fd >= 0) {
            (void)close(clients[i].fd);
            clients[i].fd = -1;
        }
    }
    (void)unlink(SLOPINIT_CONTROL_SOCKET);
}
