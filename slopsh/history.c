#include "editor.h"

#include "slop_syscall.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* A snapshot of NUL-delimited commands preserves embedded physical newlines. */
enum { HISTORY_BYTES = 256 * 1024, PATH_SIZE = 4096 };
enum { SYS_FLOCK = 73, LOCK_EXCLUSIVE = 2 }; /* Linux x86_64 flock(2) ABI */

static int private_file(int fd, struct stat *info)
{
    return fstat(fd, info) == 0 && S_ISREG(info->st_mode) &&
        (info->st_mode & 07777) == 0600 && info->st_uid == getuid() && info->st_nlink == 1;
}

/* Missing is an empty history; unsafe, oversized or malformed files are left alone. */
static int read_snapshot(const char *path, char *bytes)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
    if (fd < 0)
        return errno == ENOENT ? 0 : -1;
    struct stat info;
    int length = -1;
    if (private_file(fd, &info) && info.st_size >= 0 && info.st_size <= HISTORY_BYTES) {
        length = 0;
        while (length < info.st_size) {
            ssize_t n = read(fd, bytes + length, (size_t)(info.st_size - length));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                length = -1;
                break;
            }
            length += (int)n;
        }
        if (length > 0 && bytes[length - 1] != '\0')
            length = -1;
    }
    return close(fd) < 0 ? -1 : length;
}

static void remember(struct sh_history *history, const char *text)
{
    char *copy = strdup(text);
    if (copy == NULL)
        return;
    if (history->count == SH_HISTORY_MAX) {
        free(history->entries[0]);
        memmove(history->entries, history->entries + 1,
                (SH_HISTORY_MAX - 1) * sizeof *history->entries);
        history->count--;
    }
    history->entries[history->count++] = copy;
}

void sh_history_init(struct sh_history *history, const struct sh_state *shell)
{
    const char *home = sh_getvar(shell, "HOME");
    struct stat info;
    if (home == NULL || home[0] != '/' || stat(home, &info) < 0 ||
        !S_ISDIR(info.st_mode) || info.st_uid != getuid() || (info.st_mode & 0022) != 0)
        return;
    int n = snprintf(history->path, sizeof history->path, "%s/.slopsh_history", home);
    if (n < 0 || (size_t)n >= sizeof history->path) {
        history->path[0] = '\0';
        return;
    }
    char *bytes = malloc(HISTORY_BYTES);
    if (bytes == NULL)
        return;
    int length = read_snapshot(history->path, bytes);
    for (int i = 0; i < length;) {
        size_t size = strlen(bytes + i);
        if (size != 0 && size <= SH_INPUT_MAX)
            remember(history, bytes + i);
        i += (int)size + 1;
    }
    free(bytes);
}

static int write_all(int fd, const char *bytes, size_t length)
{
    while (length != 0) {
        ssize_t n = write(fd, bytes, length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        bytes += n;
        length -= (size_t)n;
    }
    return 0;
}

static void replace_snapshot(const char *path, const char *bytes, size_t length,
                             const char *text, size_t size)
{
    char temp[PATH_SIZE];
    int n = snprintf(temp, sizeof temp, "%s.%ld.tmp", path, (long)getpid());
    if (n < 0 || (size_t)n >= sizeof temp)
        return;
    int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    struct stat info;
    int ok = private_file(fd, &info) && write_all(fd, bytes, length) == 0 &&
        write_all(fd, text, size) == 0;
    if (close(fd) < 0)
        ok = 0;
    if (!ok || rename(temp, path) < 0) {
        if (unlink(temp) < 0 && errno != ENOENT)
            (void)fprintf(stderr, "slopsh: history: %s\n", strerror(errno));
    }
}

static void save_locked(const char *path, const char *text)
{
    char *bytes = malloc(HISTORY_BYTES);
    if (bytes == NULL)
        return;
    int length = read_snapshot(path, bytes);
    if (length >= 0) {
        size_t count = 0;
        size_t start = 0;
        const char *last = "";
        for (size_t i = 0; i < (size_t)length; i += strlen(bytes + i) + 1) {
            last = bytes + i;
            count++;
        }
        size_t size = strlen(text) + 1;
        while (count >= SH_HISTORY_MAX || (size_t)length - start + size > HISTORY_BYTES) {
            start += strlen(bytes + start) + 1;
            count--;
        }
        if (strcmp(last, text) != 0)
            replace_snapshot(path, bytes + start, (size_t)length - start, text, size);
    }
    free(bytes);
}

void sh_history_add(struct sh_history *history, const char *text)
{
    const char *nonblank = text;
    while (*nonblank != '\0' && strchr(" \t\n", *nonblank) != NULL)
        nonblank++;
    if (sh_option(SH_OPT_NOLOG) || *nonblank == '\0')
        return;
    if (history->count != 0 && strcmp(history->entries[history->count - 1], text) == 0)
        return;
    remember(history, text);
    if (history->path[0] == '\0')
        return;

    /* A separate, stable lock serializes read/merge/rename across sessions. */
    char lock[PATH_SIZE];
    int n = snprintf(lock, sizeof lock, "%s.lock", history->path);
    if (n < 0 || (size_t)n >= sizeof lock)
        return;
    int fd = open(lock, O_RDONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY,
                  0600);
    if (fd < 0)
        return;
    struct stat info;
    if (private_file(fd, &info)) {
        long result;
        do {
            result = slop_syscall2(SYS_FLOCK, fd, LOCK_EXCLUSIVE);
        } while (result == -EINTR);
        if (result == 0)
            save_locked(history->path, text);
    }
    if (close(fd) < 0)
        (void)fprintf(stderr, "slopsh: history: %s\n", strerror(errno));
}

void sh_history_free(struct sh_history *history)
{
    for (size_t i = 0; i < history->count; i++)
        free(history->entries[i]);
}
