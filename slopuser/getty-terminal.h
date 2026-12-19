#ifndef SLOPUSER_GETTY_TERMINAL_H
#define SLOPUSER_GETTY_TERMINAL_H

#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>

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
    int discipline;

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
    /* TCOON handles TCOOFF, not the received STOP character. Turn IXON
     * off once to clear that stop and drop CRTSCTS before waiting for drain. */
    attributes.c_iflag &= ~IXON;
    if (tcsetattr(fd, TCSANOW, &attributes) != 0)
        return -1;
    /* TIOCSETD itself can wait for output. Only switch after resuming it. */
    if (ioctl(fd, TIOCGETD, &discipline) != 0)
        return -1;
    if (discipline != N_TTY) {
        discipline = N_TTY;
        if (ioctl(fd, TIOCSETD, &discipline) != 0)
            return -1;
    }
    attributes.c_iflag |= IXON;
    if (tcsetattr(fd, TCSAFLUSH, &attributes) != 0)
        return -1;
    return 0;
}

#endif
