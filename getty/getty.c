/*
 * getty: print the console login prompt and hand the user name to login (Stage 6
 * #5b). slopinit starts it from a `console = interactive` unit, so fds 0-2 are
 * already the console's controlling terminal. Exec replaces this process with
 * login; when the shell exits, slopinit restarts getty and the prompt returns.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "getty-terminal.h"
#include "slopauth.h"

static void usage(void)
{
    (void)fputs("usage: getty [TTY]\n", stderr);
}

int main(int argc, char **argv)
{
    const char *tty = argc > 1 ? argv[1] : NULL;
    char tty_buffer[64];

    if (argc > 2) {
        usage();
        return 2;
    }
    if (!isatty(0)) {
        (void)fprintf(stderr, "getty: stdin is not a terminal\n");
        return 1;
    }
    if (tty == NULL)
        tty = auth_tty_label(tty_buffer, sizeof tty_buffer);

    for (;;) {
        char name[AUTH_NAME_MAX + 1];
        char prompt[128];
        char *args[3];

        if (reset_terminal(0) != 0) {
            (void)fprintf(stderr, "getty: reset terminal: %s\n", strerror(errno));
            (void)sleep(1);
            continue;
        }
        if (snprintf(prompt, sizeof prompt, "\nSlopinux login (%s): ", tty) < 0 ||
            auth_read_line(0, prompt, name, sizeof name) != 0) {
            if (errno == E2BIG)
                (void)fputs("getty: user name too long\n", stderr);
            (void)sleep(1);
            continue;
        }
        if (name[0] == '\0')
            continue;
        args[0] = (char *)"/bin/login";
        args[1] = name;
        args[2] = NULL;
        execve("/bin/login", args, environ);
        (void)fprintf(stderr, "getty: exec /bin/login: %s\n", strerror(errno));
        (void)sleep(1);
        return 1;
    }
}
