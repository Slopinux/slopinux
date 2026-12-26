/*
 * Requests of slopinit's control protocol (slopinit/include/slopinit.h), as they were sent on the day
 * they were added here, and what sends them to PID 1. Every later slopinit must accept them with the
 * same effect (D-266). control-test.c has the kept message of the readiness protocol, and
 * the repository of slopctl the answers that slopctl must understand.
 *
 * ONLY ADD to this list. Never change or remove a message, also if slopinit does not understand it
 * any more: then slopinit is wrong, because the programs of one system can have different ages.
 */
#include "control-messages.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* Sent to slopinit in this order. The answer begins with `begins`, contains `contains`
 * and ends with `ends`. After it, STATUS of now-unit, which is stopped and disabled at the
 * start, contains `then`; with other_pid it also runs in another process than before. */
struct kept_request {
    const char *request;
    const char *begins;
    const char *contains;
    const char *ends;
    const char *then;
    int other_pid;
};

static const struct kept_request kept_requests[] = {
    { "LIST\n", "OK\n",
      "\nnow-unit\tstopped\tdisabled\t0\t"
      "Disabled service for the slopctl enable --now test\n", "\nEND\n",
      "\nstate=stopped\nenabled=no\n", 0 },
    { "STATUS now-unit\n", "OK\nname=now-unit\nstate=stopped\nenabled=no\npid=0\nexit=",
      "\ndescription=Disabled service for the slopctl enable --now test\n", "\nEND\n",
      "\nstate=stopped\nenabled=no\n", 0 },
    { "START now-unit\n", "OK\n", "", "OK\n", "\nstate=running\nenabled=no\n", 1 },
    { "RESTART now-unit\n", "OK\n", "", "OK\n", "\nstate=running\nenabled=no\n", 1 },
    { "STOP now-unit\n", "OK\n", "", "OK\n", "\nstate=stopped\nenabled=no\n", 0 },
    { "ENABLE now-unit\n", "OK\n", "", "OK\n", "\nstate=stopped\nenabled=yes\n", 0 },
    { "DISABLE now-unit\n", "OK\n", "", "OK\n", "\nstate=stopped\nenabled=no\n", 0 },
    { "ENABLE now-unit NOW\n", "OK\n", "", "OK\n", "\nstate=running\nenabled=yes\n", 1 },
    { "RELOAD now-unit\n", "OK\nnow-unit\tunchanged\nEND\n", "", "END\n",
      "\nstate=running\nenabled=yes\n", 0 },
    { "DISABLE now-unit\n", "OK\n", "", "OK\n", "\nstate=running\nenabled=no\n", 0 },
    { "RELOAD\n", "OK\n", "\nnow-unit\tstopped\n", "\nEND\n",
      "\nstate=stopped\nenabled=no\n", 0 },
    { "START no-such-unit\n", "ERR ", "", "\n", "\nstate=stopped\nenabled=no\n", 0 },
};

int control_request(const char *request, char *answer, unsigned long cap)
{
    struct sockaddr_un addr;
    size_t length = strlen(request);
    size_t used = 0;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    answer[0] = '\0';
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    (void)strcpy(addr.sun_path, "/run/slop/control.sock");
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        send(fd, request, length, MSG_NOSIGNAL) != (ssize_t)length) {
        (void)close(fd);
        return -1;
    }
    while (used + 1 < cap) {
        ssize_t n = read(fd, answer + used, cap - used - 1);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    answer[used] = '\0';
    (void)close(fd);
    return 0;
}

static int process_of(const char *status)
{
    const char *p = strstr(status, "\npid=");
    int pid = 0;

    if (p == NULL)
        return -1;
    for (p += 5; *p >= '0' && *p <= '9'; p++)
        pid = pid * 10 + (*p - '0');
    return pid;
}

void test_kept_requests(void (*check)(int ok, const char *what))
{
    char what[128];
    char answer[8192];
    char status[1024];
    int pid = 0;

    for (size_t i = 0; i < sizeof kept_requests / sizeof kept_requests[0]; i++) {
        const struct kept_request *kept = &kept_requests[i];
        int sent = control_request(kept->request, answer, sizeof answer);
        size_t length = strlen(answer);
        size_t end = strlen(kept->ends);
        int now;

        (void)snprintf(what, sizeof what, "slopinit answers the kept request %.*s",
                       (int)strlen(kept->request) - 1, kept->request);
        check(sent == 0 && strncmp(answer, kept->begins, strlen(kept->begins)) == 0 &&
                  strstr(answer, kept->contains) != NULL && length >= end &&
                  strcmp(answer + length - end, kept->ends) == 0,
              what);
        sent = control_request("STATUS now-unit\n", status, sizeof status);
        now = process_of(status);
        (void)snprintf(what, sizeof what, "the kept request %.*s has its effect",
                       (int)strlen(kept->request) - 1, kept->request);
        check(sent == 0 && strstr(status, kept->then) != NULL &&
                  (!kept->other_pid || (now > 0 && now != pid)),
              what);
        pid = now;
    }
}
