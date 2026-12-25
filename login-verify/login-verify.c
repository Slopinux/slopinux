/*
 * login-verify: check one password for a graphical login (D-239). A front end that
 * runs as root starts it with the request on a pipe (login_read_request). It opens no
 * session and changes no account.
 *
 * Standard output gets the user and group ID as two 32-bit numbers, both zero for a
 * refusal. Exit status: 0 accepted; 1 refused, after the journal entry and the
 * two-second delay; 2 nothing was checked and nothing answered.
 *
 * It is not setuid. Without root it checks nothing, so it gives an ordinary user no
 * way to try passwords.
 */
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "login-request.h"
#include "slopcrypto.h"

int main(int argc, char **argv)
{
    char request[LOGIN_REQUEST_SIZE];
    size_t password;
    struct passwd account;
    uint32_t answer[2] = { 0, 0 };
    int allowed;
    int written;

    (void)argv;
    if (argc != 1 || getuid() != 0 || geteuid() != 0) {
        (void)fputs("login-verify: only a login program running as root can use this\n",
                    stderr);
        return 2;
    }
    if (login_read_request(0, request, &password) != 0) {
        (void)fputs("login-verify: malformed request\n", stderr);
        return 2;
    }
    /* Only console login can enforce a mandatory password change, hence NULL. */
    allowed = login_verify(request, request + password, &account, NULL);
    slop_wipe(request, sizeof request);
    if (allowed && (account.pw_uid == 0 || account.pw_uid == 65534 ||
                    account.pw_gid == 0 ||
                    strcmp(account.pw_shell, "/bin/slopsh") != 0)) {
        (void)auth_journal_failure(account.pw_name, "desktop account not permitted");
        allowed = 0;
    }
    if (allowed) {
        answer[0] = account.pw_uid;
        answer[1] = account.pw_gid;
    }
    written = write(1, answer, sizeof answer) == (ssize_t)sizeof answer;
    if (!allowed) {
        login_failure_delay();
        return 1;
    }
    return written ? 0 : 2;
}
