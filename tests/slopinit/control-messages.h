#ifndef SLOPINIT_CONTROL_MESSAGES_H
#define SLOPINIT_CONTROL_MESSAGES_H

/*
 * The kept requests of slopinit's control protocol, for the test programs of a booted Slopinux:
 * control-messages.c has the list.
 */

/* These end the system. */
#define KEPT_POWEROFF "POWEROFF\n"
#define KEPT_REBOOT "REBOOT\n"

/* Send exactly these bytes to PID 1, without slopctl, and read the whole answer, at most cap - 1
 * bytes. Returns 0 if they were sent. */
int control_request(const char *request, char *answer, unsigned long cap);

/* Send every kept request to PID 1. It calls check() twice for each: for the answer and for the effect
 * on the unit now-unit, which must be stopped and disabled. */
void test_kept_requests(void (*check)(int ok, const char *what));

#endif
