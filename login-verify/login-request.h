#ifndef SLOPUSER_LOGIN_REQUEST_H
#define SLOPUSER_LOGIN_REQUEST_H

#include "slopauth.h"

/* The longest name and password with their terminators, and one byte more. */
#define LOGIN_REQUEST_SIZE (AUTH_NAME_MAX + 1 + AUTH_PASSWORD_MAX + 1 + 1)
/* Read "NAME\0PASSWORD\0" up to end of file into `request`, whose start is then the name.
 * *password is where the password starts in it, with AUTH_PASSWORD_MAX+1 bytes of room
 * as login_verify needs.
 * Returns 0, or -1 for anything else, with all of `request` wiped. */
int login_read_request(int fd, char request[static LOGIN_REQUEST_SIZE], size_t *password);

#endif
