#ifndef SLOPUSER_ATTEMPTS_H
#define SLOPUSER_ATTEMPTS_H

#include <time.h>

/*
 * Per-account policy for non-root passwd reauthentication
 * (issue #118, D-194).
 *
 * State is the root-owned, mode-0600 file /etc/.slopuser.attempts: a versioned
 * header followed by sorted "NAME FAILURES LAST_UNIX_TIME" lines. A separate
 * root-owned lock file /etc/.slopuser.attempts.lock serializes short state
 * updates with flock(2) and holds one byte-range record lock per account while
 * that account's verification is pending (so two concurrent verifications of
 * one account cannot both read the old failure count). PBKDF2 never runs while
 * the state lock is held.
 */

#define AUTH_ATTEMPTS_HEADER "slopuser-attempts 1\n"
#define AUTH_ATTEMPTS_FILE_MAX (64UL * 1024UL)
#define AUTH_ATTEMPTS_FAILURES_BEFORE_COOLDOWN 5UL
#define AUTH_ATTEMPTS_FAILURE_CAP 999UL
#define AUTH_ATTEMPTS_RESET_SECONDS 900UL
#define AUTH_ATTEMPTS_COOLDOWN_MAX 300UL

/* An in-progress allowed verification; holds the account's pending lock. */
struct auth_attempt {
    int lock_fd;
};

/* Cooldown in seconds after `failures` failed verifications: 0 below 5, then
 * 30, 60, 120, 240 and 300 s (capped at 300 s). */
unsigned long auth_attempt_cooldown(unsigned long failures);

/*
 * Begin a verification for `name`: take the per-account pending lock, then
 * durably charge an allowed attempt before releasing the state lock.
 * Returns 1 when the account is in an active cooldown (the caller must not
 * run PBKDF2 and must not count the attempt), 0 when verification may proceed
 * (the pending lock stays held in `attempt` until finish or abort), or -1 on
 * an unsafe/malformed state or lock failure (errno set; nothing is held).
 */
int auth_attempt_begin(const char *root, const char *name, int allow_nonroot_owner,
                       time_t now, struct auth_attempt *attempt);
/* Like begin, but reads the wall clock after acquiring the pending lock (the
 * production callers use this so a wait never makes the time check stale). */
int auth_attempt_begin_now(const char *root, const char *name,
                           int allow_nonroot_owner,
                           struct auth_attempt *attempt);

/*
 * Finish an allowed attempt: retain the charge when `success` is 0, reset the
 * account when `success` is nonzero, persist the state, and release the
 * pending lock. Returns 0, or -1 (errno set; the lock is still released).
 */
int auth_attempt_finish(const char *root, const char *name, int allow_nonroot_owner,
                        time_t now, int success, struct auth_attempt *attempt);
/* Like finish, but reads the wall clock after acquiring the state lock. */
int auth_attempt_finish_now(const char *root, const char *name,
                            int allow_nonroot_owner, int success,
                            struct auth_attempt *attempt);

/* Release the pending lock of an attempt that will not call finish. */
void auth_attempt_abort(struct auth_attempt *attempt);

/* Check the lock and state before changing shadow, preserving all charges. */
int auth_attempt_validate(const char *root, const char *name, int allow_nonroot_owner);

/*
 * Clear the account's failure state after a successful password change. Takes
 * the account pending lock, validates the state, and writes it only if the
 * account had a record. Returns 0, or -1 on an unsafe/malformed state or
 * write failure.
 */
int auth_attempt_reset(const char *root, const char *name, int allow_nonroot_owner);

#endif
