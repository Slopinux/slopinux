/*
 * Paths below the installation root, resolved one component at a time without
 * following symlinks (docs/SLOPPKG.md §7). Package paths are validated before they
 * get here (sp_path_problem), so components are short and never "." or "..".
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

int sp_tree_parent(int rootfd, const char *path, const char **base)
{
    char component[SP_COMPONENT_MAX + 1];
    const char *p = path;
    int fd = openat(rootfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd < 0)
        return -1;
    for (;;) {
        const char *slash = strchr(p, '/');
        size_t len;
        int next;

        if (slash == NULL) {
            *base = p;
            return fd;
        }
        len = (size_t)(slash - p);
        if (len == 0 || len > SP_COMPONENT_MAX) {
            (void)close(fd);
            errno = EINVAL;
            return -1;
        }
        memcpy(component, p, len);
        component[len] = '\0';
        next = openat(fd, component, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        (void)close(fd);
        if (next < 0)
            return -1;
        fd = next;
        p = slash + 1;
    }
}

int sp_tree_lstat(int rootfd, const char *path, struct stat *st)
{
    const char *base;
    int fd = sp_tree_parent(rootfd, path, &base);
    int rc, saved;

    if (fd < 0)
        return -1;
    rc = fstatat(fd, base, st, AT_SYMLINK_NOFOLLOW);
    saved = errno;
    (void)close(fd);
    errno = saved;
    return rc;
}

int sp_tree_hash(int rootfd, const char *path, unsigned char out[32])
{
    const char *base;
    slop_sha256_ctx ctx;
    struct stat st;
    int dir = sp_tree_parent(rootfd, path, &base);
    int fd;

    if (dir < 0)
        return -1;
    fd = openat(dir, base, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    (void)close(dir);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(fd);
        errno = EINVAL;
        return -1;
    }
    slop_sha256_init(&ctx);
    for (;;) {
        unsigned char chunk[65536];
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            (void)close(fd);
            return -1;
        }
        if (n == 0)
            break;
        slop_sha256_update(&ctx, chunk, (size_t)n);
    }
    (void)close(fd);
    slop_sha256_final(&ctx, out);
    return 0;
}

int sp_tree_open_dir(int dirfd, const char *relpath, int create, char *err)
{
    char component[SP_COMPONENT_MAX + 1];
    const char *p = relpath;
    int fd = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd < 0) {
        sp_err(err, "%s: %s", relpath, strerror(errno));
        return -1;
    }
    while (*p != '\0') {
        const char *slash = strchr(p, '/');
        size_t len = slash != NULL ? (size_t)(slash - p) : strlen(p);
        int next;

        if (len == 0 || len > SP_COMPONENT_MAX) {
            sp_err(err, "%s: bad path", relpath);
            (void)close(fd);
            return -1;
        }
        memcpy(component, p, len);
        component[len] = '\0';
        next = openat(fd, component, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0 && errno == ENOENT && create) {
            if (mkdirat(fd, component, 0755) != 0 && errno != EEXIST) {
                sp_err(err, "%s: %s", relpath, strerror(errno));
                (void)close(fd);
                return -1;
            }
            (void)sp_fsync_dir(fd);
            next = openat(fd, component, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        }
        if (next < 0) {
            int saved = errno;

            sp_err(err, "%s: %s", relpath,
                   saved == ELOOP || saved == ENOTDIR ? "a component is not a directory"
                                                      : strerror(saved));
            (void)close(fd);
            errno = saved;
            return -1;
        }
        (void)close(fd);
        fd = next;
        p += len;
        if (*p == '/')
            p++;
    }
    return fd;
}
