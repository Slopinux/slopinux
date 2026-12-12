#include "editor.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/*
 * The completion hook (D-137). For an argument of a simple command whose
 * command word is literally `spam`, Tab asks the program the command line would
 * run, found on PATH like the command itself:
 *
 *     spam completion WORD... PREFIX
 *
 * WORD... are the literal words after `spam` before the cursor and PREFIX is the
 * word being completed (possibly empty). The helper's standard input and error
 * are /dev/null and its output is a pipe. It leads a new session, so it has no
 * controlling terminal (opening /dev/tty fails) and cannot draw on the screen;
 * a helper that cannot start that session does not run. Its process group (the
 * session's) is killed when it is still running after HOOK_MS or writes more
 * than HOOK_OUTPUT bytes. Its output is hostile input: one candidate per line;
 * a line that is empty, longer than HOOK_NAME bytes, not printable ASCII without
 * spaces, or not starting with PREFIX is skipped. Output that does not end in a
 * newline, an exit status other than 0, a timeout or an oversized output give no
 * candidates at all, and the usual file completion applies.
 */
enum { HOOK_MS = 1000, HOOK_OUTPUT = 65536, HOOK_NAME = 255 };

static const char hook_name[] = "spam";
static char output[HOOK_OUTPUT + 1];

int sh_complete_hook_wanted(const struct sh_state *shell, const char *name, size_t length)
{
    return length == sizeof hook_name - 1 && memcmp(name, hook_name, length) == 0 &&
        sh_find_function(shell, hook_name) == NULL;
}

static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return HOOK_MS;                /* no clock: treat the time as used up */
    long ms = (long)(now.tv_sec - start->tv_sec) * 1000 +
        (long)(now.tv_nsec - start->tv_nsec) / 1000000;
    return ms < 0 ? HOOK_MS : ms;
}

/* Reads the helper's output until end of file. Returns its length, or -1 on a
 * timeout, an oversized output or a read error. */
static long collect(int fd, const struct timespec *start)
{
    size_t length = 0;
    for (;;) {
        long left = HOOK_MS - elapsed_ms(start);
        if (left <= 0)
            return -1;
        struct pollfd ready = {fd, POLLIN, 0};
        int polled = poll(&ready, 1, (int)left);
        if (polled < 0 && errno == EINTR)
            continue;
        if (polled <= 0)
            return -1;
        ssize_t got = read(fd, output + length, sizeof output - length);
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            return -1;
        if (got == 0)
            return (long)length;
        length += (size_t)got;
        if (length == sizeof output)   /* one byte more than HOOK_OUTPUT */
            return -1;
    }
}

/* Waits for the helper until the deadline; kills its group if it is late or if
 * `kill_now` is set. Returns 0 only for a normal exit with status 0. */
static int finish(pid_t pid, const struct timespec *start, int kill_now)
{
    int status = 0;
    for (;;) {
        pid_t waited = kill_now ? 0 : waitpid(pid, &status, WNOHANG);
        if (waited < 0 && errno == EINTR)
            continue;
        if (waited == pid)
            return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
        if (waited < 0)
            return -1;
        if (kill_now || elapsed_ms(start) >= HOOK_MS) {
            /* The group's result changes nothing: ESRCH means the helper has
             * not called setsid() yet and so has no children; no other failure
             * is possible for our own child's group, and nothing else could
             * reach it. The helper itself is killed next in any case. */
            (void)kill(-pid, SIGKILL);
            /* Our own child cannot be gone before waitpid() reaps it; if it
             * still cannot be killed, waiting for it could block the shell, so
             * it is left unreaped. */
            if (kill(pid, SIGKILL) < 0)
                return -1;
            do {
                waited = waitpid(pid, &status, 0);
            } while (waited < 0 && errno == EINTR);
            return -1;
        }
        /* A pause that cannot be made would turn this into a busy loop. */
        if (poll(NULL, 0, 5) < 0 && errno != EINTR)
            kill_now = 1;
    }
}

static int candidate(const char *line, size_t length, const char *prefix, size_t prefix_length)
{
    if (length == 0 || length > HOOK_NAME || length < prefix_length ||
        memcmp(line, prefix, prefix_length) != 0)
        return 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)line[i];
        if (byte <= ' ' || byte >= 127)
            return 0;
    }
    return 1;
}

int sh_complete_hook(struct sh_state *shell, char **words,
                     void (*found)(void *context, const char *name), void *context)
{
    const char *path = sh_getvar(shell, "PATH");
    char file[4096];
    if (sh_find_file(hook_name, path == NULL ? SH_DEFAULT_PATH : path, X_OK, file,
                     sizeof file) < 0)
        return 0;

    static char completion[] = "completion";
    char *argv[SH_HOOK_WORDS + 3];
    size_t count = 0;
    argv[count++] = file;
    argv[count++] = completion;
    for (size_t i = 0; words[i] != NULL; i++) {
        if (count == SH_HOOK_WORDS + 2)
            return 0;
        argv[count++] = words[i];
    }
    if (count == 2)
        return 0;                      /* the word being completed is required */
    argv[count] = NULL;
    const char *prefix = argv[count - 1];

    struct timespec start;
    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0)
        return 0;
    int pipefd[2];
    if (sh_pipe(pipefd) < 0)
        return 0;
    struct sh_launch launch = {0, 0, 0, 0, 1}; /* not a job; failures are silent */
    pid_t pid = sh_fork(shell, &launch);
    if (pid < 0) {
        /* Already giving up; Linux frees the descriptors even when close fails. */
        (void)close(pipefd[0]);
        (void)close(pipefd[1]);
        return 0;
    }
    if (pid == 0) {
        if (setsid() < 0)
            _exit(127);
        int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null < 0 || sh_dup(null, 0) < 0 || sh_dup(pipefd[1], 1) < 0 || sh_dup(null, 2) < 0)
            _exit(127);
        _exit(sh_exec(argv, ""));
    }
    /* Every failure here gives no candidates and ends the helper at once. An
     * unclosed write end would also keep the output from ending. */
    long length = close(pipefd[1]) < 0 ? -1 : collect(pipefd[0], &start);
    if (close(pipefd[0]) < 0)
        length = -1;
    if (finish(pid, &start, length < 0) < 0 || length < 0 ||
        (length > 0 && output[length - 1] != '\n'))
        return 0;

    size_t prefix_length = strlen(prefix);
    int offered = 0;
    char name[HOOK_NAME + 1];
    for (long at = 0; at < length;) {
        const char *line = output + at;
        size_t line_length = (size_t)((const char *)memchr(line, '\n', (size_t)(length - at)) - line);
        if (candidate(line, line_length, prefix, prefix_length)) {
            memcpy(name, line, line_length);
            name[line_length] = '\0';
            found(context, name);
            offered++;
        }
        at += (long)line_length + 1;
    }
    return offered;
}
