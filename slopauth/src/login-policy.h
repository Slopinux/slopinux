#ifndef SLOPUSER_LOGIN_POLICY_H
#define SLOPUSER_LOGIN_POLICY_H

#include <pwd.h>
#include "auth.h"

/* Single-threaded login front ends only. Password must be a NUL-terminated
 * AUTH_PASSWORD_MAX+1 byte buffer. Consumes and wipes the full buffer before
 * recording failures. On success account borrows the passwd
 * lookup storage; copy it before the next lookup. Returns 1 or 0.
 * Pass NULL to reject accounts requiring a password change. Otherwise
 * on success, *change_required == 1 permits only passwd, never a session;
 * *change_required == 0 permits a normal session. */
int login_verify(const char *user, char password[static AUTH_PASSWORD_MAX+1],
                 struct passwd *account, int *change_required);
/* The longest name and password with their terminators, and one byte more. */
#define LOGIN_REQUEST_SIZE (AUTH_NAME_MAX + 1 + AUTH_PASSWORD_MAX + 1 + 1)
/* Read "NAME\0PASSWORD\0" up to end of file into `request`, whose start is then the name.
 * *password is where the password starts in it, with AUTH_PASSWORD_MAX+1 bytes of room
 * as login_verify needs.
 * Returns 0, or -1 for anything else, with all of `request` wiped. */
int login_read_request(int fd, char request[static LOGIN_REQUEST_SIZE], size_t *password);
/* After reporting a generic rejection, before accepting another attempt. */
void login_failure_delay(void);

#endif
