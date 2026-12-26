#ifndef SLOPAUTH_ATTEMPTS_H
#define SLOPAUTH_ATTEMPTS_H

/* What only this library and its tests use of attempts.c. */

#include <time.h>

#include "slopauth.h"

#define AUTH_ATTEMPTS_HEADER "slopuser-attempts 1\n"
#define AUTH_ATTEMPTS_FILE_MAX (64UL * 1024UL)
#define AUTH_ATTEMPTS_FAILURES_BEFORE_COOLDOWN 5UL
#define AUTH_ATTEMPTS_FAILURE_CAP 999UL
#define AUTH_ATTEMPTS_RESET_SECONDS 900UL
#define AUTH_ATTEMPTS_COOLDOWN_MAX 300UL

/* Cooldown in seconds after `failures` failed verifications: 0 below 5, then
 * 30, 60, 120, 240 and 300 s (capped at 300 s). */
unsigned long auth_attempt_cooldown(unsigned long failures);

/* auth_attempt_begin_now() and auth_attempt_finish_now() with the time in `now`. */
int auth_attempt_begin(const char *root, const char *name, int allow_nonroot_owner,
                       time_t now, struct auth_attempt *attempt);
int auth_attempt_finish(const char *root, const char *name, int allow_nonroot_owner,
                        time_t now, int success, struct auth_attempt *attempt);

/* Release the pending lock of an attempt that will not call finish. */
void auth_attempt_abort(struct auth_attempt *attempt);

#endif
