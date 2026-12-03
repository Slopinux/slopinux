/*
 * PID 1 control socket (D-019). One line per request, one response per connection:
 *   OK\n<body>END\n   or   ERR <message>\n
 * The socket is root-only; slopctl is the intended client.
 */

#include <errno.h>
#include <fcntl.h>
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
#include "service.h"
#include "supervise.h"
#include "util.h"

#define CONTROL_CLIENTS 8
#define RESPONSE_MAX 16384

struct control_client {
    int fd;
    size_t len;
    char input[CONTROL_LINE_MAX];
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
    (void)unlink(CONTROL_SOCKET);
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listener < 0) {
        slop_log("slopinit: cannot create the control socket: errno %d\n", errno);
        return -1;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(CONTROL_SOCKET) >= sizeof addr.sun_path) {
        slop_log("slopinit: control socket path too long\n");
        (void)close(listener);
        listener = -1;
        return -1;
    }
    (void)strcpy(addr.sun_path, CONTROL_SOCKET);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                      strlen(CONTROL_SOCKET) + 1);
    if (bind(listener, (struct sockaddr *)&addr, len) != 0 ||
        chmod(CONTROL_SOCKET, 0600) != 0 || listen(listener, 8) != 0) {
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

static int enable_unit(struct service_table *table, const char *name, char *out,
                       size_t cap, size_t *used)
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

static void handle_command(struct control_context *context, char *line, char *out,
                           size_t cap, size_t *used)
{
    struct service_table *table = context->table;
    char *save = NULL;
    char *command = strtok_r(line, " \t\r", &save);
    char *name = strtok_r(NULL, " \t\r", &save);
    int index;

    if (command == NULL) {
        (void)out_printf(out, cap, used, "ERR empty command\n");
        return;
    }
    if (strcmp(command, "LIST") == 0) {
        int i;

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
        context->shutdown_request = 1;
        (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (strcmp(command, "REBOOT") == 0) {
        context->shutdown_request = 2;
        (void)out_printf(out, cap, used, "OK\n");
        return;
    }
    if (name == NULL || !slop_valid_name(name)) {
        (void)out_printf(out, cap, used, "ERR a valid service name is required\n");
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
        (void)enable_unit(table, name, out, cap, used);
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
    (void)unlink(CONTROL_SOCKET);
}
