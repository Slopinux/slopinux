/*
 * Writing resolv.conf for `slopnet up` and `slopnet dhcp` (Stage 9 #6).
 *
 * The file is replaced, never edited in place: the new text goes to PATH.slopnet,
 * which is synced and then renamed over PATH, so a reader sees the old file or the
 * new one. The directory is synced after the rename, so once the call has returned
 * 0 the new file also survives a crash (D-086).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "slopnet.h"

#define TMP_SUFFIX ".slopnet"
#define TMP_PATH_MAX 256
/* The comment line and more nameserver lines than any caller has (3). */
#define TEXT_MAX 512

/* Write all of buf, going on after EINTR and short writes. 0 or a negative errno. */
static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -errno;
        if (n == 0)
            return -EIO;
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

/* slopnet.h. A name without a slash is in "."; "/x" keeps its slash as "/". */
int net_resolv_dir(const char *path, char *dir, size_t size)
{
    const char *slash = strrchr(path, '/');
    const char *from = slash == NULL ? "." : path;
    size_t len = slash == NULL || slash == path ? 1 : (size_t)(slash - path);

    if (len >= size)
        return -ENAMETOOLONG;
    memcpy(dir, from, len);
    dir[len] = '\0';
    return 0;
}

/* fsync a directory, so that a rename in it is on disk. 0 or a negative errno. */
static int sync_dir(const char *dir)
{
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int ret = 0;

    if (fd < 0)
        return -errno;
    if (fsync(fd) < 0)
        ret = -errno;
    if (close(fd) < 0 && ret == 0)
        ret = -errno;
    return ret;
}

int net_write_resolv_file(const char *path, const struct slop_addr *ns, int count)
{
    char tmp[TMP_PATH_MAX];
    char dir[TMP_PATH_MAX];
    char buf[TEXT_MAX];
    char text[INET6_ADDRSTRLEN];
    size_t len;
    int n;
    int fd;
    int ret;

    n = snprintf(tmp, sizeof tmp, "%s" TMP_SUFFIX, path);
    if (n < 0 || (size_t)n >= sizeof tmp)
        return -ENAMETOOLONG;
    /* Worked out before anything changes, so it cannot fail after the rename. */
    ret = net_resolv_dir(path, dir, sizeof dir);
    if (ret < 0)
        return ret;
    n = snprintf(buf, sizeof buf, "# Written by slopnet\n");
    if (n < 0 || (size_t)n >= sizeof buf)
        return -EINVAL;
    len = (size_t)n;
    for (int i = 0; i < count; i++) {
        n = snprintf(buf + len, sizeof buf - len, "nameserver %s\n",
                     net_addr_text(&ns[i], text));
        if (n < 0 || (size_t)n >= sizeof buf - len)
            return -EINVAL;
        len += (size_t)n;
    }
    /* A file left by an interrupted run, or anything else put there. */
    if (unlink(tmp) < 0 && errno != ENOENT)
        return -errno;
    /* The mode is given at creation, so the file is never writable by group or
     * others, whatever the caller's umask and even before the rename; a descriptor
     * opened in between could otherwise write to resolv.conf later. O_EXCL and
     * O_NOFOLLOW: a new file of our own, never one that somebody else made. */
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0)
        return -errno;
    /* A stricter umask must not hide the file from ordinary users either. */
    ret = fchmod(fd, 0644) < 0 ? -errno : write_all(fd, buf, len);
    /* On disk before the rename: a crash must not leave an empty resolv.conf. */
    if (ret == 0 && fsync(fd) < 0)
        ret = -errno;
    if (close(fd) < 0 && ret == 0)
        ret = -errno;
    if (ret == 0 && rename(tmp, path) < 0)
        ret = -errno;
    if (ret < 0) {
        (void)unlink(tmp);
        return ret;
    }
    /* The rename is on disk only once the directory is. If this fails, the new file
     * is already in place for readers and PATH.slopnet is gone (so nothing is
     * removed: that name may already be another run's), but a crash could still
     * bring back the old file; the caller gets the error as a failed write. */
    return sync_dir(dir);
}

int net_write_resolv(const struct slop_addr *ns, int count)
{
    return net_write_resolv_file(NET_RESOLV_CONF, ns, count);
}
