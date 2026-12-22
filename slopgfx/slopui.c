/* The process inherits one scoped channel, never a path or bearer token. */
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>

#include "ui.h"
#include "widgets.h"
#include "fields.h"

#define VALUE "counter/main/value"
static const char *const field_ids[] = {"fields/main/first", "fields/main/second"};
static const char *const files_ids[] = {"files/main/path", "files/main/selection"};
static const char *const pad_ids[] = {"pad/main/line", "pad/main/number"};
static struct field_text desired, visible;

static int print_line(const uint16_t *s)
{
    for (; *s; s++) {
        if (*s >= 128 && putchar(0xc0 | (*s>>6)) < 0)
            return 1;
        if (putchar(*s < 128 ? *s : 0x80 | (*s & 63)) < 0)
            return 1;
    }
    return putchar('\n') < 0;
}

static unsigned lookup(const char *id)
{
    for (unsigned i = 0; i < COUNTER_ACTIONS; i++)
        if (!strcmp(id, counter_button(i, 0, CLIENT_W).id))
            return i;
    return COUNTER_ACTIONS;
}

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
        channel_write(UI_FD, (struct message){op,id,arg,timeout},
                      op == UI_SET_FIRST || op == UI_SET_LAST || op == UI_PAD_SET ||
                      op == UI_PATH || op == UI_SELECT ? &desired : NULL))
        return UI_DENIED;
    struct pollfd fd = {UI_FD, POLLIN, 0};
    /* An interrupted caller may have left its reply on this shared channel.
     * Ignore it without extending the deadline or resending an action. */
    for (;;) {
        int64_t now = milliseconds();
        if (now < start || now-start >= timeout+500 ||
            poll(&fd, 1, (int)(timeout+500-(now-start))) != 1 || !(fd.revents & POLLIN) ||
            channel_receive(UI_FD, reply, MSG_DONTWAIT, &visible) ||
            ((reply->op < UI_DONE || reply->op > UI_READ_ONLY) &&
             reply->op != UI_FIELDS && reply->op != UI_FIELDS_READ &&
             reply->op != UI_PAD && reply->op != UI_PAD_READ &&
             reply->op != UI_FILES && reply->op != UI_FILES_READ))
            return op >= UI_PRESS ? UI_UNKNOWN : UI_DENIED;
        if (reply->serial == id && op == UI_INSPECT &&
            (reply->op == UI_FIELDS || reply->op == UI_FIELDS_READ ||
             reply->op == UI_PAD || reply->op == UI_PAD_READ ||
             reply->op == UI_FILES || reply->op == UI_FILES_READ))
            return UI_DONE;
        if (reply->serial == id)
            return reply->op == UI_READ_ONLY && op == UI_INSPECT ? UI_DONE : (int)reply->op;
    }
}

static int usage(void)
{
    (void)fputs("usage: slopui inspect\n"
                "       slopui get ID [--timeout-ms N]\n"
                "       slopui set pad/main/line TEXT [--generation N] [--timeout-ms N]\n"
                "       slopui set fields/main/first|fields/main/second TEXT [--generation N] [--timeout-ms N]\n"
                "       slopui set files/main/path|files/main/selection TEXT [--generation N] [--timeout-ms N]\n"
                "       slopui press BUTTON [--generation N] [--timeout-ms N]\n"
                "       slopui wait counter/main/increment --enabled|--disabled [--timeout-ms N]\n"
                "       slopui wait " VALUE " --equals N [--timeout-ms N]\n", stderr);
    return 2;
}

int slopui_main(int argc, char **argv)
{
    uint32_t arg = 0, timeout = 2000;
    unsigned op, button = COUNTER_ACTIONS;
    int get = 0;
    if (argc >= 4 && !strcmp(argv[argc-2], "--timeout-ms")) {
        if (number(argv[argc-1], &timeout) || !timeout || timeout > 10000)
            return usage();
        argc -= 2;
    }
    unsigned row = 2;
    int files = 0, pad = 0;
    if (argc >= 3)
        for (unsigned i = 0; i < 2; i++) {
            if (!strcmp(argv[2], field_ids[i]))
                row = i;
            if (!strcmp(argv[2], pad_ids[i])) {
                row = i;
                pad = 1;
            }
            if (!strcmp(argv[2], files_ids[i])) {
                row = i;
                files = 1;
            }
        }
    if (argc == 2 && !strcmp(argv[1], "inspect")) {
        op = UI_INSPECT;
    } else if ((argc == 4 || argc == 6) && row < 2 && !strcmp(argv[1], "set")) {
        if ((pad && row) || field_decode(desired.line[row], argv[3]) ||
            (argc == 6 && (strcmp(argv[4], "--generation") || number(argv[5], &arg) || !arg)))
            return usage();
        op = pad ? UI_PAD_SET : (files ? UI_PATH : UI_SET_FIRST)+row;
    } else if (argc == 3 && !strcmp(argv[1], "get")) {
        button = lookup(argv[2]);
        if (row == 2 && button == COUNTER_ACTIONS && strcmp(argv[2], VALUE))
            return usage();
        get = 1;
        op = UI_INSPECT;
    } else if ((argc == 3 || argc == 5) &&
               (!strcmp(argv[1], "press") || !strcmp(argv[1], "click"))) {
        button = lookup(argv[2]);
        if (!strcmp(argv[2], "files/main/up"))
            op = UI_UP;
        else if (!strcmp(argv[2], "files/main/refresh"))
            op = UI_REFRESH;
        else if (button == COUNTER_ACTIONS)
            return usage();
        else
            op = UI_PRESS+button;
        if (argc == 5 && (strcmp(argv[3], "--generation") || number(argv[4], &arg) || !arg))
            return usage();
    } else if (argc == 4 && !strcmp(argv[1], "wait") && lookup(argv[2]) == INCREMENT &&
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
    if (op >= UI_PRESS && !arg) {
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
    int browser = status == UI_DONE && (m.op == UI_FILES || m.op == UI_FILES_READ);
    int note = status == UI_DONE && (m.op == UI_PAD || m.op == UI_PAD_READ);
    int text = browser || note || (status == UI_DONE && (m.op == UI_FIELDS || m.op == UI_FIELDS_READ));
    if (status == UI_DONE && get && (browser != files || note != pad || (row < 2) != text))
        status = UI_DENIED;
    if (status != UI_DONE) {
        const char *why = status == UI_DISABLED ? "disabled" :
                          status == UI_STALE ? "stale" :
                          status == UI_TIMEOUT ? "timeout" :
                          status == UI_UNKNOWN ? "outcome unknown" : "denied";
        (void)fprintf(stderr, "slopui: %s\n", why);
        return 1;
    }
    if (text) {
        if (get) {
            if (print_line(visible.line[row]))
                return 1;
        } else if (note) {
            if (printf("pad/main/line role=text generation=%u actions=%s\n"
                       "pad/main/number role=value generation=%u actions=none\n",
                       m.x, m.op == UI_PAD ? "set" : "none", m.x) < 0)
                return 1;
        } else {
            if (browser && printf("files/main/up role=button enabled=%u generation=%u actions=%s\n"
                                  "files/main/refresh role=button enabled=1 generation=%u actions=%s\n",
                                  !!visible.line[0][1], m.x, m.op == UI_FILES ? "press" : "none",
                                  m.x, m.op == UI_FILES ? "press" : "none") < 0)
                return 1;
            for (unsigned i = 0; i < 2; i++)
                if (printf("%s role=%s generation=%u actions=%s\n",
                           browser ? files_ids[i] : field_ids[i],
                           browser ? (i ? "selection" : "path") : "text", m.x,
                           m.op == UI_FIELDS || m.op == UI_FILES ? "set" : "none") < 0)
                    return 1;
        }
    } else if (get) {
        if (button == COUNTER_ACTIONS) {
            if (printf("%u\n", m.y & COUNTER_VALUE) < 0)
                return 1;
        } else if (puts(counter_button(button, m.y, CLIENT_W).label) < 0)
            return 1;
    } else if (op == UI_INSPECT) {
        for (unsigned i = 0; i < COUNTER_ACTIONS; i++) {
            struct ui_button b = counter_button(i, m.y, CLIENT_W);
            if (printf("%s role=button enabled=%u generation=%u label=\"%s\" actions=%s\n",
                       b.id, (unsigned)b.enabled, m.x, b.label,
                       m.op == UI_READ_ONLY ? "none" : "press") < 0)
                return 1;
        }
        if (printf(VALUE " role=value value=%u\n", m.y & COUNTER_VALUE) < 0)
            return 1;
    }
    if (op == UI_PAD_SET || op == UI_SET_FIRST || op == UI_SET_LAST || op == UI_PATH || op == UI_SELECT ||
        op == UI_UP || op == UI_REFRESH) {
        if (printf("slopui: done generation=%u\n", m.x) < 0)
            return 1;
    } else if (op != UI_INSPECT && printf("slopui: done value=%u generation=%u\n",
                                   m.y & COUNTER_VALUE, m.x) < 0)
        return 1;
    return fflush(stdout) != 0;
}
