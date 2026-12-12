/* Linked only into the audited host test shell via ld --wrap. */
#include <errno.h>
#include <stdlib.h>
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
