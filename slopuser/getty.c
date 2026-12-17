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

#include "auth.h"

/*
 * Install a complete baseline terminal state before every prompt (issue #135).
 * A previous session can change any termios field, and its state survives logout,
 * vhangup and reopening the tty. Keep the configured line speed unless the kernel
 * reports B0 or BOTHER; those two are normalized to B9600. Restart output with
 * tcflow(TCOON) before TCSAFLUSH: TCSETSF waits for queued output, which a stopped
 * tty can never drain. TCSAFLUSH then discards stale input.
 */
static int reset_terminal(int fd)
{
    struct termios attributes;
    tcflag_t baud;

    if (tcgetattr(fd, &attributes) != 0)
        return -1;
    baud = attributes.c_cflag & CBAUD;
    if (baud == B0 || baud == BOTHER)
        baud = B9600;
    attributes.c_iflag = BRKINT | IGNPAR | ICRNL | IXON | IMAXBEL;
    attributes.c_oflag = OPOST | ONLCR;
    attributes.c_cflag = baud | CS8 | CREAD | HUPCL | CLOCAL;
    attributes.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN |
                         ECHOCTL | ECHOKE;
    attributes.c_line = 0;
    memset(attributes.c_cc, 0, sizeof attributes.c_cc);
    attributes.c_cc[VINTR] = 3;       /* ^C */
    attributes.c_cc[VQUIT] = 28;      /* ^\ */
    attributes.c_cc[VERASE] = 127;    /* DEL */
    attributes.c_cc[VKILL] = 21;      /* ^U */
    attributes.c_cc[VEOF] = 4;        /* ^D */
    attributes.c_cc[VSTART] = 17;     /* ^Q */
    attributes.c_cc[VSTOP] = 19;      /* ^S */
    attributes.c_cc[VSUSP] = 26;      /* ^Z */
    attributes.c_cc[VEOL] = 0;
    attributes.c_cc[VREPRINT] = 18;   /* ^R */
    attributes.c_cc[VDISCARD] = 15;   /* ^O */
    attributes.c_cc[VWERASE] = 23;    /* ^W */
    attributes.c_cc[VLNEXT] = 22;     /* ^V */
    attributes.c_cc[VMIN] = 1;
    attributes.c_cc[VTIME] = 0;
    if (tcflow(fd, TCOON) != 0)
        return -1;
    if (tcsetattr(fd, TCSAFLUSH, &attributes) != 0)
        return -1;
    return 0;
}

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
