/* The request of login-verify (D-238). */
#include <errno.h>
#include <string.h>
#include <unistd.h>

#include "login-policy.h"
#include "slopcrypto.h"

int login_read_request(int fd, char request[static LOGIN_REQUEST_SIZE], char **password)
{
    size_t used = 0;
    size_t name;

    /* One byte more than the longest request fits, so a longer one is noticed. */
    while (used < LOGIN_REQUEST_SIZE) {
        ssize_t got = read(fd, request + used, LOGIN_REQUEST_SIZE - used);

        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            goto refuse;
        if (got == 0)
            break;
        used += (size_t)got;
    }
    if (used == LOGIN_REQUEST_SIZE || used == 0 || request[used - 1] != '\0')
        goto refuse;
    /* Two strings, the second ending with the request. */
    name = strlen(request);
    if (name > AUTH_NAME_MAX || name + 1 == used ||
        strlen(request + name + 1) != used - name - 2 ||
        used - name - 2 > AUTH_PASSWORD_MAX)
        goto refuse;
    *password = request + name + 1;
    return 0;
refuse:
    slop_wipe(request, LOGIN_REQUEST_SIZE);
    return -1;
}
