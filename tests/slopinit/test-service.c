/*
 * Test-only service process for the slopinit QEMU suite. Modes are selected by argv[1]:
 * hello, oneshot, flaky, sleeper, stubborn, orphan, chatter, flood, hang, follow and
 * user (report the identity PID 1 gave the process).
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";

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
    say("test-service: unknown mode\n");
    return 2;
}
