#include "shell.h"

#include "slop_syscall.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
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

static void report_restore_error(int diagnostic_fd, int fd, int error, int fatal)
{
    char message[160];
    int length = snprintf(message, sizeof message, fatal
        ? "slopsh: cannot restore standard fd %d; exiting: %s\n"
        : "slopsh: restore fd %d: %s\n", fd, strerror(error));
    if (length <= 0 || (size_t)length >= sizeof message)
        return;
    for (size_t offset = 0; offset < (size_t)length;) {
        ssize_t written = write(diagnostic_fd, message + offset, (size_t)length - offset);
        if (written > 0)
            offset += (size_t)written;
        else if (written == 0 || errno != EINTR)
            break;
    }
}

/* Keeps the new descriptors: only the backups are closed. */
void sh_discard_fds(const struct sh_saved_fd saved[SH_FD_MAX + 1])
{
    for (int fd = 0; fd <= SH_FD_MAX; fd++) {
        if (saved[fd].backup >= 0)
            (void)sh_close(saved[fd].backup);
    }
}

enum sh_fd_restore sh_restore_fds(const struct sh_saved_fd saved[SH_FD_MAX + 1])
{
    enum sh_fd_restore result = SH_FDS_RESTORED;
    int diagnostic_fd = saved[2].backup >= 0 ? saved[2].backup : 2;

    for (int fd = 0; fd <= SH_FD_MAX; fd++) {
        int backup = saved[fd].backup;
        if (backup == CLOSED) {
            if (close(fd) < 0 && errno != EBADF) {
                /* On Linux a close error still releases the descriptor. */
                report_restore_error(diagnostic_fd, fd, errno, 0);
                if (result == SH_FDS_RESTORED)
                    result = SH_FDS_CLEANUP_ERROR;
            }
        } else if (backup >= 0 &&
                   (sh_dup(backup, fd) < 0 || fcntl(fd, F_SETFD, saved[fd].flags) < 0)) {
            report_restore_error(diagnostic_fd, fd, errno, fd <= 2);
            if (fd <= 2)
                result = SH_FDS_STANDARD_LOST;
            else if (result == SH_FDS_RESTORED)
                result = SH_FDS_CLEANUP_ERROR;
        }
    }
    for (int fd = 0; fd <= SH_FD_MAX; fd++) {
        if (saved[fd].backup >= 0 && sh_close(saved[fd].backup) < 0 &&
            result == SH_FDS_RESTORED)
            result = SH_FDS_CLEANUP_ERROR;
    }
    return result;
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

/*
 * `>` with `set -C` (XCU 2.7.2): fails if the file exists and is a regular file.
 * A new file is created exclusively; an existing one is opened without truncation
 * and accepted only if it is not a regular file (a device such as /dev/null).
 */
static int open_noclobber(const char *operand)
{
    int fd = open(operand, O_CLOEXEC | O_WRONLY | O_CREAT | O_EXCL, (mode_t)0666);
    if (fd >= 0 || errno != EEXIST)
        return fd;
    fd = open(operand, O_CLOEXEC | O_WRONLY);
    if (fd < 0)
        return -1;
    struct stat info;
    int error = fstat(fd, &info) < 0 ? errno : S_ISREG(info.st_mode) ? EEXIST : 0;
    if (error != 0) {
        (void)sh_close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

static int redirect_file(const struct sh_redirect *redirect, const char *operand)
{
    int flags = O_CLOEXEC | O_RDONLY;
    if (redirect->op != SH_READ) {
        flags = O_CLOEXEC | O_WRONLY | O_CREAT |
            (redirect->op == SH_APPEND ? O_APPEND : O_TRUNC);
    }
    /* As with standard Unix shells, new output files are subject to the umask. */
    int fd = redirect->op == SH_WRITE && sh_option(SH_OPT_NOCLOBBER)
        ? open_noclobber(operand) : open(operand, flags, (mode_t)0666);
    if (fd < 0)
        return -1;
    int result = sh_dup(fd, redirect->fd);
    int saved = errno;
    if ((fd != redirect->fd || result < 0) && sh_close(fd) < 0 && result >= 0)
        return -1;
    errno = saved;
    return result;
}

/* Linux x86_64 memfd_create(2); MFD_CLOEXEC. */
#define X86_64_SYS_MEMFD_CREATE 319L
#define X86_64_MFD_CLOEXEC 1L

/* The body goes into an anonymous memory file: no helper process, no pipe
 * capacity limit, and the reader can seek like a regular file. */
static int redirect_heredoc(const struct sh_redirect *redirect, const char *body,
                            size_t length)
{
    long fd = slop_syscall2(X86_64_SYS_MEMFD_CREATE, (long)"slopsh-here-document",
                            X86_64_MFD_CLOEXEC);
    if (fd < 0) {
        errno = (int)-fd;
        return -1;
    }
    int memory = sh_move_fd((int)fd, SH_FD_MAX + 1);
    if (memory < 0)
        return -1;
    for (size_t offset = 0; offset < length;) {
        ssize_t written = write(memory, body + offset, length - offset);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            int error = written < 0 ? errno : EIO;
            (void)sh_close(memory);
            errno = error;
            return -1;
        }
        offset += (size_t)written;
    }
    int result = lseek(memory, 0, SEEK_SET) < 0 ? -1 : sh_dup(memory, redirect->fd);
    int error = errno;
    if (sh_close(memory) < 0 && result >= 0)
        return -1;
    errno = error;
    return result;
}

int sh_apply_redirect(const struct sh_redirect *redirect, const char *operand,
                      size_t length)
{
    int result;
    if (redirect->op == SH_HEREDOC)
        result = redirect_heredoc(redirect, operand, length);
    else if (redirect->op == SH_DUP_IN || redirect->op == SH_DUP_OUT)
        result = redirect_dup(redirect, operand);
    else
        result = redirect_file(redirect, operand);
    if (result < 0)
        (void)fprintf(stderr, "slopsh: redirect fd %d (%s): %s\n", redirect->fd,
                      redirect->op == SH_HEREDOC ? "here-document" : operand,
                      strerror(errno));
    return result;
}
