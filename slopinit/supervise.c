/*
 * Service supervision: fork/exec, output pipes, restart policy and stop timeouts
 * (D-019). Every child runs in its own session so a stop can signal its process group.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "logfwd.h"
#include "service.h"
#include "supervise.h"
#include "util.h"

static void sleep_ms(unsigned int ms)
{
    struct timespec req;

    req.tv_sec = (time_t)(ms / 1000U);
    req.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

static void emit(struct service *svc, const char *stream, const char *data,
                 size_t len)
{
    if (len == 0)
        return;
    logfwd_record(svc->name, (int)svc->pid, stream, data, len);
    if (svc->console) {
        char prefix[SLOP_NAME_MAX + 4];
        int n = snprintf(prefix, sizeof prefix, "[%s] ", svc->name);

        if (n > 0) {
            (void)slop_write_all(1, prefix, (size_t)n);
            (void)slop_write_all(1, data, len);
        }
    }
}

static void feed(struct service *svc, int is_err, const char *data, size_t len)
{
    char *line = is_err ? svc->err_line : svc->out_line;
    size_t *used = is_err ? &svc->err_len : &svc->out_len;
    size_t i;

    for (i = 0; i < len; i++) {
        line[*used] = data[i];
        (*used)++;
        if (data[i] == '\n' || *used == SLOP_LINE_MAX) {
            emit(svc, is_err ? "err" : "out", line, *used);
            *used = 0;
        }
    }
}

static void read_one(struct service *svc, int is_err)
{
    int *fd = is_err ? &svc->err_fd : &svc->out_fd;
    char buffer[1024];

    while (*fd >= 0) {
        ssize_t n = read(*fd, buffer, sizeof buffer);

        if (n > 0) {
            feed(svc, is_err, buffer, (size_t)n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        (void)close(*fd);
        *fd = -1;
    }
}

void supervise_read(struct service *svc)
{
    read_one(svc, 0);
    read_one(svc, 1);
}

static void flush_line(struct service *svc, int is_err)
{
    char *line = is_err ? svc->err_line : svc->out_line;
    size_t *used = is_err ? &svc->err_len : &svc->out_len;

    if (*used > 0) {
        emit(svc, is_err ? "err" : "out", line, *used);
        *used = 0;
    }
}

void supervise_close_output(struct service *svc)
{
    supervise_read(svc);
    flush_line(svc, 0);
    flush_line(svc, 1);
    if (svc->out_fd >= 0) {
        (void)close(svc->out_fd);
        svc->out_fd = -1;
    }
    if (svc->err_fd >= 0) {
        (void)close(svc->err_fd);
        svc->err_fd = -1;
    }
}

static int make_pipe(int fds[2])
{
    int flags;

    fds[0] = -1;
    fds[1] = -1;
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    flags = fcntl(fds[0], F_GETFL, 0);
    if (flags < 0 || fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) != 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        fds[0] = -1;
        fds[1] = -1;
        return -1;
    }
    return 0;
}

static void child_exec(struct service *svc, int in_fd, int out_fd, int err_fd)
{
    char message[512];
    int null_fd;
    sigset_t empty;
    int n;

    (void)setsid();
    (void)sigemptyset(&empty);
    (void)sigprocmask(SIG_SETMASK, &empty, NULL);
    null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (null_fd >= 0) {
        (void)dup2(null_fd, 0);
        if (null_fd > 2)
            (void)close(null_fd);
    }
    (void)dup2(out_fd, 1);
    (void)dup2(err_fd, 2);
    if (in_fd > 2)
        (void)close(in_fd);
    if (out_fd > 2)
        (void)close(out_fd);
    if (err_fd > 2)
        (void)close(err_fd);

    if (strcmp(svc->workdir, "/") != 0 && chdir(svc->workdir) != 0) {
        n = snprintf(message, sizeof message,
                     "slopinit: %s: chdir %s failed: errno %d\n",
                     svc->name, svc->workdir, errno);
        if (n > 0)
            (void)slop_write_all(2, message, (size_t)n);
        _exit(127);
    }
    execve(svc->exec, svc->argv, environ);
    n = snprintf(message, sizeof message,
                 "slopinit: %s: exec %s failed: errno %d\n",
                 svc->name, svc->exec, errno);
    if (n > 0)
        (void)slop_write_all(2, message, (size_t)n);
    _exit(127);
}

static void finish_service(struct service_table *table, struct service *svc,
                           int status, int shutting_down)
{
    int clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;

    (void)table;
    supervise_close_output(svc);
    svc->pid = 0;
    svc->exit_status = status;
    if (svc->type == SERVICE_ONESHOT) {
        svc->state = clean ? SERVICE_EXITED : SERVICE_FAILED;
        slop_log("slopinit: %s %s (status %d)\n", svc->name,
                 clean ? "exited" : "failed", status);
        return;
    }
    if (shutting_down || svc->manual_stop) {
        svc->state = SERVICE_STOPPED;
        slop_log("slopinit: %s stopped\n", svc->name);
        return;
    }
    if (svc->restart == RESTART_ALWAYS ||
        (svc->restart == RESTART_ON_FAILURE && !clean)) {
        unsigned int delay = svc->restart_delay_ms;
        unsigned int shift = svc->restart_attempts;

        if (shift > 4)
            shift = 4;
        delay <<= shift;
        if (delay > 30000U)
            delay = 30000U;
        svc->state = SERVICE_RESTARTING;
        svc->restart_at_ms = slop_now_ms() + delay;
        svc->restart_attempts++;
        slop_log("slopinit: %s exited (status %d), restarting in %u ms\n",
                 svc->name, status, delay);
        return;
    }
    svc->state = clean ? SERVICE_EXITED : SERVICE_FAILED;
    slop_log("slopinit: %s %s (status %d)\n", svc->name,
             clean ? "exited" : "failed", status);
}

void supervise_reap(struct service_table *table, int shutting_down)
{
    for (;;) {
        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);
        int index = -1;
        int i;

        if (pid > 0) {
            for (i = 0; i < table->count; i++) {
                if (table->services[i].pid == pid) {
                    index = i;
                    break;
                }
            }
            if (index >= 0) {
                finish_service(table, &table->services[index], status,
                               shutting_down);
            } else {
                slop_log("slopinit: reaped orphan pid %d (status %d)\n",
                         (int)pid, status);
            }
            continue;
        }
        if (pid == 0)
            return;
        if (errno == EINTR)
            continue;
        return; /* ECHILD */
    }
}

int supervise_start(struct service_table *table, struct service *svc,
                    int wait_oneshot)
{
    int out[2];
    int err[2];
    pid_t pid;
    int status;

    if (svc->config_error || svc->cycle)
        return -1;
    if (svc->pid > 0)
        return 0;
    out[0] = out[1] = err[0] = err[1] = -1;
    if (make_pipe(out) != 0) {
        svc->state = SERVICE_FAILED;
        slop_log("slopinit: %s: cannot create stdout pipe (errno %d)\n",
                 svc->name, errno);
        return -1;
    }
    if (make_pipe(err) != 0) {
        (void)close(out[0]);
        (void)close(out[1]);
        out[0] = out[1] = -1;
        svc->state = SERVICE_FAILED;
        slop_log("slopinit: %s: cannot create stderr pipe (errno %d)\n",
                 svc->name, errno);
        return -1;
    }

    pid = fork();
    if (pid == 0) {
        child_exec(svc, out[0], out[1], err[1]);
        _exit(127);
    }
    (void)close(out[1]);
    (void)close(err[1]);
    if (pid < 0) {
        (void)close(out[0]);
        (void)close(err[0]);
        svc->state = SERVICE_FAILED;
        slop_log("slopinit: %s: fork failed (errno %d)\n", svc->name, errno);
        return -1;
    }

    svc->pid = pid;
    svc->out_fd = out[0];
    svc->err_fd = err[0];
    svc->exit_status = 0;
    svc->manual_stop = 0;
    svc->out_len = 0;
    svc->err_len = 0;
    svc->state = svc->type == SERVICE_ONESHOT ? SERVICE_STARTING
                                              : SERVICE_RUNNING;
    slop_log("slopinit: started %s (pid %d)\n", svc->name, (int)pid);

    if (svc->type == SERVICE_ONESHOT && wait_oneshot) {
        do {
            pid = waitpid(svc->pid, &status, 0);
        } while (pid < 0 && errno == EINTR);
        if (pid == svc->pid) {
            finish_service(table, svc, status, 0);
        } else if (pid < 0) {
            slop_log("slopinit: %s: wait failed (errno %d)\n", svc->name, errno);
            return -1;
        }
    }
    return 0;
}

static void signal_service(struct service *svc, int sig)
{
    if (svc->pid <= 0)
        return;
    if (kill(-svc->pid, sig) != 0)
        (void)kill(svc->pid, sig);
}

int supervise_stop(struct service_table *table, struct service *svc)
{
    slop_u64 deadline;
    slop_u64 kill_deadline;

    if (svc->pid <= 0) {
        svc->state = SERVICE_STOPPED;
        return 0;
    }
    svc->manual_stop = 1;
    svc->state = SERVICE_STOPPING;
    slop_log("slopinit: stopping %s (pid %d)\n", svc->name, (int)svc->pid);
    signal_service(svc, SIGTERM);
    deadline = slop_now_ms() + svc->stop_timeout_ms;
    while (svc->pid > 0 && slop_now_ms() < deadline) {
        supervise_reap(table, 0);
        if (svc->pid > 0)
            sleep_ms(10);
    }
    if (svc->pid <= 0)
        return 0;

    slop_log("slopinit: %s did not stop, sending SIGKILL\n", svc->name);
    signal_service(svc, SIGKILL);
    kill_deadline = slop_now_ms() + 2000U;
    while (svc->pid > 0 && slop_now_ms() < kill_deadline) {
        supervise_reap(table, 0);
        if (svc->pid > 0)
            sleep_ms(10);
    }
    if (svc->pid > 0) {
        slop_log("slopinit: %s is still present after SIGKILL\n", svc->name);
        return -1;
    }
    return 0;
}

void supervise_timers(struct service_table *table, int shutting_down)
{
    slop_u64 now = slop_now_ms();
    int i;

    for (i = 0; i < table->count; i++) {
        struct service *svc = &table->services[i];

        if (svc->state != SERVICE_RESTARTING)
            continue;
        if (shutting_down || now < svc->restart_at_ms)
            continue;
        if (supervise_start(table, svc, 0) != 0)
            svc->state = SERVICE_FAILED;
    }
}

int supervise_satisfies(const struct service *svc)
{
    if (svc->state == SERVICE_RUNNING)
        return 1;
    if (svc->type == SERVICE_ONESHOT && svc->state == SERVICE_EXITED)
        return 1;
    return 0;
}

static int requires_service(const struct service *svc, const char *name)
{
    int i;

    for (i = 0; i < svc->requires_count; i++) {
        if (strcmp(svc->requires[i], name) == 0)
            return 1;
    }
    return 0;
}

static int start_requirements(struct service_table *table, struct service *svc,
                              int depth)
{
    int i;

    if (depth > SLOP_MAX_SERVICES)
        return -1;
    for (i = 0; i < svc->requires_count; i++) {
        int index = service_find(table, svc->requires[i]);

        if (index < 0)
            return -1;
        if (supervise_satisfies(&table->services[index]))
            continue;
        if (supervise_start_unit(table, index, 1) != 0)
            return -1;
    }
    return 0;
}

int supervise_start_unit(struct service_table *table, int index,
                         int with_requires)
{
    struct service *svc;

    if (index < 0 || index >= table->count)
        return -1;
    svc = &table->services[index];
    if (svc->config_error || svc->cycle)
        return -1;
    if (svc->pid > 0 || svc->state == SERVICE_RUNNING)
        return 0;
    if (with_requires && start_requirements(table, svc, 0) != 0) {
        svc->state = SERVICE_FAILED;
        slop_log("slopinit: %s: a required unit is not available\n", svc->name);
        return -1;
    }
    if (!supervise_satisfies(svc)) {
        int i;

        for (i = 0; i < svc->requires_count; i++) {
            int dep = service_find(table, svc->requires[i]);

            if (dep < 0 || !supervise_satisfies(&table->services[dep])) {
                svc->state = SERVICE_FAILED;
                slop_log("slopinit: %s: required unit '%s' is not running\n",
                         svc->name, svc->requires[i]);
                return -1;
            }
        }
    }
    svc->restart_attempts = 0;
    return supervise_start(table, svc, svc->type == SERVICE_ONESHOT);
}

int supervise_start_enabled(struct service_table *table, const int *order,
                            int count)
{
    int failures = 0;
    int i;

    for (i = 0; i < count; i++) {
        struct service *svc = &table->services[order[i]];
        int j;
        int missing = 0;

        if (!svc->enabled)
            continue;
        if (svc->config_error || svc->cycle) {
            failures++;
            continue;
        }
        for (j = 0; j < svc->requires_count; j++) {
            int dep = service_find(table, svc->requires[j]);

            if (dep < 0 || !supervise_satisfies(&table->services[dep])) {
                missing = 1;
                break;
            }
        }
        if (missing) {
            svc->state = SERVICE_FAILED;
            slop_log("slopinit: %s: required unit did not start\n", svc->name);
            failures++;
            continue;
        }
        if (supervise_start(table, svc,
                            svc->type == SERVICE_ONESHOT) != 0)
            failures++;
    }
    return failures;
}

static int stop_dependents(struct service_table *table, const char *name,
                           int depth)
{
    int i;

    if (depth > SLOP_MAX_SERVICES)
        return -1;
    for (i = 0; i < table->count; i++) {
        if (table->services[i].pid <= 0 &&
            table->services[i].state != SERVICE_RUNNING)
            continue;
        if (!requires_service(&table->services[i], name))
            continue;
        if (stop_dependents(table, table->services[i].name, depth + 1) != 0)
            return -1;
        if (supervise_stop(table, &table->services[i]) != 0)
            return -1;
    }
    return 0;
}

int supervise_stop_unit(struct service_table *table, int index)
{
    if (index < 0 || index >= table->count)
        return -1;
    if (stop_dependents(table, table->services[index].name, 0) != 0)
        return -1;
    return supervise_stop(table, &table->services[index]);
}

void supervise_stop_all(struct service_table *table, const int *order, int count)
{
    int i;

    for (i = count - 1; i >= 0; i--) {
        struct service *svc = &table->services[order[i]];

        svc->manual_stop = 1;
        if (svc->pid > 0 || svc->state == SERVICE_RUNNING ||
            svc->state == SERVICE_STARTING) {
            (void)supervise_stop(table, svc);
        }
    }
}
