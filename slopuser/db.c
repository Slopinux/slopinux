/*
 * Identity database writer for slopuser and passwd (Stage 6 #3, #5b).
 *
 * Reads /etc/passwd, /etc/group and /etc/shadow into bounded buffers, edits them and
 * replaces each file atomically under an flock. The editing helpers here are
 * deliberately small: they split the same colon-separated formats the libc parser
 * accepts. Before a new passwd, group or shadow file is published, the complete new
 * contents are validated with the libc lookups' own parser, so the only supported
 * writer can never publish a file the readers reject (D-NEW-C2). Every edited file is
 * written with a fixed mode (0644/0644/0600) through a temporary file in the same
 * directory, fsync, rename and an fsync of the directory.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "db.h"
#include "slopcrypto.h"

#define DB_MAX_FILE (1024UL * 1024UL)
#define DB_LINE_MAX 4096
#define DB_NAME_MAX 256
#define DB_LOCK_NAME ".slopuser.lock"
#define DB_INTENT_NAME ".slopuser.intent"
/* How long an edit waits for another passwd or slopuser to release the lock. */
#define DB_LOCK_WAIT_SECONDS 10UL

static int lock_fd = -1;
static int lock_blocked_signals;
static sigset_t lock_saved_mask;

/* Why the last operation failed, for db_strerror(): `explanation` describes the errno
 * value `explained`. */
static char explanation[512];
static int explained;

static int valid_name(const char *name)
{
    size_t i;
    size_t length = strlen(name);

    if (length == 0 || length > DB_NAME_MAX || name[0] == '-' || name[0] == '.')
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int parse_uint(const char *text, unsigned long max, unsigned long *value)
{
    unsigned long result = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        unsigned long digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned long)(*text - '0');
        if (result > (max - digit) / 10)
            return -1;
        result = result * 10 + digit;
    }
    *value = result;
    return 0;
}

int db_etc_path(char *out, size_t size, const char *root, const char *name)
{
    int length = snprintf(out, size, "%s/%s", root, name);

    return length >= 0 && (size_t)length < size ? 0 : -1;
}

static int grow(struct text_file *file, size_t extra)
{
    size_t needed = file->length + extra + 1;
    size_t capacity;
    char *grown;

    if (needed > DB_MAX_FILE) {
        errno = E2BIG;
        return -1;
    }
    if (needed <= file->capacity)
        return 0;
    capacity = file->capacity == 0 ? 4096 : file->capacity * 2;
    if (capacity < needed)
        capacity = needed;
    if (capacity > DB_MAX_FILE + 1)
        capacity = DB_MAX_FILE + 1;
    grown = realloc(file->data, capacity);
    if (grown == NULL)
        return -1;
    file->data = grown;
    file->capacity = capacity;
    return 0;
}

/* Reject embedded NUL bytes and lines longer than the D-047 limit. */
static int validate_lines(const struct text_file *file)
{
    size_t position = 0;

    if (file->length == 0)
        return 0;
    if (memchr(file->data, '\0', file->length) != NULL) {
        errno = EINVAL;
        return -1;
    }
    while (position < file->length) {
        const char *start = file->data + position;
        const char *newline = memchr(start, '\n', file->length - position);
        size_t length = newline == NULL ? file->length - position
                                        : (size_t)(newline - start);

        if (length > DB_LINE_MAX) {
            errno = EOVERFLOW;
            return -1;
        }
        if (newline == NULL)
            break;
        position = (size_t)(newline - file->data) + 1;
    }
    return 0;
}

int db_read(const char *path, struct text_file *file)
{
    int fd;

    file->data = NULL;
    file->length = 0;
    file->capacity = 0;
    file->mode = 0;
    file->exists = 0;
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    {
        struct stat st;

        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
            errno = EINVAL;
            close(fd);
            return -1;
        }
#if !defined(SLOPUSER_TEST) && !defined(SLOPPASSWD_TEST)
        if (st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0 ||
            st.st_nlink != 1) {
            errno = EPERM;
            close(fd);
            return -1;
        }
#endif
        file->exists = 1;
        file->mode = st.st_mode & 07777;
    }
    for (;;) {
        ssize_t got;

        if (grow(file, 4096) != 0)
            goto fail;
        got = read(fd, file->data + file->length,
                   file->capacity - file->length - 1);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            goto fail;
        }
        if (got == 0)
            break;
        file->length += (size_t)got;
        if (file->length > DB_MAX_FILE) {
            errno = E2BIG;
            goto fail;
        }
    }
    if (close(fd) != 0) {
        fd = -1;
        goto fail;
    }
    fd = -1;
    file->data[file->length] = '\0';
    if (validate_lines(file) != 0)
        goto fail;
    return 0;

fail:
    if (fd >= 0)
        (void)close(fd);
    free(file->data);
    file->data = NULL;
    file->length = 0;
    file->capacity = 0;
    file->mode = 0;
    file->exists = 0;
    return -1;
}

static int write_all(int fd, const char *data, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t written = write(fd, data + done, length - done);

        if (written <= 0)
            return -1;
        done += (size_t)written;
    }
    return 0;
}

#if defined(SLOPUSER_TEST) || defined(SLOPPASSWD_TEST)
/*
 * Test builds only (D-NEW-D2): SLOPUSER_TEST_KILL_AT=STEP sends this process SIGKILL,
 * and SLOPUSER_TEST_TERM_AT=STEP sends it SIGTERM, when an edit reaches STEP:
 * "staged:FILE" (the new FILE is written and fsynced under its temporary name) or
 * "renamed:FILE" (FILE was replaced and the directory fsynced). FILE is passwd, shadow,
 * group or .slopuser.intent. The crash tests stop an edit between any two steps.
 */
static void test_step(const char *step, const char *path)
{
    const char *kill_at = getenv("SLOPUSER_TEST_KILL_AT");
    const char *term_at = getenv("SLOPUSER_TEST_TERM_AT");
    const char *base = strrchr(path, '/');
    char name[64];
    int length;

    base = base == NULL ? path : base + 1;
    length = snprintf(name, sizeof name, "%s:%s", step, base);
    if (length < 0 || (size_t)length >= sizeof name)
        return;
    if (kill_at != NULL && strcmp(kill_at, name) == 0)
        (void)kill(getpid(), SIGKILL);
    if (term_at != NULL && strcmp(term_at, name) == 0)
        (void)kill(getpid(), SIGTERM);
}
#else
#define test_step(step, path) ((void)0)
#endif

/* fsync the directory that contains `path`. */
static int sync_parent(const char *path)
{
    char directory[4096];
    const char *slash;
    int dirfd;

    if (strlen(path) >= sizeof directory) {
        errno = ENAMETOOLONG;
        return -1;
    }
    strcpy(directory, path);
    slash = strrchr(directory, '/');
    if (slash == NULL) {
        strcpy(directory, ".");
    } else if (slash == directory) {
        directory[1] = '\0';
    } else {
        directory[(size_t)(slash - directory)] = '\0';
    }
    dirfd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0)
        return -1;
    if (fsync(dirfd) != 0) {
        int saved = errno;

        (void)close(dirfd);
        errno = saved;
        return -1;
    }
    return close(dirfd);
}

/*
 * Write `data` to a new file "PATH.tmp.PID.RANDOM" next to `path`, with the existing
 * file's owner and group (or the process's for a new file) and `mode`, and fsync it.
 * Its name is returned in `temporary`. On failure nothing is left behind.
 */
static int stage_file(const char *path, const char *data, size_t length, mode_t mode,
                      char *temporary, size_t size)
{
    int fd;
    int length_check;
    uid_t owner;
    gid_t group;
    struct stat source_stat;
    int source_fd;

#ifdef SLOPUSER_TEST
    /*
     * Fault injection for the host suite only: fail the Nth staged write of this
     * process with ENOSPC.
     */
    {
        static int injection_writes;
        static int injection_fail_at = -1;

        if (injection_fail_at < 0) {
            const char *value = getenv("SLOPUSER_TEST_FAIL_WRITE");
            unsigned long number;

            injection_fail_at = 0;
            if (value != NULL && parse_uint(value, 99, &number) == 0 && number > 0)
                injection_fail_at = (int)number;
        }
        if (injection_fail_at > 0) {
            injection_writes++;
            if (injection_writes == injection_fail_at) {
                injection_fail_at = 0;
                errno = ENOSPC;
                return -1;
            }
        }
    }
#endif

    {
        unsigned char random[8];
        char suffix[17];
        static const char digits[] = "0123456789abcdef";
        size_t i;

        if (slop_getrandom(random, sizeof random) != 0)
            return -1;
        for (i = 0; i < sizeof random; i++) {
            suffix[2 * i] = digits[random[i] >> 4];
            suffix[2 * i + 1] = digits[random[i] & 15];
        }
        suffix[16] = '\0';
        length_check = snprintf(temporary, size, "%s.tmp.%ld.%s", path,
                                (long)getpid(), suffix);
    }
    if (length_check < 0 || (size_t)length_check >= size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    /* Read the owner/group from an O_NOFOLLOW descriptor of the existing file. Only
     * ENOENT means a genuinely new database. */
    source_fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (source_fd >= 0) {
        if (fstat(source_fd, &source_stat) != 0 ||
            !S_ISREG(source_stat.st_mode)) {
            (void)close(source_fd);
            errno = EINVAL;
            return -1;
        }
#if !defined(SLOPUSER_TEST) && !defined(SLOPPASSWD_TEST)
        if (source_stat.st_uid != 0 ||
            (source_stat.st_mode & (S_IWGRP | S_IWOTH)) != 0 ||
            source_stat.st_nlink != 1) {
            (void)close(source_fd);
            errno = EPERM;
            return -1;
        }
#endif
        owner = source_stat.st_uid;
        group = source_stat.st_gid;
        (void)close(source_fd);
    } else if (errno == ENOENT) {
        owner = geteuid();
        group = getegid();
    } else {
        return -1;
    }
    {
        mode_t old_mask = umask(0);

        fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
        (void)umask(old_mask);
    }
    if (fd < 0)
        return -1;
    if (fchown(fd, owner, group) != 0 || fchmod(fd, mode) != 0 ||
        write_all(fd, data, length) != 0 || fsync(fd) != 0) {
        int saved = errno;

        (void)close(fd);
        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    if (close(fd) != 0) {
        int saved = errno;

        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    test_step("staged", path);
    return 0;
}

/* Rename a staged file over `path` and flush the directory. A failed rename leaves the
 * staged file for the caller. A failed directory fsync is reported: the new contents
 * are in place, but the caller must not claim they are durable. */
static int publish_file(const char *temporary, const char *path)
{
    if (rename(temporary, path) != 0)
        return -1;
    if (sync_parent(path) != 0)
        return -1;
    test_step("renamed", path);
    return 0;
}

int db_write_atomic(const char *path, const char *data, size_t length, mode_t mode)
{
    char temporary[4096];

    if (stage_file(path, data, length, mode, temporary, sizeof temporary) != 0)
        return -1;
    if (publish_file(temporary, path) != 0) {
        int saved = errno;

        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    return 0;
}

/* 1 when `name` is exactly "BASE.tmp.PID.RANDOM" as stage_file() makes it: 1 to 10
 * decimal digits and 16 lowercase hexadecimal digits. */
static int is_temporary_name(const char *name, const char *base)
{
    size_t base_length = strlen(base);
    size_t digits = 0;
    size_t i;

    if (strncmp(name, base, base_length) != 0 ||
        strncmp(name + base_length, ".tmp.", 5) != 0)
        return 0;
    name += base_length + 5;
    while (name[digits] >= '0' && name[digits] <= '9')
        digits++;
    if (digits == 0 || digits > 10 || name[digits] != '.')
        return 0;
    name += digits + 1;
    for (i = 0; i < 16; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f')))
            return 0;
    }
    return name[16] == '\0';
}

static const char *const temporary_bases[] = {
    "passwd", "shadow", "group", DB_INTENT_NAME
};

static int is_leftover(const char *name)
{
    size_t i;

    for (i = 0; i < sizeof temporary_bases / sizeof temporary_bases[0]; i++) {
        if (is_temporary_name(name, temporary_bases[i]))
            return 1;
    }
    return 0;
}

/*
 * Remove the temporary files a killed edit left in `root` (D-NEW-D2). Only called with
 * the exclusive lock held, and after recover_intent(): every writer stages its files
 * only while holding the lock, so any file with a staging name is stale now. Only names
 * of exactly that form are touched, only regular files are removed (lstat: a symlink
 * is never followed), and the directory is fsynced afterwards.
 */
static int remove_leftovers(const char *root, unsigned long *removed)
{
    DIR *dir;
    struct dirent *entry;
    int result = 0;
    int saved = 0;

    dir = opendir(root);
    if (dir == NULL)
        return -1;
    for (;;) {
        char path[4096];
        struct stat st;

        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            if (errno != 0) {
                saved = errno;
                result = -1;
            }
            break;
        }
        if (!is_leftover(entry->d_name))
            continue;
        if (db_etc_path(path, sizeof path, root, entry->d_name) != 0) {
            saved = ENAMETOOLONG;
            result = -1;
            break;
        }
        if (lstat(path, &st) != 0) {
            if (errno == ENOENT)
                continue;
            saved = errno;
            result = -1;
            break;
        }
        if (!S_ISREG(st.st_mode))
            continue;
        if (unlink(path) != 0) {
            if (errno == ENOENT)
                continue;
            saved = errno;
            result = -1;
            break;
        }
        (*removed)++;
    }
    if (closedir(dir) != 0 && result == 0) {
        saved = errno;
        result = -1;
    }
    if (result == 0 && *removed > 0) {
        char marker[4096];

        /* sync_parent() flushes the directory that contains its argument. */
        if (db_etc_path(marker, sizeof marker, root, DB_LOCK_NAME) != 0) {
            saved = ENAMETOOLONG;
            result = -1;
        } else if (sync_parent(marker) != 0) {
            saved = errno;
            result = -1;
        }
    }
    if (result != 0)
        errno = saved;
    return result;
}

/*
 * Publish a new passwd, group or shadow file. The complete new contents are checked
 * with the libc lookups' own parser first; a file any reader would reject is refused
 * with EINVAL and the old file is left untouched. db_strerror() then names the
 * first problem as file:line.
 */
static int check_contents(const char *path, int kind, const char *data, size_t length)
{
    long problems;

    explanation[0] = '\0';
    problems = slop_userdb_validate(kind, path, data, length, NULL, NULL);
    if (problems < 0)
        return -1;
    if (problems > 0) {
        char detail[384];

        if (slop_userdb_error(detail, sizeof detail) != 0)
            (void)snprintf(detail, sizeof detail, "%s: invalid contents", path);
        (void)snprintf(explanation, sizeof explanation,
                       "refusing to write an invalid database: %s", detail);
        explained = EINVAL;
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static int db_write_database(const char *path, int kind, const char *data,
                             size_t length, mode_t mode)
{
    if (check_contents(path, kind, data, length) != 0)
        return -1;
    return db_write_atomic(path, data, length, mode);
}

/* Check all three new files before the first rename, so a refusal never needs a
 * rollback. Each write checks its file again. */
static int check_three(const char *passwd_path, const struct text_file *passwd,
                       const char *shadow_path, const struct text_file *shadow,
                       const char *group_path, const struct text_file *group)
{
    if (check_contents(passwd_path, SLOP_USERDB_PASSWD, passwd->data,
                       passwd->length) != 0)
        return -1;
    if (check_contents(shadow_path, SLOP_USERDB_SHADOW, shadow->data,
                       shadow->length) != 0)
        return -1;
    return check_contents(group_path, SLOP_USERDB_GROUP, group->data, group->length);
}

const char *db_strerror(int error)
{
    if (error == explained && explanation[0] != '\0')
        return explanation;
    return strerror(error);
}

static void file_free(struct text_file *file)
{
    free(file->data);
    file->data = NULL;
    file->length = 0;
    file->capacity = 0;
    file->mode = 0;
    file->exists = 0;
}

static int file_clone(struct text_file *destination, const struct text_file *source)
{
    destination->data = NULL;
    destination->length = source->length;
    destination->capacity = 0;
    destination->mode = source->mode;
    destination->exists = source->exists;
    if (source->length == 0)
        return 0;
    destination->data = malloc(source->length + 1);
    if (destination->data == NULL) {
        destination->length = 0;
        destination->exists = 0;
        return -1;
    }
    memcpy(destination->data, source->data, source->length + 1);
    destination->capacity = source->length + 1;
    return 0;
}

/*
 * Best-effort rollback of a multi-file edit. The contents and original mode of a file
 * that was already replaced are written back, or a file that did not exist is removed.
 *
 * Limits: a process kill or power loss between the replacements is not repaired, and a
 * rollback write can itself fail (for example when the directory became read-only or
 * the disk is full). The caller still reports the original write error; the database
 * may then contain a subset of the requested change. This is the same window that any
 * multiple-file account update has without a journal (D-051). The snapshot is written
 * back byte for byte without validation: it is exactly what the readers had before.
 */
static int restore_file(const char *path, const struct text_file *snapshot)
{
    if (!snapshot->exists) {
        if (unlink(path) == 0 || errno == ENOENT)
            return 0;
        return -1;
    }
    return db_write_atomic(path, snapshot->data != NULL ? snapshot->data : "",
                           snapshot->length, snapshot->mode);
}

static void rollback_three(const char *passwd_path,
                           const struct text_file *passwd,
                           const char *shadow_path,
                           const struct text_file *shadow,
                           const char *group_path,
                           const struct text_file *group, int written)
{
    if (written >= 3)
        (void)restore_file(group_path, group);
    if (written >= 2)
        (void)restore_file(shadow_path, shadow);
    if (written >= 1)
        (void)restore_file(passwd_path, passwd);
}

static unsigned long lock_wait_seconds(void)
{
#if defined(SLOPUSER_TEST) || defined(SLOPPASSWD_TEST)
    /* Test builds only: a shorter wait keeps the lock-timeout tests fast. */
    const char *value = getenv("SLOPUSER_TEST_LOCK_WAIT");
    unsigned long number;

    if (value != NULL && parse_uint(value, 600, &number) == 0)
        return number;
#endif
    return DB_LOCK_WAIT_SECONDS;
}

/*
 * Take the flock without blocking forever: retry every 50 ms and give up with ETIMEDOUT
 * after lock_wait_seconds(). A holder that is stopped or hung can then delay an edit,
 * but never block one indefinitely (D-NEW-D2).
 */
static int wait_for_lock(int fd, int operation)
{
    struct timespec start;
    unsigned long limit = lock_wait_seconds();

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
        return -1;
    for (;;) {
        struct timespec now;
        struct timespec pause;
        unsigned long long waited;

        if (flock(fd, operation | LOCK_NB) == 0)
            return 0;
        if (errno != EWOULDBLOCK && errno != EINTR)
            return -1;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return -1;
        waited = (unsigned long long)(now.tv_sec - start.tv_sec) * 1000ULL +
                 (unsigned long long)((now.tv_nsec - start.tv_nsec) / 1000000L);
        if (waited >= (unsigned long long)limit * 1000ULL) {
            (void)snprintf(explanation, sizeof explanation,
                           "another passwd or slopuser has held the account database "
                           "lock for %lu seconds; try again later", limit);
            explained = ETIMEDOUT;
            errno = ETIMEDOUT;
            return -1;
        }
        pause.tv_sec = 0;
        pause.tv_nsec = 50000000L;
        (void)nanosleep(&pause, NULL);
    }
}

int db_lock(const char *root, struct db_recovery *recovery)
{
    char path[4096];
    sigset_t deferred;

    if (db_etc_path(path, sizeof path, root, DB_LOCK_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    lock_fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lock_fd < 0)
        return -1;
    {
        struct stat lock_stat;
        if (fstat(lock_fd, &lock_stat) != 0 || !S_ISREG(lock_stat.st_mode) ||
            lock_stat.st_nlink != 1 ||
            fchmod(lock_fd, 0600) != 0
#if !defined(SLOPUSER_TEST) && !defined(SLOPPASSWD_TEST)
            || fchown(lock_fd, 0, 0) != 0
#endif
            ) {
        int saved = errno;

        (void)close(lock_fd);
        lock_fd = -1;
        errno = saved;
        return -1;
    }
    }
    if (wait_for_lock(lock_fd, LOCK_EX) != 0) {
        int saved = errno;

        (void)close(lock_fd);
        lock_fd = -1;
        errno = saved;
        return -1;
    }
    /*
     * The edit under the lock is never interrupted by a signal that can be blocked: a
     * terminal's SIGINT/SIGQUIT/SIGHUP/SIGTSTP/SIGTTIN/SIGTTOU or a SIGTERM waits until
     * db_unlock(), so it can neither stop the holder nor leave a temporary file behind
     * (D-NEW-D2). SIGKILL and SIGSTOP cannot be blocked.
     */
    if (sigemptyset(&deferred) != 0 || sigaddset(&deferred, SIGINT) != 0 ||
        sigaddset(&deferred, SIGQUIT) != 0 || sigaddset(&deferred, SIGHUP) != 0 ||
        sigaddset(&deferred, SIGTERM) != 0 || sigaddset(&deferred, SIGTSTP) != 0 ||
        sigaddset(&deferred, SIGTTIN) != 0 || sigaddset(&deferred, SIGTTOU) != 0 ||
        sigprocmask(SIG_BLOCK, &deferred, &lock_saved_mask) != 0) {
        int saved = errno;

        (void)close(lock_fd);
        lock_fd = -1;
        errno = saved;
        return -1;
    }
    lock_blocked_signals = 1;
    if (recovery != NULL) {
        recovery->completed = 0;
        recovery->removed = 0;
    }
    {
        unsigned long removed = 0;

        if (remove_leftovers(root, &removed) != 0) {
            int saved = errno;

            (void)snprintf(explanation, sizeof explanation,
                           "cannot remove a stale temporary file in %s: %s", root,
                           strerror(saved));
            explained = saved;
            db_unlock();
            errno = saved;
            return -1;
        }
        if (recovery != NULL)
            recovery->removed = removed;
    }
    return 0;
}

void db_unlock(void)
{
    if (lock_fd >= 0) {
        (void)flock(lock_fd, LOCK_UN);
        (void)close(lock_fd);
        lock_fd = -1;
    }
    if (lock_blocked_signals) {
        /* A deferred signal is delivered here, after the edit is complete. */
        lock_blocked_signals = 0;
        (void)sigprocmask(SIG_SETMASK, &lock_saved_mask, NULL);
    }
}

int db_lock_shared(const char *root)
{
    char path[4096];
    struct stat st;

    if (db_etc_path(path, sizeof path, root, DB_LOCK_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    lock_fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (lock_fd < 0)
        return errno == ENOENT ? 0 : -1;
    if (fstat(lock_fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(lock_fd);
        lock_fd = -1;
        errno = EINVAL;
        return -1;
    }
    if (wait_for_lock(lock_fd, LOCK_SH) != 0) {
        int saved = errno;

        (void)close(lock_fd);
        lock_fd = -1;
        errno = saved;
        return -1;
    }
    return 0;
}

long db_check_leftovers(const char *root, db_leftover_fn report, void *context)
{
    char path[4096];
    struct stat st;
    DIR *dir;
    struct dirent *entry;
    long problems = 0;
    int saved = 0;

    dir = opendir(root);
    if (dir == NULL)
        return -1;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            saved = errno;
            break;
        }
        if (!is_leftover(entry->d_name))
            continue;
        if (db_etc_path(path, sizeof path, root, entry->d_name) != 0)
            continue;
        if (lstat(path, &st) != 0)
            continue;
        if (S_ISREG(st.st_mode))
            report(context, path, "temporary file of an interrupted edit; "
                                  "`slopuser repair` or the next edit removes it");
        else
            report(context, path, "not a regular file but named like a temporary "
                                  "file; remove it by hand");
        problems++;
    }
    if (closedir(dir) != 0 && saved == 0)
        saved = errno;
    if (saved != 0) {
        errno = saved;
        return -1;
    }
    return problems;
}

/* Return a pointer to the line whose first field is `name`, and its length. */
static char *find_line(struct text_file *file, const char *name, size_t *length)
{
    char *line = file->data;
    size_t name_length = strlen(name);

    while (line != NULL && *line != '\0') {
        char *end = strchr(line, '\n');
        size_t line_length = end == NULL ? strlen(line) : (size_t)(end - line);

        if (line_length > name_length && line[name_length] == ':' &&
            strncmp(line, name, name_length) == 0) {
            *length = line_length;
            return line;
        }
        if (end == NULL)
            break;
        line = end + 1;
    }
    errno = ENOENT;
    return NULL;
}

static int field(const char *line, size_t length, unsigned int index,
                 const char **start, size_t *field_length)
{
    size_t position = 0;
    unsigned int current = 0;

    while (position <= length) {
        size_t end = position;

        while (end < length && line[end] != ':')
            end++;
        if (current == index) {
            *start = line + position;
            *field_length = end - position;
            return 0;
        }
        if (end == length)
            break;
        position = end + 1;
        current++;
    }
    return -1;
}

static int field_is_uint(const char *line, size_t length, unsigned int index,
                         unsigned long *value)
{
    const char *start;
    size_t field_length;
    char buffer[32];

    if (field(line, length, index, &start, &field_length) != 0 ||
        field_length == 0 || field_length >= sizeof buffer)
        return -1;
    memcpy(buffer, start, field_length);
    buffer[field_length] = '\0';
    return parse_uint(buffer, 4294967294UL, value);
}

static int id_in_file(struct text_file *file, unsigned int index, unsigned long id)
{
    char *line = file->data;

    while (line != NULL && *line != '\0') {
        char *end = strchr(line, '\n');
        size_t length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long value;

        if (length > 0 && field_is_uint(line, length, index, &value) == 0 &&
            value == id)
            return 1;
        if (end == NULL)
            break;
        line = end + 1;
    }
    return 0;
}

static int append_line(struct text_file *file, const char *line)
{
    size_t line_length = strlen(line);

    if (grow(file, line_length + 1) != 0)
        return -1;
    if (file->length > 0 && file->data[file->length - 1] != '\n')
        file->data[file->length++] = '\n';
    memcpy(file->data + file->length, line, line_length);
    file->length += line_length;
    file->data[file->length] = '\0';
    return 0;
}

static int replace_line(struct text_file *file, char *line, size_t old_length,
                        const char *replacement)
{
    size_t new_length = strlen(replacement);
    size_t offset = (size_t)(line - file->data);
    size_t tail = file->length - offset - old_length;

    if (new_length > old_length) {
        if (grow(file, new_length - old_length) != 0)
            return -1;
    }
    memmove(file->data + offset + new_length, file->data + offset + old_length, tail);
    memcpy(file->data + offset, replacement, new_length);
    file->length = file->length - old_length + new_length;
    file->data[file->length] = '\0';
    return 0;
}

static int remove_line(struct text_file *file, char *line, size_t length)
{
    size_t offset = (size_t)(line - file->data);
    size_t remove = length;
    size_t tail;

    if (offset + length < file->length && file->data[offset + length] == '\n')
        remove++;
    tail = file->length - offset - remove;
    memmove(file->data + offset, file->data + offset + remove, tail);
    file->length -= remove;
    file->data[file->length] = '\0';
    return 0;
}

static int user_line(char *path, size_t path_size, const char *root)
{
    return db_etc_path(path, path_size, root, "passwd") == 0 ? 0 : -1;
}

static int shadow_line(char *path, size_t path_size, const char *root)
{
    return db_etc_path(path, path_size, root, "shadow") == 0 ? 0 : -1;
}

static int group_line(char *path, size_t path_size, const char *root)
{
    return db_etc_path(path, path_size, root, "group") == 0 ? 0 : -1;
}

int db_user_exists(const char *root, const char *name)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    int result;

    if (!valid_name(name))
        return 0;
    if (user_line(path, sizeof path, root) != 0)
        return 0;
    if (db_read(path, &file) != 0)
        return 0;
    line = find_line(&file, name, &length);
    result = line != NULL;
    free(file.data);
    return result;
}

int db_group_exists(const char *root, const char *name)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    int result;

    if (!valid_name(name))
        return 0;
    if (group_line(path, sizeof path, root) != 0)
        return 0;
    if (db_read(path, &file) != 0)
        return 0;
    line = find_line(&file, name, &length);
    result = line != NULL;
    free(file.data);
    return result;
}

int db_next_uid(const char *root, uid_t *value)
{
    struct text_file file;
    char path[4096];
    unsigned long maximum = 999;
    char *line;

    if (user_line(path, sizeof path, root) != 0)
        return -1;
    if (db_read(path, &file) != 0)
        return -1;
    for (line = file.data; line != NULL && *line != '\0'; ) {
        char *end = strchr(line, '\n');
        size_t line_length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long id;

        if (line_length > 0 && field_is_uint(line, line_length, 2, &id) == 0 &&
            id > maximum && id >= 1000)
            maximum = id;
        if (end == NULL)
            break;
        line = end + 1;
    }
    free(file.data);
    if (maximum >= 4294967294UL) {
        errno = E2BIG;
        return -1;
    }
    *value = (uid_t)(maximum + 1);
    return 0;
}

int db_next_gid(const char *root, gid_t *value)
{
    struct text_file file;
    char path[4096];
    unsigned long maximum = 999;
    char *line;

    if (group_line(path, sizeof path, root) != 0)
        return -1;
    if (db_read(path, &file) != 0)
        return -1;
    for (line = file.data; line != NULL && *line != '\0'; ) {
        char *end = strchr(line, '\n');
        size_t line_length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long id;

        if (line_length > 0 && field_is_uint(line, line_length, 2, &id) == 0 &&
            id > maximum && id >= 1000)
            maximum = id;
        if (end == NULL)
            break;
        line = end + 1;
    }
    free(file.data);
    if (maximum >= 4294967294UL) {
        errno = E2BIG;
        return -1;
    }
    *value = (gid_t)(maximum + 1);
    return 0;
}

int db_group_gid(const char *root, const char *name, gid_t *value)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    unsigned long id;

    if (group_line(path, sizeof path, root) != 0)
        return -1;
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL || field_is_uint(line, length, 2, &id) != 0) {
        free(file.data);
        errno = ENOENT;
        return -1;
    }
    *value = (gid_t)id;
    free(file.data);
    return 0;
}

int db_set_shadow(const char *root, const char *name, const char *hash)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    char replacement[1024];
    const char *start;
    size_t field_length;

    if (!valid_name(name) || shadow_line(path, sizeof path, root) != 0)
        return -1;
    if (!db_user_exists(root, name)) {
        errno = ENOENT;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL) {
        if (snprintf(replacement, sizeof replacement, "%s:%s:19000:0:99999:7:::\n",
                     name, hash) < 0)
            goto fail;
        if (append_line(&file, replacement) != 0)
            goto fail;
    } else {
        size_t prefix;
        size_t suffix;

        if (field(line, length, 1, &start, &field_length) != 0) {
            errno = EINVAL;
            goto fail;
        }
        prefix = (size_t)(start - line);
        suffix = prefix + field_length;
        if (prefix + strlen(hash) + (length - suffix) + 1 > sizeof replacement) {
            errno = E2BIG;
            goto fail;
        }
        memcpy(replacement, line, prefix);
        strcpy(replacement + prefix, hash);
        memcpy(replacement + prefix + strlen(hash), line + suffix, length - suffix);
        replacement[prefix + strlen(hash) + (length - suffix)] = '\0';
        if (replace_line(&file, line, length, replacement) != 0)
            goto fail;
    }
    if (db_write_database(path, SLOP_USERDB_SHADOW, file.data, file.length, 0600) != 0)
        goto fail;
    free(file.data);
    return 0;

fail:
    free(file.data);
    return -1;
}

int db_lock_user(const char *root, const char *name)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    const char *start;
    size_t field_length;
    char replacement[1024];

    if (!valid_name(name) || shadow_line(path, sizeof path, root) != 0)
        return -1;
    if (!db_user_exists(root, name)) {
        errno = ENOENT;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL) {
        errno = ENOENT;
        goto fail;
    }
    if (field(line, length, 1, &start, &field_length) != 0) {
        errno = EINVAL;
        goto fail;
    }
    if (field_length > 0 && (start[0] == '!' || start[0] == '*')) {
        errno = EEXIST;
        goto fail;
    }
    if (field_length + 2 > sizeof replacement) {
        errno = E2BIG;
        goto fail;
    }
    replacement[0] = '!';
    memcpy(replacement + 1, start, field_length);
    replacement[field_length + 1] = '\0';
    /* Build the whole line with the prefixed hash. */
    {
        size_t prefix = (size_t)(start - line);
        size_t suffix = prefix + field_length;
        char rebuilt[4096];

        if (length + 2 > sizeof rebuilt) {
            errno = E2BIG;
            goto fail;
        }
        memcpy(rebuilt, line, prefix);
        memcpy(rebuilt + prefix, replacement, field_length + 1);
        memcpy(rebuilt + prefix + field_length + 1, line + suffix, length - suffix);
        rebuilt[prefix + field_length + 1 + (length - suffix)] = '\0';
        if (replace_line(&file, line, length, rebuilt) != 0)
            goto fail;
    }
    if (db_write_database(path, SLOP_USERDB_SHADOW, file.data, file.length, 0600) != 0)
        goto fail;
    free(file.data);
    return 0;

fail:
    free(file.data);
    return -1;
}

int db_unlock_user(const char *root, const char *name)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    const char *start;
    size_t field_length;
    char rebuilt[4096];

    if (!valid_name(name) || shadow_line(path, sizeof path, root) != 0)
        return -1;
    if (!db_user_exists(root, name)) {
        errno = ENOENT;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL) {
        errno = ENOENT;
        goto fail;
    }
    if (field(line, length, 1, &start, &field_length) != 0) {
        errno = EINVAL;
        goto fail;
    }
    {
        size_t markers = 0;
        size_t prefix;
        size_t suffix;
        size_t remaining;

        while (markers < field_length &&
               (start[markers] == '!' || start[markers] == '*'))
            markers++;
        if (markers == 0 || markers == field_length) {
            errno = EINVAL;
            goto fail;
        }
        prefix = (size_t)(start - line);
        suffix = prefix + field_length;
        remaining = field_length - markers;
        if (length - markers >= sizeof rebuilt) {
            errno = E2BIG;
            goto fail;
        }
        memcpy(rebuilt, line, prefix);
        memcpy(rebuilt + prefix, start + markers, remaining);
        memcpy(rebuilt + prefix + remaining, line + suffix, length - suffix);
        rebuilt[prefix + remaining + (length - suffix)] = '\0';
        if (replace_line(&file, line, length, rebuilt) != 0)
            goto fail;
    }
    if (db_write_database(path, SLOP_USERDB_SHADOW, file.data, file.length, 0600) != 0)
        goto fail;
    free(file.data);
    return 0;

fail:
    free(file.data);
    return -1;
}

int db_add_group(const char *root, const char *name, gid_t gid)
{
    struct text_file file;
    char path[4096];
    char line[1024];
    char *old;
    size_t length;

    if (!valid_name(name) || group_line(path, sizeof path, root) != 0) {
        errno = EINVAL;
        return -1;
    }
    if (gid == 0) {
        errno = EEXIST;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    old = find_line(&file, name, &length);
    if (old != NULL || id_in_file(&file, 2, (unsigned long)gid)) {
        errno = EEXIST;
        goto fail;
    }
    if (snprintf(line, sizeof line, "%s:x:%lu:\n", name, (unsigned long)gid) < 0)
        goto fail;
    if (append_line(&file, line) != 0)
        goto fail;
    if (db_write_database(path, SLOP_USERDB_GROUP, file.data, file.length, 0644) != 0)
        goto fail;
    free(file.data);
    return 0;

fail:
    free(file.data);
    return -1;
}

static int primary_gid_in_use(const char *root, unsigned long gid)
{
    struct text_file passwd;
    char path[4096];
    char *line;
    int used = 0;

    if (db_etc_path(path, sizeof path, root, "passwd") != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (db_read(path, &passwd) != 0)
        return -1;
    for (line = passwd.data; line != NULL && *line != '\0'; ) {
        char *end = strchr(line, '\n');
        size_t length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long value;

        if (length > 0 && field_is_uint(line, length, 3, &value) == 0 &&
            value == gid) {
            used = 1;
            break;
        }
        if (end == NULL)
            break;
        line = end + 1;
    }
    file_free(&passwd);
    return used;
}

int db_del_group(const char *root, const char *name)
{
    struct text_file file;
    char path[4096];
    char *line;
    size_t length;
    unsigned long gid;
    int used;

    if (!valid_name(name) || group_line(path, sizeof path, root) != 0)
        return -1;
    if (strcmp(name, "root") == 0) {
        errno = EPERM;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL) {
        errno = ENOENT;
        goto fail;
    }
    if (field_is_uint(line, length, 2, &gid) != 0) {
        errno = EINVAL;
        goto fail;
    }
    if (gid == 0) {
        errno = EPERM;
        goto fail;
    }
    used = primary_gid_in_use(root, gid);
    if (used < 0)
        goto fail;
    if (used) {
        errno = EBUSY;
        goto fail;
    }
    if (remove_line(&file, line, length) != 0)
        goto fail;
    if (db_write_database(path, SLOP_USERDB_GROUP, file.data, file.length, 0644) != 0)
        goto fail;
    free(file.data);
    return 0;

fail:
    free(file.data);
    return -1;
}

static int remove_group_members(struct text_file *file, const char *user)
{
    size_t user_length = strlen(user);
    char *line = file->data;

    while (line != NULL && *line != '\0') {
        char *end = strchr(line, '\n');
        size_t length = end == NULL ? strlen(line) : (size_t)(end - line);
        const char *members;
        size_t members_length;
        char kept[DB_LINE_MAX];
        size_t kept_length = 0;
        size_t position = 0;
        char rebuilt[DB_LINE_MAX];
        size_t prefix;
        size_t suffix;
        int changed = 0;

        if (field(line, length, 3, &members, &members_length) != 0 ||
            members_length == 0) {
            if (end == NULL)
                break;
            line = end + 1;
            continue;
        }
        while (position < members_length) {
            size_t member_end = position;

            while (member_end < members_length && members[member_end] != ',')
                member_end++;
            if (member_end - position != user_length ||
                memcmp(members + position, user, user_length) != 0) {
                if (kept_length > 0)
                    kept[kept_length++] = ',';
                if (kept_length + (member_end - position) >= sizeof kept)
                    return -1;
                memcpy(kept + kept_length, members + position, member_end - position);
                kept_length += member_end - position;
            } else {
                changed = 1;
            }
            position = member_end + 1;
        }
        if (!changed) {
            if (end == NULL)
                break;
            line = end + 1;
            continue;
        }
        prefix = (size_t)(members - line);
        suffix = prefix + members_length;
        if (prefix + kept_length + (length - suffix) >= sizeof rebuilt)
            return -1;
        memcpy(rebuilt, line, prefix);
        memcpy(rebuilt + prefix, kept, kept_length);
        memcpy(rebuilt + prefix + kept_length, line + suffix, length - suffix);
        rebuilt[prefix + kept_length + (length - suffix)] = '\0';
        if (replace_line(file, line, length, rebuilt) != 0)
            return -1;
        line = file->data;
    }
    return 0;
}

int db_add_user(const char *root, const char *name, uid_t uid, gid_t gid,
                const char *gecos, const char *home, const char *shell)
{
    struct text_file passwd = {0};
    struct text_file shadow = {0};
    struct text_file group = {0};
    struct text_file passwd_snapshot = {0};
    struct text_file shadow_snapshot = {0};
    struct text_file group_snapshot = {0};
    char passwd_path[4096];
    char shadow_path[4096];
    char group_path[4096];
    char line[4096];
    char *old;
    size_t length;
    int have_group = 0;
    int written = 0;
    int result = -1;

    if (!valid_name(name) || user_line(passwd_path, sizeof passwd_path, root) != 0 ||
        shadow_line(shadow_path, sizeof shadow_path, root) != 0 ||
        group_line(group_path, sizeof group_path, root) != 0) {
        errno = EINVAL;
        return -1;
    }
    if (db_read(passwd_path, &passwd) != 0)
        return -1;
    if (db_read(shadow_path, &shadow) != 0)
        goto fail;
    if (db_read(group_path, &group) != 0)
        goto fail;
    if (file_clone(&passwd_snapshot, &passwd) != 0)
        goto fail;
    if (file_clone(&shadow_snapshot, &shadow) != 0)
        goto fail;
    if (file_clone(&group_snapshot, &group) != 0)
        goto fail;

    old = find_line(&passwd, name, &length);
    if (old != NULL || uid == 0 || gid == 0 ||
        id_in_file(&passwd, 2, (unsigned long)uid) ||
        id_in_file(&passwd, 3, (unsigned long)gid)) {
        errno = EEXIST;
        goto fail;
    }
    old = find_line(&group, name, &length);
    if (old != NULL) {
        unsigned long existing_gid;

        if (field_is_uint(old, length, 2, &existing_gid) != 0 ||
            existing_gid != (unsigned long)gid) {
            errno = EEXIST;
            goto fail;
        }
        have_group = 1;
    } else if (id_in_file(&group, 2, (unsigned long)gid)) {
        /* The name would add a second group with an existing gid. */
        errno = EEXIST;
        goto fail;
    }
    if (snprintf(line, sizeof line, "%s:x:%lu:%lu:%s:%s:%s\n", name,
                 (unsigned long)uid, (unsigned long)gid, gecos, home, shell) < 0)
        goto fail;
    if (append_line(&passwd, line) != 0)
        goto fail;
    if (snprintf(line, sizeof line, "%s:!:19000:0:99999:7:::\n", name) < 0)
        goto fail;
    if (append_line(&shadow, line) != 0)
        goto fail;
    if (!have_group) {
        if (snprintf(line, sizeof line, "%s:x:%lu:\n", name,
                     (unsigned long)gid) < 0)
            goto fail;
        if (append_line(&group, line) != 0)
            goto fail;
    }

    if (check_three(passwd_path, &passwd, shadow_path, &shadow, group_path, &group) != 0)
        goto fail;
    if (db_write_database(passwd_path, SLOP_USERDB_PASSWD, passwd.data, passwd.length,
                          0644) != 0)
        goto fail;
    written = 1;
    if (db_write_database(shadow_path, SLOP_USERDB_SHADOW, shadow.data, shadow.length,
                          0600) != 0)
        goto fail;
    written = 2;
    if (db_write_database(group_path, SLOP_USERDB_GROUP, group.data, group.length,
                          0644) != 0)
        goto fail;
    written = 3;

#if !defined(SLOPUSER_TEST) && !defined(SLOPPASSWD_TEST)
    {
        struct stat st;

        if (lstat(home, &st) != 0) {
            if (errno != ENOENT || mkdir(home, 0755) != 0)
                goto fail;
        } else if (S_ISLNK(st.st_mode)) {
            errno = ELOOP;
            goto fail;
        }
        if (chown(home, uid, gid) != 0)
            goto fail;
    }
#else
    (void)mkdir(home, 0755);
#endif
    result = 0;

fail:
    if (result != 0 && written > 0) {
        int saved = errno;

        rollback_three(passwd_path, &passwd_snapshot, shadow_path,
                       &shadow_snapshot, group_path, &group_snapshot, written);
        errno = saved;
    }
    file_free(&group_snapshot);
    file_free(&shadow_snapshot);
    file_free(&passwd_snapshot);
    file_free(&group);
    file_free(&shadow);
    file_free(&passwd);
    return result;
}

int db_del_user(const char *root, const char *name)
{
    struct text_file passwd = {0};
    struct text_file shadow = {0};
    struct text_file group = {0};
    struct text_file passwd_snapshot = {0};
    struct text_file shadow_snapshot = {0};
    struct text_file group_snapshot = {0};
    char passwd_path[4096];
    char shadow_path[4096];
    char group_path[4096];
    char *line;
    size_t length;
    int written = 0;
    int result = -1;

    if (!valid_name(name) || user_line(passwd_path, sizeof passwd_path, root) != 0 ||
        shadow_line(shadow_path, sizeof shadow_path, root) != 0 ||
        group_line(group_path, sizeof group_path, root) != 0)
        return -1;
    if (db_read(passwd_path, &passwd) != 0)
        return -1;
    if (db_read(shadow_path, &shadow) != 0)
        goto fail;
    if (db_read(group_path, &group) != 0)
        goto fail;
    if (file_clone(&passwd_snapshot, &passwd) != 0)
        goto fail;
    if (file_clone(&shadow_snapshot, &shadow) != 0)
        goto fail;
    if (file_clone(&group_snapshot, &group) != 0)
        goto fail;

    line = find_line(&passwd, name, &length);
    if (line == NULL) {
        errno = ENOENT;
        goto fail;
    }
    if (remove_line(&passwd, line, length) != 0)
        goto fail;
    line = find_line(&shadow, name, &length);
    if (line != NULL && remove_line(&shadow, line, length) != 0)
        goto fail;
    if (remove_group_members(&group, name) != 0)
        goto fail;

    if (check_three(passwd_path, &passwd, shadow_path, &shadow, group_path, &group) != 0)
        goto fail;
    if (db_write_database(passwd_path, SLOP_USERDB_PASSWD, passwd.data, passwd.length,
                          0644) != 0)
        goto fail;
    written = 1;
    if (db_write_database(shadow_path, SLOP_USERDB_SHADOW, shadow.data, shadow.length,
                          0600) != 0)
        goto fail;
    written = 2;
    if (db_write_database(group_path, SLOP_USERDB_GROUP, group.data, group.length,
                          0644) != 0)
        goto fail;
    written = 3;
    result = 0;

fail:
    if (result != 0 && written > 0) {
        int saved = errno;

        rollback_three(passwd_path, &passwd_snapshot, shadow_path,
                       &shadow_snapshot, group_path, &group_snapshot, written);
        errno = saved;
    }
    file_free(&group_snapshot);
    file_free(&shadow_snapshot);
    file_free(&passwd_snapshot);
    file_free(&group);
    file_free(&shadow);
    file_free(&passwd);
    return result;
}
