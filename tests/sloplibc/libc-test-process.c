/*
 * Process control tests (D-019): fork, pipes, waitpid/wait4, execve failure, kill,
 * dup2, setsid, process groups and re-exec through PATH.
 */

#include <errno.h>
#include <stdlib.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <termios.h>
#include <fcntl.h>
#include "slop_syscall.h"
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

/* Steps 6-15 on the controlling terminal `tty`; 0, or the failed step's number. */
static int terminal_steps(int tty)
{
    struct termios original, changed, check;
    sigset_t ttou;

    if (tcgetattr(tty, &original) != 0)
        return 6;
    changed = original;
    changed.c_lflag ^= 010;            /* ECHO */
    if (tcsetattr(tty, TCSANOW, &changed) != 0 || tcgetattr(tty, &check) != 0 ||
        check.c_lflag != changed.c_lflag)
        return 7;
    if (tcsetattr(tty, TCSADRAIN, &original) != 0 || tcsetattr(tty, TCSAFLUSH, &original) != 0 ||
        tcgetattr(tty, &check) != 0 || check.c_lflag != original.c_lflag)
        return 8;
    errno = 0;
    if (tcsetattr(tty, 3, &original) != -1 || errno != EINVAL)
        return 9;
    if (tcflow(tty, TCOOFF) != 0 || tcflow(tty, TCOON) != 0)
        return 16;
    errno = 0;
    if (tcflow(tty, 4) != -1 || errno != EINVAL)
        return 17;

    /* Hand the terminal to another process group and take it back. The other
     * process waits for EOF on the gate pipe, which closing gate[1] here sends. */
    int gate[2];
    if (pipe2(gate, O_CLOEXEC) != 0)
        return 10;
    pid_t other = fork();
    if (other == 0) {
        char byte;
        (void)setpgid(0, 0);
        (void)close(gate[1]);
        (void)read(gate[0], &byte, 1);
        _exit(0);
    }
    (void)close(gate[0]);
    int step = 0;
    if (other < 0 || (setpgid(other, other) != 0 && errno != EACCES))
        step = 11;
    else if (tcsetpgrp(tty, other) != 0 || tcgetpgrp(tty) != other)
        step = 12;
    else {
        /* Now in the background: SIGTTOU must be blocked to take the terminal back. */
        (void)sigemptyset(&ttou);
        (void)sigaddset(&ttou, SIGTTOU);
        if (sigprocmask(SIG_BLOCK, &ttou, NULL) != 0 || tcsetpgrp(tty, getpid()) != 0 ||
            tcgetpgrp(tty) != getpid())
            step = 13;
    }
    (void)close(gate[1]);
    int status;
    if (other > 0 && waitpid(other, &status, 0) != other && step == 0)
        step = 14;
    errno = 0;
    if (step == 0 && (tcsetpgrp(tty, 1) != -1 || errno != EPERM))  /* another session */
        step = 15;
    return step;
}

/*
 * Runs in a forked child that becomes a session leader with a pseudo-terminal as its
 * controlling terminal. Returns 0, or the number of the first failed step.
 */
static int terminal_child(void)
{
    int zero = 0;
    unsigned int number = 0;
    char path[32];

    /* Closing the primary side at the end hangs up this session's terminal. */
    struct sigaction ignore = {.sa_handler = SIG_IGN};
    if (setsid() != getpid() || sigaction(SIGHUP, &ignore, NULL) != 0)
        return 1;
    int primary = open("/dev/ptmx", O_RDWR | O_CLOEXEC);
    if (primary < 0)
        return 2;
    /* TIOCSPTLCK and TIOCGPTN (ioctl_tty(2)): unlock the secondary, read its number. */
    if (slop_syscall3(SLOP_SYS_ioctl, primary, 0x40045431L, (long)&zero) != 0 ||
        slop_syscall3(SLOP_SYS_ioctl, primary, 0x80045430L, (long)&number) != 0) {
        (void)close(primary);
        return 3;
    }
    (void)snprintf(path, sizeof path, "/dev/pts/%u", number);
    int tty = open(path, O_RDWR | O_CLOEXEC);  /* no O_NOCTTY: becomes controlling */
    int step = 0;
    if (tty < 0)
        step = 4;
    else if (getpgrp() != getpid() || tcgetpgrp(tty) != getpid())
        step = 5;
    else
        step = terminal_steps(tty);
    if (tty >= 0)
        (void)close(tty);
    (void)close(primary);
    return step;
}

static void test_terminal(void)
{
    int fds[2];
    struct termios t;

    if (pipe2(fds, O_CLOEXEC) != 0) {
        expect(0, "terminal: pipe2");
        return;
    }
    errno = 0;
    expect(tcgetattr(fds[0], &t) == -1 && errno == ENOTTY, "tcgetattr of a pipe sets ENOTTY");
    errno = 0;
    expect(tcgetpgrp(fds[0]) == -1 && errno == ENOTTY, "tcgetpgrp of a pipe sets ENOTTY");
    errno = 0;
    expect(tcsetpgrp(fds[0], getpgrp()) == -1 && errno == ENOTTY,
           "tcsetpgrp of a pipe sets ENOTTY");
    errno = 0;
    expect(tcflow(fds[0], TCOON) == -1 && errno == ENOTTY,
           "tcflow of a pipe sets ENOTTY");
    errno = 0;
    expect(tcflow(fds[0], 4) == -1 && errno == EINVAL,
           "tcflow rejects an unknown action before the ioctl");
    (void)close(fds[0]);
    (void)close(fds[1]);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-fd-use-without-check"
    errno = 0;
    expect(tcsetattr(-1, TCSANOW, &t) == -1 && errno == EBADF, "tcsetattr of fd -1 sets EBADF");
    errno = 0;
    expect(tcflow(-1, TCOON) == -1 && errno == EBADF, "tcflow of fd -1 sets EBADF");
#pragma GCC diagnostic pop
    /* PID 1 (QEMU) is in process group 0; a new group leader is in its own. */
    expect(getpgrp() >= 0, "getpgrp returns a process group");
    pid_t leader = fork();
    if (leader == 0)
        _exit(setpgid(0, 0) == 0 && getpgrp() == getpid() ? 0 : 1);
    int leader_status = -1;
    expect(leader > 0 && waitpid(leader, &leader_status, 0) == leader &&
           WIFEXITED(leader_status) && WEXITSTATUS(leader_status) == 0,
           "getpgrp names the group a child leads after setpgid(0, 0)");

    /* The QEMU test image (PID 1) has no devpts; pseudo-terminals are host-only. */
    if (getpid() == 1) {
        (void)printf("terminal: SKIP pseudo-terminal checks (PID 1 has no devpts)\n");
        return;
    }
    pid_t pid = fork();
    if (pid == 0)
        _exit(terminal_child());
    int status = -1;
    expect(pid > 0 && waitpid(pid, &status, 0) == pid, "terminal: reap the child");
    expect(WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "tcgetattr/tcsetattr/tcflow/tcgetpgrp/tcsetpgrp/getpgrp on a "
           "pseudo-terminal (exit code names the failed step)");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        (void)printf("terminal child status %d\n", status);
}

/* A child burns CPU until times() counts two ticks of its own; once waited for,
 * they appear in the parent's children times. */
static void test_times(void)
{
    struct tms before;
    struct tms after;
    clock_t start = times(&before);
    expect(start != -1 && before.tms_utime >= 0 && before.tms_stime >= 0,
           "times reports the caller's times");
    pid_t pid = fork();
    if (pid == 0) {
        struct tms own;
        for (long spin = 0; spin < 2000000000L; spin++) {
            if (times(&own) == -1)
                _exit(2);
            if (own.tms_utime + own.tms_stime >= 2)
                _exit(0);
        }
        _exit(1);
    }
    int status = -1;
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "times counts a child's CPU time");
    clock_t end = times(&after);
    expect(end >= start, "times' tick count does not go backwards");
    expect(after.tms_cutime + after.tms_cstime >=
           before.tms_cutime + before.tms_cstime + 2,
           "times adds a waited-for child's CPU time");
    expect(times(NULL) != -1, "times accepts a null buffer");
    errno = 0;
    expect(times((struct tms *)8) == -1 && errno == EFAULT, "times of a bad pointer sets EFAULT");
}

void test_paths(const char *binary)
{
    char *program = realpath(binary, NULL);
    if (!program || symlink(program, "r4-child") != 0) {
        free(program);
        expect(0, "resolve test program and link it into PATH");
        return;
    }
    char resolved[4096];
    expect(symlink("./r4-child", "r4-link") == 0 &&
           realpath(".//r4-link", resolved) == resolved && strcmp(resolved, program) == 0,
           "follow relative and absolute links");
    free(program);
    expect(realpath("r4-child/..", resolved) == NULL && errno == ENOTDIR,
           "non-directory before dot-dot");
    expect(symlink("r4-loop", "r4-loop") == 0 &&
           realpath("r4-loop", resolved) == NULL && errno == ELOOP, "bound link expansion");
    int fds[2], status;
    if (pipe2(fds, O_CLOEXEC) != 0)
        _exit(1);
    pid_t pid = fork();
    if (pid == 0) {
        char *args[] = {"r4-child", "r4-exec-child", NULL};
        if (setenv("PATH", "/missing:.", 1) != 0 || setenv("R4_CHILD", "ok", 1) != 0)
            _exit(2);
        int output = dup2(fds[1], 1);
        if (output < 0)
            _exit(2);
        execvp(args[0], args);
        _exit(close(output) == 0 ? 3 : 4);
    }
    char buf[4];
    expect(close(fds[1]) == 0 && pid > 0 && waitpid(pid, &status, 0) == pid &&
           WIFEXITED(status) && WEXITSTATUS(status) == 37 &&
           read(fds[0], buf, 4) == 4 && !memcmp(buf, "exec", 4),
           "PATH search, redirected child stdout, environment and exit status");
    expect(close(fds[0]) == 0 && unlink("r4-child") == 0 && unlink("r4-link") == 0 &&
           unlink("r4-loop") == 0, "clean up exec fixture");
    char *args[] = {"./r4-child", NULL};
    expect(execvp(args[0], args) == -1 && errno == ENOENT, "execvp missing explicit path");

    /* PATH search error and edge cases (#240). The child reports the execve
     * errno through a pipe; a successful exec is the r4-exec-child exit 37. */
    {
        static const char script[] = "not an executable format\n";
        int fd;

        fd = open("r4-noexec", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        expect(fd >= 0 && write(fd, script, sizeof script - 1) == (ssize_t)(sizeof script - 1) &&
               close(fd) == 0, "create non-executable PATH file");
        fd = open("r4-enoexec", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
        expect(fd >= 0 && write(fd, script, sizeof script - 1) == (ssize_t)(sizeof script - 1) &&
               close(fd) == 0 && chmod("r4-enoexec", 0755) == 0,
               "create executable file with an unknown format");
        (void)chmod("r4-noexec", 0644);
    }
    {
        struct exec_case {
            const char *what;
            int unset_path;
            const char *path;
            const char *file;
            const char *arg;
            int want_errno;
            int want_status;
            const char *want_out;
        } cases[3];
        char *prog = realpath(binary, NULL);

        if (prog == NULL) {
            expect(0, "resolve test program for execvp cases");
        } else {
            expect(symlink(prog, "r4-empty-child") == 0, "link empty PATH entry fixture");
            cases[0] = (struct exec_case){
                "execvp keeps EACCES across later PATH misses", 0, ".:/slop-no-such-dir",
                "r4-noexec", NULL, EACCES, 127, "",
            };
            cases[1] = (struct exec_case){
                "execvp returns ENOEXEC without invoking a shell", 0, ".",
                "r4-enoexec", NULL, ENOEXEC, 127, "",
            };
            cases[2] = (struct exec_case){
                "execvp empty PATH entry searches the current directory", 0, ":/slop-no-such-dir",
                "r4-empty-child", "r4-exec-child", 0, 37, "exec",
            };
            for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
                int outp[2], errp[2];
                int status = 0;
                int child_err = 0;
                char out[16];
                size_t used = 0;

                if (pipe2(outp, O_CLOEXEC) != 0) {
                    expect(0, "create execvp output pipe");
                    break;
                }
                if (pipe2(errp, O_CLOEXEC) != 0) {
                    (void)close(outp[0]);
                    (void)close(outp[1]);
                    expect(0, "create execvp error pipe");
                    break;
                }
                pid_t cpid = fork();
                if (cpid == 0) {
                    char *cargs[3] = {(char *)cases[c].file, (char *)cases[c].arg, NULL};
                    (void)close(outp[0]);
                    (void)close(errp[0]);
                    int output = dup2(outp[1], 1);
                    if (output < 0)
                        _exit(126);
                    (void)close(outp[1]);
                    if (setenv("R4_CHILD", "ok", 1) != 0)
                        _exit(close(output) == 0 ? 126 : 125);
                    if (cases[c].unset_path)
                        (void)unsetenv("PATH");
                    else if (setenv("PATH", cases[c].path, 1) != 0)
                        _exit(close(output) == 0 ? 126 : 125);
                    execvp(cargs[0], cargs);
                    child_err = errno;
                    if (write(errp[1], &child_err, sizeof child_err) !=
                        (ssize_t)sizeof child_err)
                        _exit(close(output) == 0 ? 124 : 125);
                    _exit(close(output) == 0 ? 127 : 125);
                }
                (void)close(outp[1]);
                (void)close(errp[1]);
                if (cpid > 0) {
                    ssize_t n;
                    while ((n = read(outp[0], out + used, sizeof out - used)) > 0)
                        used += (size_t)n;
                    (void)close(outp[0]);
                    int got_err = 0;
                    ssize_t e = read(errp[0], &got_err, sizeof got_err);
                    (void)close(errp[0]);
                    if (waitpid(cpid, &status, 0) != cpid)
                        status = 0;
                    expect(WIFEXITED(status) && WEXITSTATUS(status) == cases[c].want_status &&
                           (cases[c].want_errno == 0 ||
                            (e == (ssize_t)sizeof got_err && got_err == cases[c].want_errno)) &&
                           used == strlen(cases[c].want_out) &&
                           memcmp(out, cases[c].want_out, used) == 0, cases[c].what);
                } else {
                    (void)close(outp[0]);
                    (void)close(errp[0]);
                    expect(0, cases[c].what);
                }
            }

            /* Default PATH when PATH is unset: /bin:/usr/bin. On the host use sh;
             * in QEMU create /bin/r4-default-child linked to this program. */
            const char *default_file = "sh";
            char *sh_args[] = {"sh", "-c", "printf exec; exit 37", NULL};
            char *qemu_args[] = {"r4-default-child", "r4-exec-child", NULL};
            char **use_args = sh_args;
            int made_bin = 0;
            if (libc_test_is_init) {
                if (mkdir("/bin", 0755) == 0)
                    made_bin = 1;
                expect(symlink(program, "/bin/r4-default-child") == 0,
                       "link default PATH fixture into /bin");
                default_file = "r4-default-child";
                use_args = qemu_args;
            } else if (access("/bin/sh", X_OK) != 0 && access("/usr/bin/sh", X_OK) != 0) {
                default_file = NULL;
            }
            if (default_file != NULL) {
                int outp[2], errp[2];
                int status = 0;
                char out[16];
                size_t used = 0;

                int pipes_ok = pipe2(outp, O_CLOEXEC) == 0;
                if (pipes_ok && pipe2(errp, O_CLOEXEC) != 0) {
                    (void)close(outp[0]);
                    (void)close(outp[1]);
                    pipes_ok = 0;
                }
                expect(pipes_ok, "create default PATH pipes");
                if (!pipes_ok) {
                    free(prog);
                    return;
                }
                pid_t cpid = fork();
                if (cpid == 0) {
                    (void)close(outp[0]);
                    (void)close(errp[0]);
                    int output = dup2(outp[1], 1);
                    if (output < 0)
                        _exit(126);
                    (void)close(outp[1]);
                    if (setenv("R4_CHILD", "ok", 1) != 0 || unsetenv("PATH") != 0)
                        _exit(close(output) == 0 ? 126 : 125);
                    execvp(default_file, use_args);
                    int e = errno;
                    if (write(errp[1], &e, sizeof e) != (ssize_t)sizeof e)
                        _exit(close(output) == 0 ? 124 : 125);
                    _exit(close(output) == 0 ? 127 : 125);
                }
                (void)close(outp[1]);
                (void)close(errp[1]);
                ssize_t n;
                while ((n = read(outp[0], out + used, sizeof out - used)) > 0)
                    used += (size_t)n;
                (void)close(outp[0]);
                int got_err = 0;
                ssize_t e = read(errp[0], &got_err, sizeof got_err);
                (void)close(errp[0]);
                if (cpid > 0 && waitpid(cpid, &status, 0) != cpid)
                    status = 0;
                expect(cpid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 37 &&
                       e == 0 && used == 4 && memcmp(out, "exec", 4) == 0,
                       "execvp unset PATH uses the default /bin:/usr/bin");
            }
            if (made_bin) {
                (void)unlink("/bin/r4-default-child");
                (void)rmdir("/bin");
            }
            (void)unlink("r4-noexec");
            (void)unlink("r4-enoexec");
            (void)unlink("r4-empty-child");
            free(prog);
        }
    }
}

void test_process(void)
{
    test_times();
    test_terminal();
    test_fork_wait();
    test_wait_nohang_and_kill();
    test_exec_failure();
    test_dup2_and_setsid();
}
