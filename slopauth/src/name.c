/*
 * The rule for an account name, the only one of the account programs (D-266). sloplibc's readers of
 * passwd, group and shadow have the same rule of their own (sloplibc/src/userdb.c).
 */
#include <string.h>

#include "auth.h"

int auth_valid_name_bytes(const char *name, size_t length)
{
    size_t i;

    if (length == 0 || length > AUTH_NAME_MAX)
        return 0;
    if (name[0] == '-' || name[0] == '.')
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

int auth_valid_name(const char *name)
{
    return name != NULL && auth_valid_name_bytes(name, strlen(name));
}
