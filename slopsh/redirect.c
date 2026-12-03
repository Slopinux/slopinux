#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { UNCHANGED = -2, CLOSED = -1 };

int sh_save_fds(const struct sh_redirect *redirects, size_t count,
                struct sh_saved_fd saved[SH_FD_MAX + 1])
{
    for (int fd = 0; fd <= SH_FD_MAX; fd++)
        saved[fd].backup = UNCHANGED;
    for (size_t i = 0; i < count; i++) {
        int fd = redirects[i].fd;
        if (saved[fd].backup != UNCHANGED)
            continue;
        int flags = fcntl(fd, F_GETFD);
        if (flags < 0 && errno == EBADF) {
            saved[fd].backup = CLOSED;
            continue;
        }
        if (flags < 0)
            goto failed;
        int backup = fcntl(fd, F_DUPFD_CLOEXEC, SH_FD_MAX + 1);
        if (backup < 0)
            goto failed;
        saved[fd] = (struct sh_saved_fd){.backup = backup, .flags = flags};
    }
    return 0;

failed:
    (void)fprintf(stderr, "slopsh: save redirected descriptors: %s\n", strerror(errno));
    for (int fd = 0; fd <= SH_FD_MAX; fd++) {
        if (saved[fd].backup >= 0)
            (void)sh_close(saved[fd].backup);
    }
    return -1;
}

int sh_restore_fds(struct sh_saved_fd saved[SH_FD_MAX + 1])
{
    int failed = 0;

    for (int fd = 0; fd <= SH_FD_MAX; fd++) {
        int backup = saved[fd].backup;
        if (backup == CLOSED) {
            if (close(fd) < 0 && errno != EBADF) {
                (void)fprintf(stderr, "slopsh: restore closed fd %d: %s\n",
                              fd, strerror(errno));
                failed = 1;
            }
        } else if (backup >= 0) {
            if (sh_dup(backup, fd) < 0 || fcntl(fd, F_SETFD, saved[fd].flags) < 0) {
                (void)fprintf(stderr, "slopsh: restore fd %d: %s\n", fd, strerror(errno));
                failed = 1;
            }
            if (sh_close(backup) < 0)
                failed = 1;
        }
    }
    return failed ? -1 : 0;
}

static int redirect_dup(const struct sh_redirect *redirect, const char *operand)
{
    if (strcmp(operand, "-") == 0) {
        if (close(redirect->fd) == 0 || errno == EBADF)
            return 0;
        return -1;
    }
    int source = sh_fd_number(operand, strlen(operand));
    if (source < 0) {
        errno = EINVAL;
        return -1;
    }
    int flags = fcntl(source, F_GETFL);
    if (flags < 0)
        return -1;
    int unusable = redirect->op == SH_DUP_IN ? O_WRONLY : O_RDONLY;
    if ((flags & O_ACCMODE) == unusable) {
        errno = EBADF;
        return -1;
    }
    return sh_dup(source, redirect->fd);
}

static int redirect_file(const struct sh_redirect *redirect, const char *operand)
{
    int flags = O_CLOEXEC | O_RDONLY;
    if (redirect->op != SH_READ) {
        flags = O_CLOEXEC | O_WRONLY | O_CREAT |
            (redirect->op == SH_APPEND ? O_APPEND : O_TRUNC);
    }
    /* As with standard Unix shells, new output files are subject to the umask. */
    int fd = open(operand, flags, (mode_t)0666);
    if (fd < 0)
        return -1;
    int result = sh_dup(fd, redirect->fd);
    int saved = errno;
    if ((fd != redirect->fd || result < 0) && sh_close(fd) < 0 && result >= 0)
        return -1;
    errno = saved;
    return result;
}

int sh_apply_redirect(const struct sh_redirect *redirect, const char *operand)
{
    int result = redirect->op == SH_DUP_IN || redirect->op == SH_DUP_OUT
        ? redirect_dup(redirect, operand)
        : redirect_file(redirect, operand);
    if (result < 0)
        (void)fprintf(stderr, "slopsh: redirect fd %d (%s): %s\n",
                      redirect->fd, operand, strerror(errno));
    return result;
}
