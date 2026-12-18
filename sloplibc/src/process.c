/*
 * Process control: fork, execve, wait4/waitpid, pipes, descriptor duplication and
 * session/process-group setup (D-019), and process times. Thin wrappers over the
 * x86_64 syscalls.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <unistd.h>

#include "mutex.h"
#include "slop_syscall.h"

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

pid_t fork(void)
{
    long ret;
    slop_before_fork();
    ret = slop_syscall0(SLOP_SYS_fork);
    /* Each process unlocks its own copy, including the parent's failure path. */
    slop_after_fork(ret == 0);
    return (pid_t)result(ret);
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    return (int)result(slop_syscall3(SLOP_SYS_execve, (long)path, (long)argv,
                                    (long)envp));
}

pid_t wait4(pid_t pid, int *status, int options, void *rusage)
{
    return (pid_t)result(slop_syscall4(SLOP_SYS_wait4, (long)pid, (long)status,
                                       (long)options, (long)rusage));
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    return wait4(pid, status, options, NULL);
}

int dup2(int oldfd, int newfd)
{
    return (int)result(slop_syscall2(SLOP_SYS_dup2, (long)oldfd, (long)newfd));
}

int pipe2(int pipefd[2], int flags)
{
    return (int)result(slop_syscall2(SLOP_SYS_pipe2, (long)pipefd, (long)flags));
}

int pipe(int pipefd[2])
{
    return pipe2(pipefd, 0);
}

pid_t setsid(void)
{
    return (pid_t)result(slop_syscall0(SLOP_SYS_setsid));
}

/* Hang up the caller's controlling terminal (Linux, CAP_SYS_TTY_CONFIG). */
int vhangup(void)
{
    return (int)result(slop_syscall0(SLOP_SYS_vhangup));
}

pid_t getpgrp(void)
{
    return (pid_t)slop_syscall0(SLOP_SYS_getpgrp);    /* cannot fail */
}

/* The tick count is not expected near the top of the unsigned range, where the
 * kernel's value would look like an error code. */
clock_t times(struct tms *buffer)
{
    return (clock_t)result(slop_syscall1(SLOP_SYS_times, (long)buffer));
}

int setpgid(pid_t pid, pid_t pgid)
{
    return (int)result(slop_syscall2(SLOP_SYS_setpgid, (long)pid, (long)pgid));
}
