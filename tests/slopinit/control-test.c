/*
 * slopinit-control-test: sends PID 1 the kept messages of its two protocols, without slopctl, in the
 * boot tests of slopinit (boot.sl and reboot.sl).
 *
 * usage: slopinit-control-test           the kept requests; the exit status is 0 if all is well
 *        slopinit-control-test ready     as a unit with type = notify: say that it is ready, and stay
 *        slopinit-control-test reboot    the kept REBOOT, and wait for the end
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "control-messages.h"

static int failures;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        (void)printf("slopinit-control-test: FAIL: %s\n", what);
    }
}

static void stay(void)
{
    struct timespec hour = { 3600, 0 };

    for (;;)
        (void)nanosleep(&hour, NULL);
}

static int send_ready(void)
{
    /* As it was when this was written, on purpose not from slopinit.h: never change it, every
     * later slopinit must accept it (D-266). */
    static const char ready[] = "READY=1\n";
    const char *path = getenv("NOTIFY_SOCKET");
    struct sockaddr_un addr;
    int sent = -1;
    int fd;

    if (path == NULL || strlen(path) >= sizeof addr.sun_path)
        return -1;
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0 &&
        send(fd, ready, sizeof ready - 1, MSG_NOSIGNAL) == (ssize_t)(sizeof ready - 1))
        sent = 0;
    (void)close(fd);
    return sent;
}

int main(int argc, char **argv)
{
    char answer[64];

    if (argc == 2 && strcmp(argv[1], "ready") == 0) {
        if (send_ready() != 0)
            return 1;
        stay();
    }
    if (argc == 2 && strcmp(argv[1], "reboot") == 0) {
        if (control_request(KEPT_REBOOT, answer, sizeof answer) != 0)
            return 1;
        stay();
    }
    if (argc != 1)
        return 2;
    test_kept_requests(check);
    (void)printf("slopinit-control-test: %d of %d checks failed\n", failures, checks);
    return failures != 0;
}
