/*
 * Test-only service process for the slopinit QEMU suite. Modes are selected by argv[1]:
 * hello, oneshot, flaky, sleeper, stubborn, orphan, chatter, flood, hang and follow.
 */

#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void say(const char *text)
{
    (void)write(1, text, strlen(text));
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
