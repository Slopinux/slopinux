#ifndef SLOPINIT_CONTROL_MESSAGES_H
#define SLOPINIT_CONTROL_MESSAGES_H

/*
 * Messages of slopinit's control protocol (slopinit/include/slopinit.h), as they were sent
 * on the day they were added here. Every later slopinit must accept the requests with the
 * same effect, and every later slopctl must understand the answers (D-266). The kept
 * message of the readiness protocol is in test-service.c.
 *
 * ONLY ADD to these lists. Never change or remove a message, also if a program does not
 * understand it any more: then the program is wrong, because the programs of one system
 * can have different ages.
 */

#include <stddef.h>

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

/* These end the system, so the boots with mode "nolog" and "reboot" send them last. */
#define KEPT_POWEROFF "POWEROFF\n"
#define KEPT_REBOOT "REBOOT\n"

/* What slopctl gets, for the command `arguments`, and its exit status and output. */
struct kept_answer {
    const char *arguments[4];
    const char *answer;
    int status;
    const char *output;
};

static const struct kept_answer kept_answers[] = {
    { { "list", NULL }, "OK\nlogger\trunning\tenabled\t71\tJournal daemon\n"
                        "spare\tstopped\tdisabled\t0\t\nEND\n", 0,
      "logger\trunning\tenabled\t71\tJournal daemon\nspare\tstopped\tdisabled\t0\t\n" },
    { { "status", "logger", NULL },
      "OK\nname=logger\nstate=running\nenabled=yes\npid=71\nexit=0\n"
      "description=Journal daemon\nEND\n", 0,
      "name=logger\nstate=running\nenabled=yes\npid=71\nexit=0\n"
      "description=Journal daemon\n" },
    { { "reload", NULL }, "OK\nlogger\tunchanged\nspare\tstarted\nEND\n", 0,
      "logger\tunchanged\nspare\tstarted\n" },
    { { "reload", NULL }, "OK\nEND\n", 0, "" },
    { { "start", "logger", NULL }, "OK\n", 0, "" },
    { { "enable", "--now", "logger", NULL }, "OK\n", 0, "" },
    { { "poweroff", NULL }, "OK\n", 0, "" },
    { { "reboot", NULL }, "OK\n", 0, "" },
    { { "stop", "no-such-unit", NULL }, "ERR unknown service\n", 1,
      "slopctl: unknown service\n" },
    /* What a later slopinit may add. */
    { { "status", "logger", NULL }, "OK\nname=logger\nstate=running\nnew=1\nEND\n", 0,
      "name=logger\nstate=running\nnew=1\n" },
};

#endif
