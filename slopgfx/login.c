/* Ask the system's login check program about one password (D-238). The program is
 * another package's: accept only exact answers and refuse everything else.
 *
 * It gets "NAME\0PASSWORD\0" and end of file on descriptor 0, no arguments and an
 * empty environment. On descriptor 1 it answers with one struct identity: both IDs
 * zero for a refusal. It then exits with status 0 if the login is accepted or, after
 * its delay, with status 1 if it is refused. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "greeter.h"

/* Milliseconds left, at most 0 when the time is over or the clock fails. */
static long long left(const struct login_check *c)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now))
        return 0;
    return c->deadline - ((long long)now.tv_sec*1000 + now.tv_nsec/1000000);
}

/* Read up to `size` bytes or to the end of file. -1 when the time is over or the
 * supervisor has ended. */
static ssize_t read_answer(const struct login_check *c, void *buffer, size_t size)
{
    size_t used = 0;
    while (used < size) {
        struct pollfd fds[] = {{c->answer, POLLIN, 0}, {c->parent, POLLIN, 0}};
        long long ms = left(c);
        int ready = ms > 0 ? poll(fds, 2, (int)ms) : 0;
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0 || fds[1].revents)
            return -1;
        ssize_t n = read(c->answer, (char *)buffer+used, size-used);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (!n)
            break;
        used += (size_t)n;
    }
    return (ssize_t)used;
}

static int give_up(struct login_check *c)
{
    (void)close(c->answer);
    (void)kill(c->pid, SIGKILL);
    while (waitpid(c->pid, NULL, 0) < 0 && errno == EINTR)
        continue;
    return -1;
}

/* If the caller died before prctl, the program answers nobody and ends. */
static void run(const char *program, int request, int answer)
{
    char *args[] = {(char *)program, NULL}, *env[] = {NULL};
    if (prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0))
        _exit(127);
    int in = dup2(request, 0);
    if (in < 0)
        _exit(127);
    int out = dup2(answer, 1);
    if (out >= 0) {
        if (!close_range(3, UINT32_MAX, 0))
            execve(program, args, env);
        (void)close(out);
    }
    (void)close(in);
    _exit(127);
}

int login_check(struct login_check *c, const char *program, int timeout_ms, int parent,
                const char *name, char *password, size_t size, struct identity *id)
{
    int request[2], answer[2];
    size_t n = strlen(name)+1, p = strlen(password)+1;
    struct timespec now;
    if (pipe2(request, O_CLOEXEC)) {
        gfx_wipe(password, size);
        return -1;
    }
    /* An empty pipe always holds this much, so nothing waits for a reader, and the
     * password is gone from this process before the program starts. */
    int sent = write(request[1], name, n) == (ssize_t)n &&
               write(request[1], password, p) == (ssize_t)p;
    gfx_wipe(password, size);
    if (close(request[1]) || !sent || clock_gettime(CLOCK_MONOTONIC, &now) ||
        pipe2(answer, O_CLOEXEC)) {
        (void)close(request[0]);
        return -1;
    }
    c->pid = fork();
    if (!c->pid)
        run(program, request[0], answer[1]);
    (void)close(request[0]);
    (void)close(answer[1]);
    c->answer = answer[0];
    c->parent = parent;
    c->deadline = (long long)now.tv_sec*1000 + now.tv_nsec/1000000 + timeout_ms;
    if (c->pid < 0) {
        (void)close(c->answer);
        return -1;
    }
    return read_answer(c, id, sizeof *id) == sizeof *id ? 0 : give_up(c);
}

int login_check_end(struct login_check *c, int expected)
{
    char extra;
    int status;
    pid_t got;
    if (read_answer(c, &extra, 1))
        return give_up(c);
    /* The end of the answer is not the end of the program. */
    while (!(got = waitpid(c->pid, &status, WNOHANG)) || (got < 0 && errno == EINTR)) {
        if (left(c) <= 0)
            return give_up(c);
        (void)poll(NULL, 0, 10);
    }
    (void)close(c->answer);
    return got == c->pid && WIFEXITED(status) && WEXITSTATUS(status) == expected ? 0 : -1;
}
