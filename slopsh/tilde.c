#include "expansion.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Tilde expansion (XCU 2.6.1, D-037): `~` gives $HOME and `~NAME` the home
 * directory of user NAME from /etc/passwd. The prefix runs to the first '/' (or
 * ':' in an assignment); if any of it is quoted or expanded, nothing happens.
 * An unknown user or an unset HOME leaves the word as written.
 */

enum { PASSWD_MAX = 1 << 20 };         /* larger account files are not read */

/* The home directory field of NAME's line, copied into `home`; 0 if found. */
static int passwd_home(const char *name, size_t name_length, char *home, size_t size)
{
    int fd = open("/etc/passwd", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char *text = malloc(PASSWD_MAX + 1);
    size_t used = 0;
    while (text != NULL && used < PASSWD_MAX) {
        ssize_t count = read(fd, text + used, PASSWD_MAX - used);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        used += (size_t)count;
    }
    (void)close(fd);
    if (text == NULL)
        return -1;
    text[used] = '\0';

    int found = -1;
    for (char *line = text; found < 0 && *line != '\0';) {
        char *newline = strchr(line, '\n');
        if (newline != NULL)
            *newline = '\0';
        /* name:password:uid:gid:gecos:home:shell */
        char *field = line;
        if (strncmp(field, name, name_length) == 0 && field[name_length] == ':') {
            for (int skip = 0; skip < 5 && field != NULL; skip++) {
                field = strchr(field, ':');
                if (field != NULL)
                    field++;
            }
            char *home_end = field == NULL ? NULL : strchr(field, ':');
            size_t length = home_end == NULL ? 0 : (size_t)(home_end - field);
            if (length != 0 && length < size) {
                memcpy(home, field, length);
                home[length] = '\0';
                found = 0;
            }
        }
        if (newline == NULL)
            break;
        line = newline + 1;
    }
    free(text);
    return found;
}

static int login_char(char c)
{
    return sh_name_char(c) || c == '.' || c == '-';
}

int sh_xp_tilde(const char **cursor, struct expansion *expansion, unsigned flags)
{
    /* The login name, without removed backslash-newlines, which do not quote the
     * prefix (PR #34 review). */
    char name[256];
    size_t length = 0;
    const char *end = *cursor + 1;
    for (;;) {
        if (end[0] == '\\' && end[1] == '\n') {
            end += 2;
            continue;
        }
        if (*end == '\0' || *end == '/' || ((flags & XP_ASSIGNMENT) && *end == ':') ||
            ((flags & XP_BRACED) && *end == '}') || sh_word_end(*end))
            break;
        if (!login_char(*end) || length + 1 == sizeof name)
            return 0;                  /* quoted, expanded or not a user name */
        name[length++] = *end++;
    }
    name[length] = '\0';

    char buffer[4096];
    const char *home;
    if (length == 0) {
        home = sh_getvar(expansion->shell, "HOME");
        if (home == NULL)
            return 0;
    } else if (passwd_home(name, length, buffer, sizeof buffer) == 0) {
        home = buffer;
    } else {
        return 0;
    }
    expansion->other = 1;
    if (sh_xp_append(expansion, home, strlen(home), 0) < 0)
        return -1;
    *cursor = end;
    return 1;
}
