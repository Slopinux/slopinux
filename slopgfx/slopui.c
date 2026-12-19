/* The process inherits one scoped channel, never a path or bearer token. */
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>

#include "ui.h"

#define BUTTON "counter/main/increment"
#define VALUE "counter/main/value"

static int number(const char *s, uint32_t *out)
{
    uint32_t n = 0;
    if (!*s)
        return -1;
    while (*s) {
        unsigned digit = (unsigned char)*s++ - '0';
        if (digit > 9 || n > (UINT32_MAX-digit)/10)
            return -1;
        n = n*10 + digit;
    }
    *out = n;
    return 0;
}

static int exchange(unsigned op, uint32_t arg, unsigned timeout, struct message *reply)
{
    int64_t start = milliseconds();
    uint32_t id;
    if (start < 0 || getrandom(&id, sizeof id, 0) != sizeof id || !id ||
        channel_send(UI_FD, (struct message){op,id,arg,timeout}))
        return UI_DENIED;
    struct pollfd fd = {UI_FD, POLLIN, 0};
    /* An interrupted caller may have left its reply on this shared channel.
     * Ignore it without extending the deadline or resending an action. */
    for (;;) {
        int64_t now = milliseconds();
        if (now < start || now-start >= timeout+500 ||
            poll(&fd, 1, (int)(timeout+500-(now-start))) != 1 || !(fd.revents & POLLIN) ||
            channel_read(UI_FD, reply, MSG_DONTWAIT) ||
            reply->op < UI_DONE || reply->op > UI_READ_ONLY)
            return op == UI_PRESS ? UI_UNKNOWN : UI_DENIED;
        if (reply->serial == id)
            return reply->op == UI_READ_ONLY && op == UI_INSPECT ? UI_DONE : (int)reply->op;
    }
}

static int usage(void)
{
    (void)fputs("usage: slopui inspect\n"
                "       slopui press " BUTTON " [--generation N] [--timeout-ms N]\n"
                "       slopui wait " BUTTON " --enabled|--disabled [--timeout-ms N]\n"
                "       slopui wait " VALUE " --equals N [--timeout-ms N]\n", stderr);
    return 2;
}

int slopui_main(int argc, char **argv)
{
    uint32_t arg = 0, timeout = 2000;
    unsigned op;
    if (argc >= 4 && !strcmp(argv[argc-2], "--timeout-ms")) {
        if (number(argv[argc-1], &timeout) || !timeout || timeout > 10000)
            return usage();
        argc -= 2;
    }
    if (argc == 2 && !strcmp(argv[1], "inspect")) {
        op = UI_INSPECT;
    } else if ((argc == 3 || argc == 5) && !strcmp(argv[1], "press") &&
               !strcmp(argv[2], BUTTON)) {
        op = UI_PRESS;
        if (argc == 5 && (strcmp(argv[3], "--generation") || number(argv[4], &arg) || !arg))
            return usage();
    } else if (argc == 4 && !strcmp(argv[1], "wait") && !strcmp(argv[2], BUTTON) &&
               (!strcmp(argv[3], "--enabled") || !strcmp(argv[3], "--disabled"))) {
        op = !strcmp(argv[3], "--enabled") ? UI_ENABLED : UI_PAUSED;
    } else if (argc == 5 && !strcmp(argv[1], "wait") && !strcmp(argv[2], VALUE) &&
               !strcmp(argv[3], "--equals")) {
        op = UI_EQUALS;
        if (number(argv[4], &arg) || arg > COUNTER_VALUE)
            return usage();
    } else {
        return usage();
    }

    struct message m;
    int status = UI_DONE;
    if (op == UI_PRESS && !arg) {
        int64_t start = milliseconds();
        status = exchange(UI_INSPECT, 0, timeout, &m);
        int64_t now = milliseconds();
        if (status == UI_DONE && (start < 0 || now < start || now-start >= timeout))
            status = UI_TIMEOUT;
        if (status == UI_DONE) {
            arg = m.x;
            timeout -= (unsigned)(now-start);
        }
    }
    if (status == UI_DONE)
        status = exchange(op, arg, timeout, &m);
    if (status != UI_DONE) {
        const char *why = status == UI_DISABLED ? "disabled" :
                          status == UI_STALE ? "stale" :
                          status == UI_TIMEOUT ? "timeout" :
                          status == UI_UNKNOWN ? "outcome unknown" : "denied";
        (void)fprintf(stderr, "slopui: %s\n", why);
        return 1;
    }
    if (op == UI_INSPECT &&
        printf(BUTTON " role=button enabled=%u generation=%u label=\"%s\" actions=%s\n"
               VALUE " role=value value=%u\n", !(m.y & COUNTER_PAUSED),
               m.x, counter_label(m.y), m.op == UI_READ_ONLY ? "none" : "press",
               m.y & COUNTER_VALUE) < 0)
        return 1;
    if (op != UI_INSPECT && printf("slopui: done value=%u generation=%u\n",
                                   m.y & COUNTER_VALUE, m.x) < 0)
        return 1;
    return fflush(stdout) != 0;
}
