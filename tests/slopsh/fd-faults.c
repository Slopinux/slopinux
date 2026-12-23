/* Linked only into the audited host test shell via ld --wrap. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int __real_close(int fd);
int __real_sh_dup(int from, int to);

int __wrap_close(int fd)
{
    int result = __real_close(fd);
    if (fd >= 10 && result == 0 && getenv("SLOPSH_TEST_CLOSE_ERROR") != NULL) {
        /* Linux releases the descriptor even when close reports an I/O error. */
        errno = EIO;
        return -1;
    }
    return result;
}

int __wrap_sh_dup(int from, int to)
{
    if (from >= 10 && to == 2 && getenv("SLOPSH_TEST_RESTORE_ERROR") != NULL) {
        errno = EBADF;
        return -1;
    }
    return __real_sh_dup(from, to);
}

pid_t __real_setsid(void);

/* The completion hook's helper cannot leave the shell's session (D-137). */
pid_t __wrap_setsid(void)
{
    if (getenv("SLOPSH_TEST_SETSID_ERROR") != NULL) {
        errno = EPERM;
        return -1;
    }
    return __real_setsid();
}

pid_t __real_fork(void);

pid_t __wrap_fork(void)
{
    if (getenv("SLOPSH_TEST_FORK_ERROR") != NULL) {
        errno = EAGAIN;
        return -1;
    }
    return __real_fork();
}

int __real_flock(int fd, int operation);

/* "EINTR": the first two calls are interrupted; anything else: every call fails. */
int __wrap_flock(int fd, int operation)
{
    static int interrupted;
    const char *fault = getenv("SLOPSH_TEST_FLOCK_ERROR");
    if (fault != NULL && strcmp(fault, "EINTR") != 0) {
        errno = EIO;
        return -1;
    }
    if (fault != NULL && interrupted < 2) {
        interrupted++;
        errno = EINTR;
        return -1;
    }
    return __real_flock(fd, operation);
}

int __real_ioctl(int fd, unsigned long request, void *arg);

int __wrap_ioctl(int fd, unsigned long request, void *arg)
{
    if (request == TIOCGWINSZ && getenv("SLOPSH_TEST_WINSIZE_ERROR") != NULL) {
        errno = ENOTTY;
        return -1;
    }
    return __real_ioctl(fd, request, arg);
}
