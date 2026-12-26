#ifndef SLOPAUTH_AUTH_H
#define SLOPAUTH_AUTH_H

/* What only this library and its tests use of auth.c. */

#include "slopauth.h"

/* auth_valid_name() for the `length` bytes at `name`, which need no terminator. */
int auth_valid_name_bytes(const char *name, size_t length);

/* Hash a password with a fresh 16-byte salt and 600,000 iterations. Returns 0 or -1
 * with errno set (E2BIG when the output does not fit, plus getrandom/PBKDF2 errors);
 * on failure all `size` bytes of `out` are wiped. */
int auth_hash_password(const char *password, char *out, size_t size);

/* A negative UTC day means the clock failed. A required change still
 * permits passwd, but login must not start a shell. */
const char *auth_aging_at(const struct spwd *sp, long today, int *change);
const char *auth_aging(const struct spwd *sp, int *change);

int auth_check_privileges(uid_t uid, gid_t gid);

/* The system SPAM profile's executables (D-093): on every login session's PATH. */
#define AUTH_SYSTEM_BIN "/var/lib/spam/profiles/default/current/tree/bin"

#ifdef SLOPPASSWD_TEST
/* Test-only privilege-drop failure injection (1 setgroups, 2 setgid, 3 setuid). */
void auth_test_fail_drop(int stage);
#endif

#endif
