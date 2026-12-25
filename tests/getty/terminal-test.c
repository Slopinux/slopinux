/* Host test of the terminal reset of getty (issue #135, D-195), on a pty of its own. */

#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "getty-terminal.h"

static int failures;
static int checks;

static void check(int condition, const char *what)
{
    checks++;
    if (condition) {
        (void)printf("getty-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)printf("getty-test: FAIL: %s\n", what);
    }
}

/* Stop a private pty exactly as the serial STOP character does. */
static void test_output_restart(int switch_discipline)
{
    int master = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
    int tty = -1, zero = 0, ok = 0;
    unsigned int number;
    char path[64];

    if (master >= 0 && ioctl(master, TIOCSPTLCK, &zero) == 0 &&
        ioctl(master, TIOCGPTN, &number) == 0) {
        (void)snprintf(path, sizeof path, "/dev/pts/%u", number);
        tty = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    }
    if (tty >= 0 && reset_terminal(tty) == 0 && write(master, "\023", 1) == 1) {
        struct pollfd out = {.fd = tty, .events = POLLOUT};
        struct timespec tick = {.tv_nsec = 1000000};

        for (int i = 0; i < 100 && poll(&out, 1, 0) == 1; i++)
            (void)nanosleep(&tick, NULL);
        int null_discipline = 27; /* Linux N_NULL */
        int current = -1;
        ok = poll(&out, 1, 0) == 0 &&
             (!switch_discipline || ioctl(tty, TIOCSETD, &null_discipline) == 0) &&
             reset_terminal(tty) == 0 && ioctl(tty, TIOCGETD, &current) == 0 &&
             current == N_TTY && write(tty, "login", 5) == 5;
    }
    if (tty >= 0)
        (void)close(tty);
    if (master >= 0)
        (void)close(master);
    check(ok, switch_discipline ? "getty reset restarts Ctrl-S output after N_NULL" :
                                 "getty reset restarts output stopped by Ctrl-S");
}

int main(void)
{
    test_output_restart(0);
    test_output_restart(1);
    if (failures != 0) {
        (void)fprintf(stderr, "getty-test: FAIL (%d of %d checks)\n", failures, checks);
        return 1;
    }
    (void)printf("getty-test: PASS (%d checks)\n", checks);
    return 0;
}
