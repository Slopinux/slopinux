/*
 * Test-only helper for the console login termios regression (issue #135).
 *
 * It changes the terminal's line discipline and exits without restoring anything,
 * simulating a session that leaves hostile termios state behind for the next getty.
 * `check-baseline` verifies the complete baseline that getty installs before its
 * prompt. Usage: login-tty-survivor [set] MODE... | check-baseline
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static int baseline_match(const struct termios *attributes)
{
    static const unsigned char expected_cc[NCCS] = {
        3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26, 0, 18, 15, 23, 22, 0, 0, 0
    };
    tcflag_t baud;
    size_t i;
    int ok = 1;

    if (attributes->c_iflag != (BRKINT | IGNPAR | ICRNL | IXON | IMAXBEL)) {
        (void)printf("login-tty-survivor: baseline: FAIL iflag=0x%x\n",
                     (unsigned int)attributes->c_iflag);
        ok = 0;
    }
    if (attributes->c_oflag != (OPOST | ONLCR)) {
        (void)printf("login-tty-survivor: baseline: FAIL oflag=0x%x\n",
                     (unsigned int)attributes->c_oflag);
        ok = 0;
    }
    if (attributes->c_lflag !=
        (ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN | ECHOCTL | ECHOKE)) {
        (void)printf("login-tty-survivor: baseline: FAIL lflag=0x%x\n",
                     (unsigned int)attributes->c_lflag);
        ok = 0;
    }
    if (attributes->c_line != 0) {
        (void)printf("login-tty-survivor: baseline: FAIL c_line=%u\n",
                     (unsigned int)attributes->c_line);
        ok = 0;
    }
    if ((attributes->c_cflag & ~(tcflag_t)CBAUD) !=
        (CS8 | CREAD | HUPCL | CLOCAL)) {
        (void)printf("login-tty-survivor: baseline: FAIL cflag=0x%x\n",
                     (unsigned int)attributes->c_cflag);
        ok = 0;
    }
    baud = attributes->c_cflag & CBAUD;
    if (baud == B0 || baud == BOTHER) {
        (void)printf("login-tty-survivor: baseline: FAIL baud=0x%x\n",
                     (unsigned int)baud);
        ok = 0;
    }
    for (i = 0; i < NCCS; i++) {
        if (attributes->c_cc[i] != expected_cc[i]) {
            (void)printf("login-tty-survivor: baseline: FAIL c_cc[%lu]=%u\n",
                         (unsigned long)i, (unsigned int)attributes->c_cc[i]);
            ok = 0;
        }
    }
    if (ok)
        (void)printf("login-tty-survivor: baseline: PASS\n");
    return ok;
}

static void install_baseline(struct termios *attributes)
{
    tcflag_t baud = attributes->c_cflag & CBAUD;

    if (baud == B0 || baud == BOTHER)
        baud = B9600;
    attributes->c_iflag = BRKINT | IGNPAR | ICRNL | IXON | IMAXBEL;
    attributes->c_oflag = OPOST | ONLCR;
    attributes->c_cflag = baud | CS8 | CREAD | HUPCL | CLOCAL;
    attributes->c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN |
                          ECHOCTL | ECHOKE;
    attributes->c_line = 0;
    memset(attributes->c_cc, 0, sizeof attributes->c_cc);
    attributes->c_cc[VINTR] = 3;
    attributes->c_cc[VQUIT] = 28;
    attributes->c_cc[VERASE] = 127;
    attributes->c_cc[VKILL] = 21;
    attributes->c_cc[VEOF] = 4;
    attributes->c_cc[VSTART] = 17;
    attributes->c_cc[VSTOP] = 19;
    attributes->c_cc[VSUSP] = 26;
    attributes->c_cc[VEOL] = 0;
    attributes->c_cc[VREPRINT] = 18;
    attributes->c_cc[VDISCARD] = 15;
    attributes->c_cc[VWERASE] = 23;
    attributes->c_cc[VLNEXT] = 22;
    attributes->c_cc[VMIN] = 1;
    attributes->c_cc[VTIME] = 0;
}

static int apply_mode(struct termios *attributes, const char *mode, int *flow_action)
{
    size_t i;

    if (strcmp(mode, "no-icrnl") == 0) {
        attributes->c_iflag &= ~(tcflag_t)ICRNL;
    } else if (strcmp(mode, "verase-a") == 0) {
        attributes->c_cc[VERASE] = 'a';
    } else if (strcmp(mode, "iuclc") == 0) {
        attributes->c_iflag |= (tcflag_t)IUCLC;
    } else if (strcmp(mode, "no-cread") == 0) {
        attributes->c_cflag &= ~(tcflag_t)CREAD;
    } else if (strcmp(mode, "tcooff") == 0) {
        *flow_action = TCOOFF;
    } else if (strcmp(mode, "tcoon") == 0) {
        *flow_action = TCOON;
    } else if (strcmp(mode, "all-bad") == 0) {
        attributes->c_iflag = IGNBRK | PARMRK | INPCK | ISTRIP | INLCR |
                              IGNCR | IUCLC | IXANY | IXOFF;
        attributes->c_oflag = OLCUC | OCRNL | ONOCR | ONLRET | OFILL | OFDEL;
        attributes->c_lflag = XCASE | ECHONL | NOFLSH | TOSTOP | ECHOPRT |
                              FLUSHO | PENDIN;
        attributes->c_cflag = (attributes->c_cflag & CBAUD) | CS7 | CSTOPB |
                              PARENB | PARODD | CRTSCTS;
        for (i = 0; i < NCCS; i++)
            attributes->c_cc[i] = (unsigned char)('a' + i);
        attributes->c_cc[VMIN] = 0;
        attributes->c_cc[VTIME] = 1;
    } else if (strcmp(mode, "defaults") == 0) {
        install_baseline(attributes);
    } else {
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct termios attributes;
    int first = 1;
    int flow_action = -1;
    int i;

    if (argc > 1 && strcmp(argv[1], "set") == 0)
        first = 2;
    if (argc <= first) {
        (void)fputs("usage: login-tty-survivor [set] MODE... | check-baseline\n",
                    stderr);
        return 2;
    }
    if (tcgetattr(0, &attributes) != 0) {
        (void)fprintf(stderr, "login-tty-survivor: tcgetattr: %s\n",
                      strerror(errno));
        return 1;
    }
    if (argc == first + 1 && strcmp(argv[first], "check-baseline") == 0)
        return baseline_match(&attributes) ? 0 : 1;
    if (argc == 2 && strcmp(argv[1], "ctrl-s") == 0) {
        char c;
        return write(1, "ready for STOP", 14) == 14 && read(0, &c, 1) == 1 &&
               c == '\n' ? 0 : 1;
    }
    for (i = first; i < argc; i++) {
        if (strcmp(argv[i], "check-baseline") == 0 ||
            apply_mode(&attributes, argv[i], &flow_action) != 0) {
            (void)fprintf(stderr, "login-tty-survivor: unknown mode: %s\n",
                          argv[i]);
            return 2;
        }
    }
    if (tcsetattr(0, TCSANOW, &attributes) != 0) {
        (void)fprintf(stderr, "login-tty-survivor: tcsetattr: %s\n",
                      strerror(errno));
        return 1;
    }
    if (flow_action >= 0 && tcflow(0, flow_action) != 0) {
        (void)fprintf(stderr, "login-tty-survivor: tcflow: %s\n",
                      strerror(errno));
        return 1;
    }
    return 0;
}
