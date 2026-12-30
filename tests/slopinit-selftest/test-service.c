/*
 * Test-only service process for the slopinit and console-login QEMU suites
 * (console-probe.c handles tty-detach, tty-same and tty-current for the login suite).
 * Modes are selected by argv[1]: hello, oneshot, flaky, sleeper, stubborn, orphan,
 * chatter, flood, outage, hang, follow, user (report the identity PID 1 gave the process),
 * notify-ok, notify-slow, notify-none, notify-spoof, fail-after, and the tty-* modes.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "console-probe.h"

static void say(const char *text)
{
    (void)write(1, text, strlen(text));
}

static void append(char *line, size_t cap, size_t *used, const char *text)
{
    size_t length = strlen(text);

    if (*used + length >= cap)
        return;
    memcpy(line + *used, text, length);
    *used += length;
    line[*used] = '\0';
}

static void append_uint(char *line, size_t cap, size_t *used, unsigned int value)
{
    char number[16];
    int n = snprintf(number, sizeof number, "%u", value);

    if (n > 0)
        append(line, cap, used, number);
}

static void append_variable(char *line, size_t cap, size_t *used,
                            const char *name)
{
    const char *value = getenv(name);

    append(line, cap, used, " ");
    append(line, cap, used, name);
    append(line, cap, used, "=");
    append(line, cap, used, value != NULL ? value : "unset");
}

/* Report the identity PID 1 gave this service and whether root is still reachable. */
static void report_identity(void)
{
    char line[1024];
    size_t used = 0;
    gid_t groups[32];
    int count;
    int i;
    int fd;

    line[0] = '\0';
    append(line, sizeof line, &used, "user: uid=");
    append_uint(line, sizeof line, &used, (unsigned int)getuid());
    append(line, sizeof line, &used, " euid=");
    append_uint(line, sizeof line, &used, (unsigned int)geteuid());
    append(line, sizeof line, &used, " gid=");
    append_uint(line, sizeof line, &used, (unsigned int)getgid());
    append(line, sizeof line, &used, " egid=");
    append_uint(line, sizeof line, &used, (unsigned int)getegid());
    append(line, sizeof line, &used, " groups=");
    count = getgroups((int)(sizeof groups / sizeof groups[0]), groups);
    if (count < 0)
        count = 0;
    for (i = 0; i < count; i++) {
        if (i != 0)
            append(line, sizeof line, &used, ",");
        append_uint(line, sizeof line, &used, (unsigned int)groups[i]);
    }
    append_variable(line, sizeof line, &used, "HOME");
    append_variable(line, sizeof line, &used, "USER");
    append_variable(line, sizeof line, &used, "LOGNAME");
    append_variable(line, sizeof line, &used, "SHELL");

    fd = open("/etc/slop/root-only", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)close(fd);
        append(line, sizeof line, &used, " rootfile=read");
    } else {
        append(line, sizeof line, &used, " rootfile=denied");
    }
    errno = 0;
    fd = open("/run/slopinit-unprivileged-probe", O_WRONLY | O_CREAT | O_EXCL |
                                                   O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) {
        (void)close(fd);
        (void)unlink("/run/slopinit-unprivileged-probe");
        append(line, sizeof line, &used, " run=create-allowed");
    } else if (errno == EACCES) {
        append(line, sizeof line, &used, " run=create-denied");
    } else {
        append(line, sizeof line, &used, " run=unexpected-error");
    }
    if (setuid(0) == 0)
        append(line, sizeof line, &used, " root=regained");
    else
        append(line, sizeof line, &used, " root=denied");
    if (setgid(0) == 0)
        append(line, sizeof line, &used, " group=regained");
    else
        append(line, sizeof line, &used, " group=denied");
    append(line, sizeof line, &used, "\n");
    (void)write(1, line, used);
}

static void sleep_seconds(unsigned int seconds)
{
    struct timespec req;

    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;
    while (nanosleep(&req, &req) != 0)
        ;
}

static void sleep_milliseconds(unsigned int milliseconds)
{
    struct timespec req;

    req.tv_sec = (time_t)(milliseconds / 1000U);
    req.tv_nsec = (long)(milliseconds % 1000U) * 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

static unsigned int parse_seconds(const char *text)
{
    unsigned int value = 0;

    while (*text >= '0' && *text <= '9') {
        value = value * 10U + (unsigned int)(*text - '0');
        text++;
    }
    return value;
}

static int send_ready(const char *path, int spoof, unsigned int delay)
{
    struct sockaddr_un addr;
    socklen_t len;
    int fd;

    if (path == NULL || path[0] == '\0')
        return -1;
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        (void)close(fd);
        return -1;
    }
    (void)strcpy(addr.sun_path, path);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0) {
        (void)close(fd);
        return -1;
    }
    /* The supervisor may reject a foreign peer immediately after connect,
     * before it writes. Make that ordering reproducible, suppress SIGPIPE and
     * distinguish a proven connection rejected early from a failed connect. */
    if (spoof)
        sleep_milliseconds(100);
    if (delay) {
        if (send(fd, "REA", 3, MSG_NOSIGNAL) != 3) {
            (void)close(fd);
            return -1;
        }
        sleep_milliseconds(delay);
    }
    /* The readiness message as it was when this was written, on purpose not from slopinit.h:
     * never change it, every later slopinit must accept it (D-266). */
    if (send(fd, delay ? "DY=1\n" : "READY=1\n", delay ? 5 : 8, MSG_NOSIGNAL)
        != (delay ? 5 : 8)) {
        int rejected = spoof && (errno == EPIPE || errno == ECONNRESET);
        (void)close(fd);
        return rejected ? 1 : -1;
    }
    (void)close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";

    if (strcmp(mode, "tty-getty") == 0)
        return console_getty();
    if (strcmp(mode, "tty-detach") == 0 || strcmp(mode, "tty-same") == 0 ||
        strcmp(mode, "tty-current") == 0) {
        if (argc != 4) {
            say("test-service: tty mode needs TRIGGER RESULT\n");
            return 2;
        }
        return slopinit_console_probe(mode, argv[2], argv[3]);
    }
    if (strcmp(mode, "user") == 0) {
        report_identity();
        return 0;
    }
    if (strcmp(mode, "hello") == 0) {
        say("hello: service output\n");
        return 0;
    }
    if (strcmp(mode, "oneshot") == 0) {
        say("oneshot: done\n");
        return 0;
    }
    if (strcmp(mode, "chatter") == 0) {
        char line[1024];
        int i;

        memset(line, 'C', sizeof line - 1);
        line[sizeof line - 2] = '\n';
        line[sizeof line - 1] = '\0';
        memcpy(line, "chatter: ", 9);
        for (i = 0; i < 80; i++)
            (void)write(1, line, sizeof line - 1);
        say("chatter: done\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "flood") == 0) {
        char line[1024];
        int i;

        memset(line, 'F', sizeof line - 1);
        line[sizeof line - 2] = '\n';
        line[sizeof line - 1] = '\0';
        memcpy(line, "flood: ", 7);
        for (i = 0; i < 80; i++)
            (void)write(1, line, sizeof line - 1);
        return 0;
    }
    if (strcmp(mode, "outage") == 0) {
        char line[1024];
        int i;

        say("outage: queued during sloplogd outage\n");
        memset(line, 'O', sizeof line - 1);
        line[sizeof line - 2] = '\n';
        line[sizeof line - 1] = '\0';
        memcpy(line, "outage: ", 8);
        for (i = 0; i < 80; i++)
            (void)write(1, line, sizeof line - 1);
        return 0;
    }
    if (strcmp(mode, "flaky") == 0) {
        say("flaky: attempt\n");
        _exit(1);
    }
    if (strcmp(mode, "hang") == 0) {
        say("hang: started\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "sleeper") == 0) {
        say("sleeper: up\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "follow") == 0) {
        say("follow: ready\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "stubborn") == 0) {
        sigset_t set;

        (void)sigemptyset(&set);
        (void)sigaddset(&set, SIGTERM);
        (void)sigprocmask(SIG_BLOCK, &set, NULL);
        say("stubborn: up\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "orphan") == 0) {
        pid_t pid = fork();

        if (pid == 0) {
            sleep_seconds(1);
            _exit(0);
        }
        say("orphan: parent exiting\n");
        return 0;
    }
    if (strcmp(mode, "notify-ok") == 0) {
        say("notify-ok: starting\n");
        if (send_ready(getenv("NOTIFY_SOCKET"), 0, 100) == 0)
            say("notify-ok: ready sent\n");
        else
            say("notify-ok: ready failed\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "notify-slow") == 0) {
        say("notify-slow: starting\n");
        sleep_milliseconds(2000);
        if (send_ready(getenv("NOTIFY_SOCKET"), 0, 0) == 0)
            say("notify-slow: ready sent\n");
        else
            say("notify-slow: ready failed\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "notify-late") == 0) {
        sleep_milliseconds(500);
        (void)send_ready(getenv("NOTIFY_SOCKET"), 0, 800);
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "notify-none") == 0) {
        say("notify-none: waiting\n");
        for (;;)
            sleep_seconds(3600);
    }
    if (strcmp(mode, "notify-spoof") == 0) {
        const char *path = argc > 2 ? argv[2] : NULL;

        int result;

        sleep_milliseconds(500);
        result = send_ready(path, 1, 0);
        if (result >= 0)
            say("notify-spoof: connected\n");
        if (result == 0)
            say("notify-spoof: sent\n");
        else if (result == 1)
            say("notify-spoof: rejected before write\n");
        else
            say("notify-spoof: failed\n");
        return result < 0 ? 1 : 0;
    }
    if (strcmp(mode, "fail-after") == 0) {
        unsigned int seconds = argc > 2 ? parse_seconds(argv[2]) : 1;

        say("fail-after: running\n");
        sleep_seconds(seconds);
        say("fail-after: failing\n");
        return 1;
    }
    say("test-service: unknown mode\n");
    return 2;
}
