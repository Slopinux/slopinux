/*
 * Host regression test for slopbox find (issue #134): a directory replaced by a
 * symlink while find walks it must not make find descend into the symlink target.
 *
 * The victim directory holds many long-named subdirectories.  The protected tree
 * mirrors those names, each with a protected-only-secret file.  The helper waits
 * until find has printed the victim operand, then renames the victim directories
 * away and links the operand to the protected tree.  The victim output is larger
 * than a pipe, so find cannot finish the walk before the swap can happen.
 *
 * Usage: slopbox-find-race-test <path-to-slopbox>
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define VICTIM_DIRS 1000
#define NAME_LENGTH 180
#define MARKER "protected-only-secret"
#define PATH_SIZE 512

static int fail(const char *what)
{
    (void)fprintf(stderr, "slopbox-find-race: FAIL: %s: %s\n", what,
                  strerror(errno));
    return 1;
}

static int fail_message(const char *what)
{
    (void)fprintf(stderr, "slopbox-find-race: FAIL: %s\n", what);
    return 1;
}

static int join_path(char *out, size_t size, const char *directory,
                     const char *name)
{
    int written = snprintf(out, size, "%s/%s", directory, name);

    if (written < 0 || (size_t)written >= size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static void make_dir_name(char *name, unsigned int index)
{
    int written = snprintf(name, NAME_LENGTH + 1, "d%04u-", index);
    size_t pos;

    if (written < 0 || (size_t)written >= NAME_LENGTH + 1) {
        name[0] = '\0';
        return;
    }
    for (pos = (size_t)written; pos < NAME_LENGTH; pos++)
        name[pos] = 'x';
    name[NAME_LENGTH] = '\0';
}

static int create_file(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);

    if (fd < 0)
        return -1;
    return close(fd);
}

static int build_tree(const char *victim, const char *protected)
{
    char name[NAME_LENGTH + 1];
    char path[PATH_SIZE];
    char secret[PATH_SIZE];
    unsigned int i;

    if (mkdir(victim, 0700) != 0)
        return -1;
    if (mkdir(protected, 0700) != 0)
        return -1;
    for (i = 0; i < VICTIM_DIRS; i++) {
        make_dir_name(name, i);
        if (join_path(path, sizeof path, victim, name) != 0 ||
            mkdir(path, 0700) != 0)
            return -1;
        if (join_path(path, sizeof path, protected, name) != 0 ||
            mkdir(path, 0700) != 0)
            return -1;
        if (join_path(secret, sizeof secret, path, MARKER) != 0 ||
            create_file(secret) != 0)
            return -1;
    }
    return 0;
}

/* Returns 1 once the marker appears, 0 otherwise.  `window` holds the last
 * marker-length-1 bytes while scanning across read boundaries. */
static int scan_for_marker(char *window, size_t *window_len,
                           const unsigned char *data, size_t length)
{
    const size_t marker_len = sizeof MARKER - 1;
    int found = 0;
    size_t i;

    for (i = 0; i < length; i++) {
        if (*window_len == marker_len) {
            memmove(window, window + 1, marker_len - 1);
            *window_len = marker_len - 1;
        }
        window[(*window_len)++] = (char)data[i];
        if (*window_len == marker_len &&
            memcmp(window, MARKER, marker_len) == 0)
            found = 1;
    }
    return found;
}

static int swap_victim(const char *victim, const char *renamed)
{
    if (rename(victim, renamed) != 0)
        return -1;
    /* The link is inside the base directory; its target is the protected tree
     * beside it. */
    if (symlink("protected", victim) != 0)
        return -1;
    return 0;
}

static int run_test(const char *box)
{
    char base[64];
    char victim[PATH_SIZE];
    char renamed[PATH_SIZE];
    char protected[PATH_SIZE];
    char first_line[PATH_SIZE];
    size_t first_len = 0;
    char window[sizeof MARKER];
    size_t window_len = 0;
    int have_line = 0;
    int swapped = 0;
    int marker_seen = 0;
    int pipe_fds[2];
    pid_t child;
    int status = 0;
    int written;

    written = snprintf(base, sizeof base, "find-race-%ld", (long)getpid());
    if (written < 0 || (size_t)written >= sizeof base)
        return fail_message("work directory name too long");
    if (join_path(victim, sizeof victim, base, "victim") != 0 ||
        join_path(renamed, sizeof renamed, base, "victim.old") != 0 ||
        join_path(protected, sizeof protected, base, "protected") != 0)
        return fail("path construction");
    if (mkdir(base, 0700) != 0)
        return fail("mkdir work directory");
    if (build_tree(victim, protected) != 0)
        return fail("create test tree");
    if (pipe(pipe_fds) != 0)
        return fail("pipe");
    child = fork();
    if (child < 0)
        return fail("fork");
    if (child == 0) {
        char *const args[] = { (char *)"slopbox", (char *)"find", victim,
                               NULL };

        (void)close(pipe_fds[0]);
        if (dup2(pipe_fds[1], 1) < 0 || dup2(pipe_fds[1], 2) < 0)
            _exit(126);
        if (pipe_fds[1] != 1 && pipe_fds[1] != 2)
            (void)close(pipe_fds[1]);
        execve(box, args, environ);
        _exit(127);
    }
    if (close(pipe_fds[1]) != 0) {
        (void)fprintf(stderr, "slopbox-find-race: FAIL: close pipe: %s\n",
                      strerror(errno));
        (void)waitpid(child, &status, 0);
        return 1;
    }
    for (;;) {
        unsigned char buffer[4096];
        ssize_t got = read(pipe_fds[0], buffer, sizeof buffer);
        size_t i;

        if (got < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "slopbox-find-race: FAIL: read: %s\n",
                          strerror(errno));
            (void)close(pipe_fds[0]);
            (void)waitpid(child, &status, 0);
            return 1;
        }
        if (got == 0)
            break;
        for (i = 0; i < (size_t)got; i++) {
            if (!have_line) {
                if (buffer[i] == '\n') {
                    first_line[first_len] = '\0';
                    have_line = 1;
                } else if (first_len + 1 < sizeof first_line) {
                    first_line[first_len++] = (char)buffer[i];
                }
            }
            if (scan_for_marker(window, &window_len, buffer + i, 1))
                marker_seen = 1;
            if (have_line && !swapped) {
                if (swap_victim(victim, renamed) != 0) {
                    (void)fprintf(stderr,
                                  "slopbox-find-race: FAIL: swap: %s\n",
                                  strerror(errno));
                    (void)close(pipe_fds[0]);
                    (void)waitpid(child, &status, 0);
                    return 1;
                }
                swapped = 1;
            }
        }
    }
    if (close(pipe_fds[0]) != 0)
        return fail("close pipe read end");
    if (waitpid(child, &status, 0) != child)
        return fail("waitpid");
    if (!have_line || strcmp(first_line, victim) != 0)
        return fail_message("find did not start at the victim directory");
    if (marker_seen) {
        (void)fprintf(stderr,
                      "slopbox-find-race: attempt 0: find printed "
                      "protected-only-secret from the swapped symlink target\n");
        return fail_message("find left the tree");
    }
    (void)printf("slopbox-find-race: PASS\n");
    return 0;
}

int main(int argc, char **argv)
{
    const char *box = argc > 1 ? argv[1] : "/bin/slopbox";
    int status = run_test(box);

    if (getpid() == 1)
        (void)slop_reboot(SLOP_REBOOT_POWER_OFF);
    return status;
}
