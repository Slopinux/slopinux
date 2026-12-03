#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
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

int sh_run(char **argv, const char *path)
{
    if (argv[0][0] == '\0') {
        (void)fputs("slopsh: empty command name\n", stderr);
        return 127;
    }

    pid_t pid = fork();
    if (pid < 0) {
        (void)fprintf(stderr, "slopsh: fork: %s\n", strerror(errno));
        return 1;
    }
    if (pid == 0) {
        int error = exec_command(argv, path);
        (void)fprintf(stderr, "slopsh: %s: %s\n", argv[0], strerror(error));
        _exit(missing(error) ? 127 : 126);
    }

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
