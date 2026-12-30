/*
 * Console-session compatibility probe for the login QEMU suites (D-188).
 *
 * The test arms these unprivileged probes from the session under test:
 *   tty-detach TRIGGER RESULT   forks a descendant that ignores SIGHUP, calls setsid,
 *                               keeps the inherited console descriptors and an extra
 *                               /dev/tty descriptor, waits for TRIGGER and writes RESULT.
 *   tty-same TRIGGER RESULT     the same without fork/setsid, as a background job in
 *                               the old session.
 *   tty-current TRIGGER RESULT  reports the current session's controlling-terminal state.
 *
 * After a logout or a fatal signal to the shell, the test creates TRIGGER
 * from the next session and reads the non-blocking read/write and open results. This
 * verifies the compatibility invariant reviewed in D-188; it is not an exploit
 * claim.
 */

#include "console-probe.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define EXTRA_TTY_FD 10
#define DUP_FD_BASE 11
#define RESULT_MAX 4096
#define TRIGGER_POLL_MS 10U

static void sleep_ms(unsigned int ms)
{
    struct timespec ts;

    ts.tv_sec = (time_t)(ms / 1000U);
    ts.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
        ;
}

static void addf(char *buffer, size_t cap, size_t *used, const char *format, ...)
{
    va_list ap;
    int n;

    if (*used >= cap)
        return;
    va_start(ap, format);
    n = vsnprintf(buffer + *used, cap - *used, format, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n >= cap - *used)
        *used = cap - 1;
    else
        *used += (size_t)n;
}

static int write_result_file(const char *result, const char *text)
{
    char temp[512];
    const char *path = result;
    size_t length = strlen(text);
    size_t done = 0;
    int n;
    int fd;

    n = snprintf(temp, sizeof temp, "%s.tmp", result);
    if (n > 0 && (size_t)n < sizeof temp)
        path = temp;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t written = write(fd, text + done, length - done);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            (void)close(fd);
            return -1;
        }
        if (written == 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    if (close(fd) != 0 || (path != result && rename(temp, result) != 0))
        return -1;
    return 0;
}

static void write_error_result(const char *result, const char *kind,
                               const char *what, int error)
{
    char text[256];
    int n = snprintf(text, sizeof text,
                     "kind=%s\n%s_errno=%d\nfinished=1\n", kind, what, error);

    if (n > 0 && write_result_file(result, text) != 0)
        _exit(2);
}

static long parse_number(char **cursor)
{
    long value = 0;

    while (**cursor == ' ' || **cursor == '\t')
        (*cursor)++;
    while (**cursor >= '0' && **cursor <= '9') {
        value = value * 10 + (**cursor - '0');
        (*cursor)++;
    }
    return value;
}

/* pgrp and session from /proc/self/stat, after the "(comm)" field. */
static void read_identity(pid_t *pgrp, pid_t *session)
{
    char buffer[512];
    int fd = open("/proc/self/stat", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    char *cursor;

    *pgrp = -1;
    *session = -1;
    if (fd < 0)
        return;
    n = read(fd, buffer, sizeof buffer - 1);
    (void)close(fd);
    if (n <= 0)
        return;
    buffer[n] = '\0';
    cursor = strrchr(buffer, ')');
    if (cursor == NULL)
        return;
    cursor++;
    while (*cursor == ' ' || *cursor == '\t')
        cursor++;
    if (*cursor == '\0')
        return;
    cursor++; /* state */
    (void)parse_number(&cursor); /* ppid */
    *pgrp = (pid_t)parse_number(&cursor);
    *session = (pid_t)parse_number(&cursor);
}

static int ignore_signal(int signum)
{
    struct sigaction action;

    memset(&action, 0, sizeof action);
    action.sa_handler = SIG_IGN;
    return sigaction(signum, &action, NULL);
}

static void wait_for_trigger(const char *trigger)
{
    while (access(trigger, F_OK) != 0)
        sleep_ms(TRIGGER_POLL_MS);
}

static void test_fd(char *buffer, size_t cap, size_t *used, const char *name,
                    int fd)
{
    char byte = '?';
    ssize_t result;
    int error;
    int duplicate;
    int flags;

    if (fcntl(fd, F_GETFD, 0) < 0) {
        addf(buffer, cap, used, "%s_present=0\n", name);
        return;
    }
    addf(buffer, cap, used, "%s_present=1\n", name);
    errno = 0;
    addf(buffer, cap, used, "%s_isatty=%d\n", name, isatty(fd));
    duplicate = fcntl(fd, F_DUPFD, DUP_FD_BASE);
    if (duplicate < 0) {
        addf(buffer, cap, used, "%s_dup_errno=%d\n", name, errno);
        return;
    }
    flags = fcntl(duplicate, F_GETFL, 0);
    if (flags < 0 || fcntl(duplicate, F_SETFL, flags | O_NONBLOCK) != 0) {
        addf(buffer, cap, used, "%s_flags_errno=%d\n", name, errno);
        (void)close(duplicate);
        return;
    }
    errno = 0;
    result = read(duplicate, &byte, 1);
    error = result < 0 ? errno : 0;
    addf(buffer, cap, used, "%s_read=%ld\n%s_read_errno=%d\n", name,
         (long)result, name, error);
    errno = 0;
    result = write(duplicate, "X", 1);
    error = result < 0 ? errno : 0;
    addf(buffer, cap, used, "%s_write=%ld\n%s_write_errno=%d\n", name,
         (long)result, name, error);
    (void)close(duplicate);
}

static void record_open(char *buffer, size_t cap, size_t *used,
                        const char *name, const char *path, int flags)
{
    int fd;
    int error;

    errno = 0;
    fd = open(path, flags);
    error = errno;
    if (fd < 0) {
        addf(buffer, cap, used, "%s=-1\n%s_errno=%d\n", name, name, error);
        return;
    }
    addf(buffer, cap, used, "%s=%d\n%s_isatty=%d\n", name, fd, name, isatty(fd));
    (void)close(fd);
}

/* -fanalyzer does not model dup2 keeping EXTRA_TTY_FD open for the probe. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-fd-leak"
static int open_extra_tty(int *extra_errno)
{
    int extra;
    int duplicate;

    errno = 0;
    extra = open("/dev/tty", O_RDWR);
    if (extra < 0) {
        *extra_errno = errno;
        return 0;
    }
    if (extra == EXTRA_TTY_FD) {
        *extra_errno = 0;
        return 1;
    }
    duplicate = dup2(extra, EXTRA_TTY_FD);
    if (duplicate < 0) {
        *extra_errno = errno;
        (void)close(extra);
        return 0;
    }
    (void)close(extra);
    *extra_errno = 0;
    return 1;
}
#pragma GCC diagnostic pop

static int run_old_descriptor_test(const char *kind, const char *result,
                                   int extra_open, int extra_errno)
{
    char buffer[RESULT_MAX];
    size_t used = 0;
    pid_t pgrp;
    pid_t session;
    pid_t foreground;
    int error;

    read_identity(&pgrp, &session);
    addf(buffer, sizeof buffer, &used,
         "kind=%s\nuid=%u\npid=%d\npgrp=%d\nsession=%d\n",
         kind, (unsigned int)getuid(), (int)getpid(), (int)pgrp, (int)session);
    addf(buffer, sizeof buffer, &used, "extra_open=%d\nextra_errno=%d\n",
         extra_open, extra_errno);
    test_fd(buffer, sizeof buffer, &used, "fd0", 0);
    test_fd(buffer, sizeof buffer, &used, "fd1", 1);
    test_fd(buffer, sizeof buffer, &used, "fd2", 2);
    test_fd(buffer, sizeof buffer, &used, "fd10", EXTRA_TTY_FD);
    errno = 0;
    foreground = tcgetpgrp(0);
    error = foreground < 0 ? errno : 0;
    addf(buffer, sizeof buffer, &used, "tcgetpgrp0=%d\ntcgetpgrp0_errno=%d\n",
         (int)foreground, error);
    record_open(buffer, sizeof buffer, &used, "open_ttyS0_noctty", "/dev/ttyS0",
                O_RDWR | O_NOCTTY);
    record_open(buffer, sizeof buffer, &used, "open_ttyS0", "/dev/ttyS0", O_RDWR);
    record_open(buffer, sizeof buffer, &used, "open_console", "/dev/console",
                O_RDWR | O_NOCTTY);
    record_open(buffer, sizeof buffer, &used, "open_dev_tty", "/dev/tty",
                O_RDWR | O_NOCTTY);
    addf(buffer, sizeof buffer, &used, "finished=1\n");
    return write_result_file(result, buffer) == 0 ? 0 : 2;
}

static int run_current_test(const char *result)
{
    char buffer[RESULT_MAX];
    size_t used = 0;
    struct termios attributes;
    pid_t pgrp;
    pid_t session;
    pid_t foreground;
    int error;
    int tty0;
    int termios_result;
    int termios_error;

    read_identity(&pgrp, &session);
    errno = 0;
    tty0 = isatty(0);
    errno = 0;
    termios_result = tcgetattr(0, &attributes);
    termios_error = termios_result < 0 ? errno : 0;
    errno = 0;
    foreground = tcgetpgrp(0);
    error = foreground < 0 ? errno : 0;
    addf(buffer, sizeof buffer, &used,
         "kind=current\nuid=%u\npid=%d\npgrp=%d\nsession=%d\n",
         (unsigned int)getuid(), (int)getpid(), (int)pgrp, (int)session);
    addf(buffer, sizeof buffer, &used,
         "isatty0=%d\ntcgetattr0=%d\ntcgetattr0_errno=%d\n"
         "tcgetpgrp0=%d\ntcgetpgrp0_errno=%d\n",
         tty0, termios_result, termios_error, (int)foreground, error);
    record_open(buffer, sizeof buffer, &used, "open_dev_tty", "/dev/tty",
                O_RDWR | O_NOCTTY);
    addf(buffer, sizeof buffer, &used, "finished=1\n");
    return write_result_file(result, buffer) == 0 ? 0 : 2;
}

/* Keep the D-188 descriptor checks independent of login's subreaper.
 * The witness inherits the tty but belongs to PID 1 before getty starts.
 * A failed login never arms it and the next hangup ends it. */
static int witness(pid_t session)
{
    char arm[64];
    if (setgroups(0, NULL) != 0 || setgid(1000) != 0 || setuid(1000) != 0 ||
        setpgid(0, 0) != 0 || ignore_signal(SIGHUP) != 0 ||
        ignore_signal(SIGTTIN) != 0 || ignore_signal(SIGTTOU) != 0 ||
        snprintf(arm, sizeof arm, "/tmp/arm-%d", (int)session) < 0)
        return 1;
    while (access(arm, F_OK) != 0) {
        if (!isatty(0))
            return 0;
        sleep_ms(50);
    }
    if (slopinit_console_probe("tty-detach", "/tmp/tty-det.trigger", "/tmp/tty-det.result") != 0)
        return 1;
    return slopinit_console_probe("tty-same", "/tmp/tty-same.trigger", "/tmp/tty-same.result");
}

int console_getty(void)
{
    char *args[] = { (char *)"/bin/getty", (char *)"ttyS0", NULL };
    pid_t session = getpid();
    pid_t child;
    int status;

    /* Only the automated session immediately following a request needs a
     * witness. Ordinary getty starts must not leave an orphan to be logged
     * over the next prompt on authentication failure. */
    if (unlink("/tmp/tty-next") != 0) {
        if (errno == ENOENT)
            execve(args[0], args, environ);
        return 1;
    }
    child = fork();
    if (child < 0)
        return 1;
    if (child == 0) {
        pid_t watcher = fork();
        if (watcher == 0)
            _exit(witness(session));
        _exit(watcher < 0);
    }
    if (waitpid(child, &status, 0) != child || status != 0)
        return 1;
    execve(args[0], args, environ);
    return 1;
}

int slopinit_console_probe(const char *mode, const char *trigger,
                           const char *result)
{
    int extra_error = 0;
    int extra_open;

    if (mode == NULL || trigger == NULL || result == NULL)
        return 2;
    if (strcmp(mode, "tty-current") == 0)
        return run_current_test(result);
    if (strcmp(mode, "tty-detach") != 0 && strcmp(mode, "tty-same") != 0)
        return 2;
    extra_open = open_extra_tty(&extra_error);
    if (ignore_signal(SIGHUP) != 0 || ignore_signal(SIGTTIN) != 0 ||
        ignore_signal(SIGTTOU) != 0) {
        write_error_result(result, mode, "signal", errno);
        return 1;
    }
    if (strcmp(mode, "tty-detach") == 0) {
        pid_t child = fork();

        if (child < 0) {
            write_error_result(result, "detach", "fork", errno);
            return 1;
        }
        if (child > 0)
            return 0;
        if (setsid() < 0) {
            write_error_result(result, "detach", "setsid", errno);
            _exit(3);
        }
        if (ignore_signal(SIGHUP) != 0 || ignore_signal(SIGTTIN) != 0 ||
            ignore_signal(SIGTTOU) != 0) {
            write_error_result(result, "detach", "signal", errno);
            _exit(3);
        }
        if (write_result_file("/tmp/tty-det.ready", "ready\n") != 0)
            _exit(1);
        wait_for_trigger(trigger);
        /* Only the parent may return to witness() and run tty-same. */
        _exit(run_old_descriptor_test("detach", result, extra_open, extra_error));
    }
    if (write_result_file("/tmp/tty-same.ready", "ready\n") != 0)
        return 1;
    wait_for_trigger(trigger);
    return run_old_descriptor_test("same", result, extra_open, extra_error);
}
