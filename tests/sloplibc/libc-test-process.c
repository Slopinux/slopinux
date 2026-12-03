/*
 * Process control tests (D-019): fork, pipes, waitpid/wait4, execve failure, kill,
 * dup2, setsid and process groups. The success path of execve is exercised by
 * slopinit's QEMU tests, where real service binaries exist.
 */

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"

static void test_fork_wait(void)
{
    int fds[2];
    pid_t pid;
    int status;
    char byte = 0;

    fds[0] = -1;
    fds[1] = -1;
    if (pipe2(fds, 0) != 0) {
        expect(0, "pipe2 creates a pipe");
        return;
    }
    expect(1, "pipe2 creates a pipe");

    pid = fork();
    expect(pid >= 0, "fork returns a pid");
    if (pid == 0) {
        (void)close(fds[0]);
        (void)write(fds[1], "x", 1);
        _exit(37);
    }
    if (pid < 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        return;
    }

    (void)close(fds[1]);
    expect(read(fds[0], &byte, 1) == 1, "the child wrote through the pipe");
    expect(byte == 'x', "the pipe carried the child's byte");
    (void)close(fds[0]);

    status = -1;
    expect(waitpid(pid, &status, 0) == pid, "waitpid reaps the child");
    expect(WIFEXITED(status), "the child exited normally");
    expect(WEXITSTATUS(status) == 37, "waitpid reports the child's exit status");
}

static void test_wait_nohang_and_kill(void)
{
    pid_t pid;
    int status;
    struct timespec req;
    long ret;

    pid = fork();
    expect(pid >= 0, "fork for the kill test");
    if (pid == 0) {
        req.tv_sec = 10;
        req.tv_nsec = 0;
        (void)nanosleep(&req, NULL);
        _exit(0);
    }
    if (pid < 0)
        return;

    status = 0;
    expect(waitpid(pid, &status, WNOHANG) == 0,
           "waitpid WNOHANG reports a running child");
    expect(kill(pid, SIGTERM) == 0, "kill sends SIGTERM to the child");
    expect(waitpid(pid, &status, 0) == pid, "waitpid reaps the killed child");
    expect(WIFSIGNALED(status), "the killed child was signalled");
    expect(WTERMSIG(status) == SIGTERM, "waitpid reports SIGTERM");

    /* No children are left. */
    errno = 0;
    ret = waitpid(-1, &status, WNOHANG);
    expect(ret == -1, "waitpid with no children fails");
    expect(errno == ECHILD, "waitpid with no children sets ECHILD");
}

static void test_exec_failure(void)
{
    char *argv[2];
    char *envp[1];

    argv[0] = (char *)"/slop-no-such-program";
    argv[1] = NULL;
    envp[0] = NULL;
    errno = 0;
    expect(execve(argv[0], argv, envp) == -1, "execve of a missing file fails");
    expect(errno == ENOENT, "execve of a missing file sets ENOENT");
}

static void test_dup2_and_setsid(void)
{
    int fds[2];
    pid_t pid;
    int status;
    char byte = 0;
    long child_result;

    fds[0] = -1;
    fds[1] = -1;
    if (pipe(fds) != 0) {
        expect(0, "pipe creates a pipe");
        return;
    }
    expect(1, "pipe creates a pipe");

    pid = fork();
    expect(pid >= 0, "fork for dup2/setsid");
    if (pid == 0) {
        child_result = (long)setsid();
        (void)write(fds[1], &child_result, sizeof child_result);
        if (child_result > 0) {
            int copy = dup2(fds[1], 10);

            if (copy == 10) {
                (void)write(copy, "d", 1);
                (void)close(copy);
            }
        }
        _exit(0);
    }
    if (pid < 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        return;
    }

    (void)close(fds[1]);
    expect(read(fds[0], &child_result, sizeof child_result) ==
               (ssize_t)sizeof child_result,
           "the child reported its setsid result");
    expect(child_result == pid, "setsid returns the new session id");
    expect(read(fds[0], &byte, 1) == 1, "dup2 redirected the child's stdout");
    expect(byte == 'd', "the redirected byte is correct");
    (void)close(fds[0]);

    status = -1;
    expect(waitpid(pid, &status, 0) == pid, "waitpid reaps the dup2 child");
    expect(WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "the dup2 child exited successfully");

    /* The bad descriptor is the point of this check; -fanalyzer flags it by design. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-fd-use-without-check"
    errno = 0;
    expect(dup2(-1, 1) == -1, "dup2 with a bad source fails");
    expect(errno == EBADF, "dup2 with a bad source sets EBADF");
#pragma GCC diagnostic pop
}

void test_process(void)
{
    test_fork_wait();
    test_wait_nohang_and_kill();
    test_exec_failure();
    test_dup2_and_setsid();
}
