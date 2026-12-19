#ifndef SLOPUSER_LOGIN_POLICY_H
#define SLOPUSER_LOGIN_POLICY_H

#include <pwd.h>
#include "auth.h"

/* Single-threaded login front ends only. Password must be a NUL-terminated
 * AUTH_PASSWORD_MAX+1 byte buffer. Consumes and wipes the full buffer before
 * recording failures. On success account borrows the passwd
 * lookup storage; copy it before the next lookup. Returns 1 or 0. */
int login_verify(const char *user, char password[static AUTH_PASSWORD_MAX+1],
                 struct passwd *account);
/* After reporting a generic rejection, before accepting another attempt. */
void login_failure_delay(void);

#endif
