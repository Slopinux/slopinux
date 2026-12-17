#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "env.h"
#include "mutex.h"

#define PATH_BYTES 4096

/* Use one environment for the search and the new image. No allocation
 * between fork and exec. Never treat a too-long component as an empty one. */
static int search(const char *file, char *const argv[])
{
    if (strchr(file, '/')) {
        execve(file, argv, environ);
        return errno;
    }
    size_t n = strlen(file);
    if (n == 0)
        return ENOENT;
    if (n >= PATH_BYTES)
        return ENAMETOOLONG;
    const char *path = slop_getenv_locked("PATH");
    if (!path)
        path = "/bin:/usr/bin";
    int error = ENOENT;
    for (;;) {
        char candidate[PATH_BYTES];
        const char *end = strchr(path, ':');
        size_t len = end ? (size_t)(end - path) : strlen(path);
        if (len == 0 || len < PATH_BYTES - n - 1) {
            memcpy(candidate, path, len);
            if (len)
                candidate[len++] = '/';
            memcpy(candidate + len, file, n + 1);
            execve(candidate, argv, environ);
            if (errno == EACCES)
                error = EACCES;
            else if (errno != ENOENT && errno != ENOTDIR)
                return errno;
        } else if (error != EACCES) {
            error = ENAMETOOLONG;
        }
        if (!end)
            return error;
        path = end + 1;
    }
}

int execvp(const char *file, char *const argv[])
{
    if (!file || !argv) {
        errno = EINVAL;
        return -1;
    }
    slop_mutex_lock(&slop_env_mutex);
    int error = search(file, argv);
    slop_mutex_unlock(&slop_env_mutex);
    errno = error;
    return -1;
}

struct paths {
    char absolute[PATH_BYTES], pending[PATH_BYTES], target[PATH_BYTES];
};

/* Resolve links before interpreting subsequent "..". Keep the slash in
 * the pending suffix so even a trailing slash requires a directory. */
static int canonical(const char *path, struct paths *work)
{
    char *out = work->absolute, *rest = work->pending;
    if (!*path)
        return ENOENT;
    size_t n = strlen(path);
    if (n >= PATH_BYTES)
        return ENAMETOOLONG;
    memcpy(rest, path, n + 1);
    if (*path == '/')
        strcpy(out, "/");
    else if (!getcwd(out, PATH_BYTES))
        return errno == ERANGE ? ENAMETOOLONG : errno;
    if (*out != '/')
        return ENOENT;
    size_t used = strlen(out);
    int links = 0;
    for (;;) {
        while (*rest == '/')
            rest++;
        if (!*rest)
            return 0;
        char *part = rest;
        while (*rest && *rest != '/')
            rest++;
        size_t len = rest - part;
        if (len == 1 && part[0] == '.')
            continue;
        if (len == 2 && part[0] == '.' && part[1] == '.') {
            while (used > 1 && out[used - 1] != '/')
                used--;
            if (used > 1)
                used--;
            out[used] = 0;
            continue;
        }
        size_t parent = used;
        if (used > 1) {
            if (used >= PATH_BYTES - 1)
                return ENAMETOOLONG;
            out[used++] = '/';
        }
        if (len >= PATH_BYTES - used)
            return ENAMETOOLONG;
        memcpy(out + used, part, len);
        used += len;
        out[used] = 0;
        struct stat st;
        if (lstat(out, &st) < 0)
            return errno;
        if (!S_ISLNK(st.st_mode)) {
            if (*rest && !S_ISDIR(st.st_mode))
                return ENOTDIR;
            continue;
        }
        if (++links > 40)
            return ELOOP;
        ssize_t got = readlink(out, work->target, PATH_BYTES);
        if (got < 0)
            return errno;
        size_t suffix = strlen(rest);
        if ((size_t)got >= PATH_BYTES - suffix)
            return ENAMETOOLONG;
        used = *work->target == '/' ? 1 : parent;
        out[used] = 0;
        memmove(work->pending + got, rest, suffix + 1);
        rest = work->pending;
        memcpy(rest, work->target, got);
    }
}

char *realpath(const char *path, char *resolved)
{
    if (!path) {
        errno = EINVAL;
        return NULL;
    }
    struct paths *work = malloc(sizeof *work);
    if (!work)
        return NULL;
    int error = canonical(path, work);
    if (!error) {
        resolved = resolved ? strcpy(resolved, work->absolute) : strdup(work->absolute);
        if (!resolved)
            error = ENOMEM;
    }
    free(work);
    if (error)
        errno = error;
    return error ? NULL : resolved;
}
