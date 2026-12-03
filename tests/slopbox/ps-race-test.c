/*
 * Host unit test for ps's exit race (PR #17 review): a process that exits after its
 * /proc/PID/stat was opened but before it was read must be skipped (0), not reported
 * as an error. The race is created deterministically: open the child's stat file,
 * kill and reap the child, then read. Only this test's own child is signalled.
 */

#include <signal.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "proc.h"

static int failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        (void)fprintf(stderr, "slopbox-ps-race-test: FAIL: %s\n", what);
        failures++;
    }
}

static FILE *open_stat(pid_t pid, char *path, size_t size)
{
    int written = snprintf(path, size, "/proc/%d/stat", (int)pid);

    if (written < 0 || (size_t)written >= size)
        return NULL;
    return fopen(path, "rb");
}

int main(void)
{
    char path[64];
    struct process process;
    int fds[2];
    pid_t child;
    pid_t self = getpid();
    FILE *in;
    int status;

    /* A live process parses normally. */
    in = open_stat(self, path, sizeof path);
    check(in != NULL, "open own stat");
    if (in != NULL) {
        check(box_parse_process_stream(in, path, (unsigned int)self, &process) == 1,
              "a live process is read");
        check(process.pid == (int)self, "the pid is filled in");
    }

    /* The child blocks reading a pipe that is never written. */
    if (pipe(fds) != 0) {
        (void)fprintf(stderr, "slopbox-ps-race-test: FAIL: pipe\n");
        return 1;
    }
    child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "slopbox-ps-race-test: FAIL: fork\n");
        return 1;
    }
    if (child == 0) {
        char byte;

        if (close(fds[1]) != 0 || read(fds[0], &byte, 1) < 0)
            _exit(1);
        _exit(0);
    }
    check(close(fds[0]) == 0, "close the read end");

    in = open_stat(child, path, sizeof path);
    check(in != NULL, "open the child's stat");
    if (kill(child, SIGKILL) != 0)
        check(0, "kill the child");
    if (waitpid(child, &status, 0) != child)
        check(0, "reap the child");
    check(close(fds[1]) == 0, "close the write end");
    if (in != NULL)
        check(box_parse_process_stream(in, path, (unsigned int)child, &process) == 0,
              "a process that exited after the open is skipped, not an error");

    if (failures != 0) {
        (void)printf("slopbox-ps-race-test: FAIL (%d checks)\n", failures);
        return 1;
    }
    (void)printf("slopbox-ps-race-test: PASS (7 checks)\n");
    return 0;
}
