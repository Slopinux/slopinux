#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int missing(int error)
{
    return error == ENOENT || error == ENOTDIR;
}

static int exec_command(char **argv, const char *path)
{
    char file[4096];                    /* Linux pathname limit, including NUL */
    size_t name_length = strlen(argv[0]);
    int saved_error = ENOENT;

    sh_signals_exec();                 /* the command gets the startup signal mask */

    if (strchr(argv[0], '/') != NULL) {
        execve(argv[0], argv, environ);
        return errno;
    }

    for (;;) {
        const char *end = strchr(path, ':');
        size_t length = end == NULL ? strlen(path) : (size_t)(end - path);
        size_t prefix = length + (length != 0);

        if (prefix >= sizeof file || name_length >= sizeof file - prefix) {
            if (saved_error == ENOENT)
                saved_error = ENAMETOOLONG;
        } else {
            if (length != 0) {
                memcpy(file, path, length);
                file[length] = '/';
            }
            memcpy(file + prefix, argv[0], name_length + 1);
            execve(file, argv, environ);
            if (errno == EACCES)
                saved_error = errno;
            else if (!missing(errno))
                return errno;
        }
        if (end == NULL)
            return saved_error;
        path = end + 1;
    }
}

static int usable(const char *file, int mode)
{
    struct stat info;
    return stat(file, &info) == 0 && S_ISREG(info.st_mode) && access(file, mode) == 0;
}

/* With X_OK, finds what sh_exec would run for `name`; with R_OK, the file `.`
 * reads. 0 when found, with its path name in `file`. */
int sh_find_file(const char *name, const char *path, int mode, char *file, size_t size)
{
    size_t name_length = strlen(name);

    if (strchr(name, '/') != NULL) {
        if (name_length >= size || !usable(name, mode))
            return -1;
        memcpy(file, name, name_length + 1);
        return 0;
    }
    for (;;) {
        const char *end = strchr(path, ':');
        size_t length = end == NULL ? strlen(path) : (size_t)(end - path);
        size_t prefix = length + (length != 0);

        if (prefix < size && name_length < size - prefix) {
            if (length != 0) {
                memcpy(file, path, length);
                file[length] = '/';
            }
            memcpy(file + prefix, name, name_length + 1);
            if (usable(file, mode))
                return 0;
        }
        if (end == NULL)
            return -1;
        path = end + 1;
    }
}

int sh_exec(char **argv, const char *path)
{
    if (argv[0][0] == '\0') {
        (void)fputs("slopsh: empty command name\n", stderr);
        return 127;
    }

    int error = exec_command(argv, path);
    (void)fprintf(stderr, "slopsh: %s: %s\n", argv[0], strerror(error));
    return missing(error) ? 127 : 126;
}

int sh_wait(pid_t pid)
{
    int status;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0) {
        (void)fprintf(stderr, "slopsh: waitpid: %s\n", strerror(errno));
        return 1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return 128 + WTERMSIG(status);
}

int sh_close(int fd)
{
    if (close(fd) == 0)
        return 0;
    int error = errno;
    (void)fprintf(stderr, "slopsh: close %d: %s\n", fd, strerror(error));
    errno = error;
    return -1;
}

/* Takes ownership of fd on entry, including on failure. */
int sh_move_fd(int fd, int minimum)
{
    if (fd >= minimum)
        return fd;
    int moved = fcntl(fd, F_DUPFD_CLOEXEC, minimum);
    int saved = errno;
    if (sh_close(fd) < 0 && moved >= 0) {
        saved = errno;
        (void)sh_close(moved);
        moved = -1;
    }
    errno = saved;
    return moved;
}

int sh_pipe(int pipefd[2])
{
    if (pipe2(pipefd, O_CLOEXEC) < 0)
        return -1;
    pipefd[0] = sh_move_fd(pipefd[0], 3);
    if (pipefd[0] < 0) {
        int error = errno;
        (void)sh_close(pipefd[1]);
        errno = error;
        return -1;
    }
    pipefd[1] = sh_move_fd(pipefd[1], 3);
    if (pipefd[1] < 0) {
        int error = errno;
        (void)sh_close(pipefd[0]);
        errno = error;
        return -1;
    }
    return 0;
}

int sh_dup(int from, int to)
{
    int result;
    do {
        if (from == to)
            result = fcntl(from, F_SETFD, 0);
        else
            result = dup2(from, to);
    } while (result < 0 && errno == EINTR);
    if (from == to && result == 0)
        return to;
    return result;
}
