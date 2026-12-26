/*
 * slop_write_all (slopio.h, D-266). First the function in the library with real pipes: a
 * signal ends write() early (a short write) or before its first byte (EINTR), and a reader
 * goes away. Then its source once more with a write() that follows a script, because no
 * descriptor makes write() return 0 for a buffer that is not empty.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <slopio.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"

/* Four times what a pipe holds, so the writer blocks. A new pipe holds less if this user has
 * very many of them, so no case may expect that a certain number of bytes fits. */
#define TOTAL (4 * 65536)
#define CHUNK 4096

static unsigned char data[TOTAL];
static volatile sig_atomic_t signals_seen;

static void on_signal(int sig)
{
    (void)sig;
    signals_seen++;
}

static unsigned char byte_at(size_t i)
{
    return (unsigned char)((i * 131U + (i >> 12)) & 0xffU);
}

static void pause_ms(long ms)
{
    struct timespec left = {0, ms * 1000000L};

    while (nanosleep(&left, &left) != 0 && errno == EINTR)
        ;
}

/* Signals the parent until it closes the write end: nothing is read, so a blocked write() can
 * only end with EINTR, however late it starts. */
static void signal_until_closed(int fd, pid_t parent)
{
    struct pollfd p = {.fd = fd, .events = 0};

    for (int i = 0; i < 5000; i++) {
        pause_ms(2);
        if (poll(&p, 1, 0) < 0)
            _exit(2);
        if ((p.revents & POLLHUP) != 0)
            _exit(0);
        if (kill(parent, SIGUSR1) != 0)
            _exit(2);
    }
    /* Let the parent go on, or a failure here would hang the test. */
    _exit(7);
}

/*
 * Child: read slowly and check every byte. Before the first read it sends `early` signals to
 * the parent, whose write() has written nothing yet if the pipe was full. With every != 0 it
 * sends one after every `every` reads. With close_at != 0 it exits, which closes the read
 * end, once that many bytes arrived. Exit 0 only for `total` intact bytes.
 */
static void reader(int fd, pid_t parent, int early, int every, size_t close_at, size_t total)
{
    unsigned char chunk[CHUNK];
    size_t got = 0;
    int reads = 0;

    for (int i = 0; i < early; i++) {
        pause_ms(20);
        if (kill(parent, SIGUSR1) != 0)
            _exit(2);
    }
    /* A write() that sees the signal and room in the pipe together would go on. */
    if (early != 0)
        pause_ms(20);
    for (;;) {
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0)
            _exit(3);
        if (n == 0)
            break;
        for (ssize_t i = 0; i < n; i++)
            if (chunk[i] != byte_at((got + (size_t)i) % TOTAL))
                _exit(4);
        got += (size_t)n;
        reads++;
        if (close_at != 0 && got >= close_at)
            _exit(0);
        pause_ms(1);
        if (every != 0 && reads % every == 0 && kill(parent, SIGUSR1) != 0)
            _exit(5);
    }
    _exit(got == total ? 0 : 6);
}

/* Fills an empty pipe with the start of `data`. Returns how much that is, or 0. */
static size_t fill(int fd)
{
    size_t filled = 0;
    ssize_t n;

    errno = 0;
    if (fcntl(fd, F_SETFL, O_NONBLOCK) != 0)
        return 0;
    while (filled <= TOTAL - 2 * CHUNK && (n = write(fd, data + filled, CHUNK)) > 0)
        filled += (size_t)n;
    /* Anything but a full pipe would let the next write() through. */
    return errno == EAGAIN && fcntl(fd, F_SETFL, 0) == 0 ? filled : 0;
}

/* A reader on a new pipe, which is full at first if early != 0: *filled is what it holds.
 * Returns the write end, or -1 if the reader cannot be made. early < 0: it only sends signals
 * until the write end is closed. */
static int start_reader(int early, int every, size_t close_at, size_t total, size_t *filled,
                        pid_t *pid)
{
    pid_t parent = getpid();
    int fds[2];

    *filled = 0;
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    if (early != 0 && (*filled = fill(fds[1])) == 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        return -1;
    }
    *pid = fork();
    if (*pid == 0) {
        (void)close(fds[1]);
        if (early < 0)
            signal_until_closed(fds[0], parent);
        reader(fds[0], parent, early, every, close_at, *filled + total);
    }
    (void)close(fds[0]);
    if (*pid < 0) {
        (void)close(fds[1]);
        return -1;
    }
    return fds[1];
}

static int reap(pid_t pid)
{
    int status = 0;

    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

/* What the writer saw, and how its reader ended. */
struct outcome {
    ssize_t result;
    int error;
    int signals;
    int reader;
};

/* Writes the next `len` bytes of `data` to such a reader, which then expects `total` of them,
 * with slop_write_all or a single write(). If the reader cannot be made, the outcome is one
 * that no case expects. */
static struct outcome write_to_reader(int all, size_t len, int early, int every,
                                      size_t close_at, size_t total)
{
    struct outcome out = {.result = -1, .error = 0, .signals = 0, .reader = -1};
    size_t filled;
    pid_t pid;
    int fd;

    /* Before the reader starts: on a busy machine all its early signals can come before the
     * write() below. */
    signals_seen = 0;
    fd = start_reader(early, every, close_at, total, &filled, &pid);
    if (fd < 0) {
        /* EBADF, but without it -fanalyzer reports the write end as leaked here. */
        (void)close(fd);
        return out;
    }
    errno = ENOTTY;    /* a stale errno, which must not be reported */
    out.result = all ? slop_write_all(fd, data + filled, len) : write(fd, data + filled, len);
    out.error = errno;
    out.signals = signals_seen;
    (void)close(fd);
    out.reader = reap(pid);
    return out;
}

static void test_pipes(void)
{
    struct sigaction catcher = {.sa_handler = on_signal};    /* no SA_RESTART */
    struct sigaction ignore = {.sa_handler = SIG_IGN};
    struct sigaction old_usr1, old_pipe;
    struct outcome out;

    for (size_t i = 0; i < TOTAL; i++)
        data[i] = byte_at(i);
    if (sigaction(SIGUSR1, &catcher, &old_usr1) != 0) {
        expect(0, "slopio: catch SIGUSR1");
        return;
    }
    if (sigaction(SIGPIPE, &ignore, &old_pipe) != 0) {
        expect(0, "slopio: ignore SIGPIPE");
        (void)sigaction(SIGUSR1, &old_usr1, NULL);
        return;
    }

    /* The signals do make a single write() short; slop_write_all finishes the buffer. */
    out = write_to_reader(0, TOTAL, 0, 4, 0, 0);
    expect(out.result > 0 && out.result < TOTAL, "a signal makes a single write() short");
    out = write_to_reader(1, TOTAL, 0, 4, 0, TOTAL);
    expect(out.result == 0 && out.signals > 0, "slop_write_all succeeds across short writes");
    expect(out.reader == 0, "slop_write_all delivers the whole buffer intact");

    /* The pipe is full: write() has written nothing when the signals come. */
    out = write_to_reader(0, CHUNK, -1, 0, 0, 0);
    expect(out.result == -1 && out.error == EINTR, "a signal ends a blocked write() with EINTR");
    out = write_to_reader(1, CHUNK, 3, 0, 0, CHUNK);
    expect(out.result == 0 && out.signals > 0, "slop_write_all retries after EINTR");
    expect(out.reader == 0, "slop_write_all writes each byte once after EINTR");

    /* The reader goes away part way: the real EPIPE. */
    out = write_to_reader(1, TOTAL, 0, 0, 16 * CHUNK, 0);
    expect(out.result == -1 && out.error == EPIPE,
           "slop_write_all reports EPIPE after a partial write");
    (void)sigaction(SIGPIPE, &old_pipe, NULL);
    (void)sigaction(SIGUSR1, &old_usr1, NULL);

    errno = 0;
    expect(slop_write_all(-1, "x", 1) == -1 && errno == EBADF, "slop_write_all on a bad fd");
    errno = ENOTTY;
    expect(slop_write_all(-1, NULL, 0) == 0 && errno == ENOTTY,
           "slop_write_all of nothing calls no write()");
}

/* The scripted write(): each result is a count, or a negative errno. */
static const int *script;
static int script_left;
static char written[16];
static size_t written_len;

static ssize_t scripted_write(int fd, const void *buf, size_t len)
{
    int result = script_left > 0 ? *script : -ENOSYS;

    (void)fd;
    if (script_left > 0) {
        script++;
        script_left--;
    }
    if (result < 0) {
        errno = -result;
        return -1;
    }
    if ((size_t)result > len || (size_t)result > sizeof written - written_len) {
        errno = ERANGE;
        return -1;
    }
    memcpy(written + written_len, buf, (size_t)result);
    written_len += (size_t)result;
    return result;
}

static int scripted_write_all(int fd, const void *buf, size_t len);
#define write scripted_write
#define slop_write_all scripted_write_all
#include "slopio.c"
#undef write
#undef slop_write_all

/* Writes "abcdef" with the script; whether result, errno and the bytes are as given. */
static int scripted(const int *results, int count, int want, int want_errno, const char *bytes)
{
    int ret;

    script = results;
    script_left = count;
    written_len = 0;
    errno = ENOTTY;
    ret = scripted_write_all(1, "abcdef", 6);
    return ret == want && errno == want_errno && script_left == 0 &&
           written_len == strlen(bytes) && memcmp(written, bytes, written_len) == 0;
}

static void test_scripted(void)
{
    static const int parts[] = {1, 3, 2};
    static const int interrupted[] = {-EINTR, 2, -EINTR, -EINTR, 4};
    static const int nothing[] = {0};
    static const int stops[] = {4, 0};
    static const int full[] = {2, -ENOSPC};
    static const int again[] = {5, -EAGAIN};

    expect(scripted(parts, 3, 0, ENOTTY, "abcdef"), "slop_write_all continues short writes");
    expect(scripted(interrupted, 5, 0, EINTR, "abcdef"), "slop_write_all retries every EINTR");
    expect(scripted(nothing, 1, -1, EIO, ""), "no progress is EIO, not a stale errno");
    expect(scripted(stops, 2, -1, EIO, "abcd"), "no progress after a partial write is EIO");
    expect(scripted(full, 2, -1, ENOSPC, "ab"), "ENOSPC after a partial write is reported");
    expect(scripted(again, 2, -1, EAGAIN, "abcde"), "EAGAIN is reported, not retried");
}

void test_slopio(void)
{
    test_pipes();
    test_scripted();
}
