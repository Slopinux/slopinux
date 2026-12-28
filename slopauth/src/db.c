/*
 * Identity database writer for slopuser and passwd (Stage 6 #3, #5b).
 *
 * Reads /etc/passwd, /etc/group and /etc/shadow into bounded buffers, edits them and
 * replaces each file atomically under an flock. The editing helpers here are
 * deliberately small: they split the same colon-separated formats the libc parser
 * accepts. Before a new passwd, group or shadow file is published, the complete new
 * contents are validated with the libc lookups' own parser, so the only supported
 * writer can never publish a file the readers reject (D-077). Every edited file is
 * written with a fixed mode (0644/0644/0600) through a temporary file in the same
 * directory, fsync, rename and an fsync of the directory. A change to several files is
 * committed with an intent record and finished by the next locked edit if it is
 * interrupted (D-083).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <slopio.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "aging.h"
#include "auth.h"
#include "db.h"
#include "slopcrypto.h"

#define DB_MAX_FILE (1024UL * 1024UL)
#define DB_LINE_MAX 4096
#define DB_LOCK_NAME ".slopuser.lock"
#define DB_INTENT_NAME ".slopuser.intent"
#define DB_INTENT_HEADER "slopuser-intent 1\n"
#define DB_IDS_NAME ".slopuser.ids"
#define DB_IDS_HEADER "slopuser-ids 1\n"
/* An automatic user or group ID is higher than this. */
#define DB_ID_FLOOR 999UL
/* How long an edit waits for another passwd or slopuser to release the lock. */
#define DB_LOCK_WAIT_SECONDS 10UL

static int lock_fd = -1;
static int lock_blocked_signals;
static sigset_t lock_saved_mask;

/* Why the last operation failed, for db_strerror(): `explanation` describes the errno
 * value `explained`. */
static char explanation[512];
static int explained;

int db_parse_uint(const char *text, unsigned long max, unsigned long *value)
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

#if defined(SLOPUSER_TEST) || defined(SLOPPASSWD_TEST)
/*
 * Test builds only (D-083): SLOPUSER_TEST_KILL_AT=STEP sends this process SIGKILL,
 * SLOPUSER_TEST_TERM_AT=STEP sends it SIGTERM and SLOPUSER_TEST_STOP_AT=STEP sends it
 * SIGSTOP, when an edit reaches STEP: "staged:FILE" (the new FILE is written and
 * fsynced under its temporary name) or "renamed:FILE" (FILE was replaced and the
 * directory fsynced). FILE is passwd, shadow, group or .slopuser.intent. The crash
 * tests stop an edit between any two steps; the stop shows what a caller who stops
 * its own passwd while it holds the lock does to everyone else.
 */
static void test_step(const char *step, const char *path)
{
    const char *kill_at = getenv("SLOPUSER_TEST_KILL_AT");
    const char *term_at = getenv("SLOPUSER_TEST_TERM_AT");
    const char *stop_at = getenv("SLOPUSER_TEST_STOP_AT");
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
    if (stop_at != NULL && strcmp(stop_at, name) == 0)
        (void)kill(getpid(), SIGSTOP);
}

/*
 * Test builds only: SLOPUSER_TEST_FAIL_SYNC=WHAT makes the directory fsync after WHAT
 * fail with EIO: FILE (passwd, shadow, group or .slopuser.intent) for the fsync that
 * follows renaming FILE into place, "staged" for the fsync that follows staging the
 * files of a multi-file change. The file system is not touched by the failure.
 */
static int test_sync_fails(const char *what)
{
    const char *fail_at = getenv("SLOPUSER_TEST_FAIL_SYNC");

    if (fail_at != NULL && strcmp(fail_at, what) == 0) {
        errno = EIO;
        return 1;
    }
    return 0;
}
#else
#define test_step(step, path) ((void)0)
#define test_sync_fails(what) ((void)(what), 0)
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
            if (value != NULL && db_parse_uint(value, 99, &number) == 0 && number > 0)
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
        slop_write_all(fd, data, length) != 0 || fsync(fd) != 0) {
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

/*
 * Rename a staged file over `path` and flush the directory. `*renamed` says whether the
 * rename happened: a failed rename leaves the staged file for the caller; after a
 * failed directory fsync the new contents are in place, but the caller must not claim
 * they are durable, nor treat the change as not made.
 */
static int publish_file(const char *temporary, const char *path, int *renamed)
{
    const char *base = strrchr(path, '/');

    *renamed = 0;
    if (rename(temporary, path) != 0)
        return -1;
    *renamed = 1;
    if (sync_parent(path) != 0 || test_sync_fails(base == NULL ? path : base + 1))
        return -1;
    test_step("renamed", path);
    return 0;
}

int db_write_atomic(const char *path, const char *data, size_t length, mode_t mode)
{
    char temporary[4096];
    int renamed;

    if (stage_file(path, data, length, mode, temporary, sizeof temporary) != 0)
        return -1;
    if (publish_file(temporary, path, &renamed) != 0) {
        int saved = errno;

        if (renamed) {
            /* The new file is in place: say so instead of a bare error (D-083). */
            (void)snprintf(explanation, sizeof explanation,
                           "%s was replaced, but its directory could not be flushed "
                           "to disk (%s); the change may not survive a crash", path,
                           strerror(saved));
            explained = saved;
        } else {
            (void)unlink(temporary);
        }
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
    "passwd", "shadow", "group", DB_INTENT_NAME, DB_IDS_NAME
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
 * Remove the temporary files a killed edit left in `root` (D-083). Only called with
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

/* Check all three new files before anything is written, so a refusal leaves no
 * trace. */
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

/* One file of a multi-file change. */
struct staged_file {
    const char *name;                 /* "passwd", "shadow" or "group" */
    const struct text_file *contents;
    mode_t mode;
    char target[4096];
    char temporary[4096];
};

static int kind_of(const char *name)
{
    if (strcmp(name, "passwd") == 0)
        return SLOP_USERDB_PASSWD;
    if (strcmp(name, "shadow") == 0)
        return SLOP_USERDB_SHADOW;
    if (strcmp(name, "group") == 0)
        return SLOP_USERDB_GROUP;
    return 0;
}

static const char *basename_of(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash == NULL ? path : slash + 1;
}

/*
 * Replace several database files as one change (D-083). The new files are written
 * and fsynced under their temporary names first, and the directory is fsynced so their
 * names are durable before anything refers to them. Then the intent record
 * ".slopuser.intent", which names every staged file and its target in the order they
 * are published, is renamed into place: that rename is the commit point. The staged
 * files are renamed into place in array order and the record is removed. A crash or
 * failure before the commit leaves only temporary files, which are removed (now, or by
 * the next locked edit after a crash); after it, the staged files are never discarded,
 * so the next locked edit publishes whatever is still staged (recover_intent), even
 * when only the directory fsync after the record's rename failed. Nothing is ever
 * rolled back. `*committed` tells the caller which side of the commit point a failure
 * happened on.
 */
static int commit_files(const char *root, struct staged_file *files, size_t count,
                        int *committed)
{
    char intent_path[4096];
    char intent_temporary[4096];
    char record[512];
    size_t used;
    size_t staged = 0;
    size_t i;
    int renamed;

    *committed = 0;
    if (db_etc_path(intent_path, sizeof intent_path, root, DB_INTENT_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    for (i = 0; i < count; i++) {
        const struct text_file *contents = files[i].contents;

        if (db_etc_path(files[i].target, sizeof files[i].target, root,
                        files[i].name) != 0) {
            errno = ENAMETOOLONG;
            goto unstage;
        }
        if (stage_file(files[i].target, contents->data != NULL ? contents->data : "",
                       contents->length, files[i].mode, files[i].temporary,
                       sizeof files[i].temporary) != 0)
            goto unstage;
        staged++;
    }
    /* The staged names must be durable before the record that names them. */
    if (sync_parent(intent_path) != 0 || test_sync_fails("staged"))
        goto unstage;
    used = (size_t)snprintf(record, sizeof record, "%s", DB_INTENT_HEADER);
    for (i = 0; i < count; i++) {
        int length = snprintf(record + used, sizeof record - used, "%s %s\n",
                              files[i].name, basename_of(files[i].temporary));

        if (length < 0 || (size_t)length >= sizeof record - used) {
            errno = E2BIG;
            goto unstage;
        }
        used += (size_t)length;
    }
    if (stage_file(intent_path, record, used, 0600, intent_temporary,
                   sizeof intent_temporary) != 0)
        goto unstage;
    if (publish_file(intent_temporary, intent_path, &renamed) != 0) {
        int saved = errno;

        if (!renamed) {
            (void)unlink(intent_temporary);
            errno = saved;
            goto unstage;
        }
        /*
         * The record is in place, so the change is committed even though the directory
         * fsync failed. The staged files must not be discarded now, or the record
         * would outlive them and the next edit would report a change as finished that
         * was never applied. Stop here; the next locked edit publishes them.
         */
        *committed = 1;
        (void)snprintf(explanation, sizeof explanation,
                       "the change is committed but %s could not be flushed to disk "
                       "(%s); `slopuser repair` or the next edit completes it",
                       intent_path, strerror(saved));
        explained = saved;
        errno = saved;
        return -1;
    }
    *committed = 1;
    for (i = 0; i < count; i++) {
        if (publish_file(files[i].temporary, files[i].target, &renamed) != 0) {
            int saved = errno;

            (void)snprintf(explanation, sizeof explanation,
                           "the change is committed but %s could not be %s (%s); "
                           "`slopuser repair` or the next edit completes it",
                           files[i].target,
                           renamed ? "flushed to disk" : "replaced", strerror(saved));
            explained = saved;
            errno = saved;
            return -1;
        }
    }
    if (unlink(intent_path) != 0 || sync_parent(intent_path) != 0) {
        int saved = errno;

        (void)snprintf(explanation, sizeof explanation,
                       "the change is complete but %s could not be removed, or its "
                       "removal flushed to disk (%s); `slopuser repair` or the next "
                       "edit removes it", intent_path,
                       strerror(saved));
        explained = saved;
        errno = saved;
        return -1;
    }
    return 0;

unstage:
    {
        int saved = errno;

        for (i = 0; i < staged; i++)
            (void)unlink(files[i].temporary);
        errno = saved;
    }
    return -1;
}

static int bad_intent(const char *path, const char *reason)
{
    (void)snprintf(explanation, sizeof explanation,
                   "%s: %s; an interrupted change cannot be finished automatically, "
                   "inspect the record and the files it names by hand", path, reason);
    explained = EINVAL;
    errno = EINVAL;
    return -1;
}

/*
 * Finish an interrupted multi-file change (D-083): with the exclusive lock held,
 * publish, in the recorded order, every staged file the intent record names that still
 * exists, then remove the record. A file that no longer exists was already published:
 * commit_files() makes the staged names durable before the record exists and never
 * discards a staged file once the record is in place. `*published` counts the files
 * published now and `*record_removed` says a record was found and removed, so the
 * caller can tell a change finished now from one that was already complete.
 * The record and each staged file must pass the same checks as the database files
 * (regular, not a symlink; owned by root and not group/world-writable in the installed
 * tools) and each staged file is validated with the readers' parser before it is
 * renamed. Anything unexpected fails closed: no edit runs until it is repaired by hand.
 */
static int recover_intent(const char *root, unsigned long *published,
                          int *record_removed)
{
    char intent_path[4096];
    struct text_file record;
    char names[3][8];
    char temporaries[3][64];
    size_t count = 0;
    const char *line;
    size_t i;
    int renamed;

    *published = 0;
    *record_removed = 0;
    if (db_etc_path(intent_path, sizeof intent_path, root, DB_INTENT_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (db_read(intent_path, &record) != 0) {
        int saved = errno;

        (void)snprintf(explanation, sizeof explanation, "cannot read %s: %s",
                       intent_path, strerror(saved));
        explained = saved;
        errno = saved;
        return -1;
    }
    if (!record.exists)
        return 0;
    if (record.length < sizeof DB_INTENT_HEADER - 1 ||
        memcmp(record.data, DB_INTENT_HEADER, sizeof DB_INTENT_HEADER - 1) != 0) {
        file_free(&record);
        return bad_intent(intent_path, "not an intent record");
    }
    line = record.data + sizeof DB_INTENT_HEADER - 1;
    while (*line != '\0') {
        const char *end = strchr(line, '\n');
        const char *space = end == NULL ? NULL : memchr(line, ' ', (size_t)(end - line));
        size_t name_length;
        size_t temporary_length;
        size_t j;

        if (space == NULL || count == 3) {
            file_free(&record);
            return bad_intent(intent_path, "malformed line");
        }
        name_length = (size_t)(space - line);
        temporary_length = (size_t)(end - space - 1);
        if (name_length >= sizeof names[0] ||
            temporary_length >= sizeof temporaries[0]) {
            file_free(&record);
            return bad_intent(intent_path, "malformed line");
        }
        memcpy(names[count], line, name_length);
        names[count][name_length] = '\0';
        memcpy(temporaries[count], space + 1, temporary_length);
        temporaries[count][temporary_length] = '\0';
        if (kind_of(names[count]) == 0 ||
            !is_temporary_name(temporaries[count], names[count])) {
            file_free(&record);
            return bad_intent(intent_path, "unexpected file name");
        }
        for (j = 0; j < count; j++) {
            if (strcmp(names[j], names[count]) == 0) {
                file_free(&record);
                return bad_intent(intent_path, "a file is named twice");
            }
        }
        count++;
        line = end + 1;
    }
    file_free(&record);
    if (count == 0)
        return bad_intent(intent_path, "no files");

    for (i = 0; i < count; i++) {
        char staged[4096];
        char target[4096];
        struct stat st;
        struct text_file contents;

        if (db_etc_path(staged, sizeof staged, root, temporaries[i]) != 0 ||
            db_etc_path(target, sizeof target, root, names[i]) != 0) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (lstat(staged, &st) != 0) {
            if (errno == ENOENT)
                continue;
            return -1;
        }
        if (!S_ISREG(st.st_mode))
            return bad_intent(staged, "not a regular file");
        if (db_read(staged, &contents) != 0) {
            int saved = errno;

            (void)snprintf(explanation, sizeof explanation, "cannot read %s: %s",
                           staged, strerror(saved));
            explained = saved;
            errno = saved;
            return -1;
        }
        if (check_contents(target, kind_of(names[i]), contents.data, contents.length)
            != 0) {
            file_free(&contents);
            return -1;
        }
        file_free(&contents);
        if (publish_file(staged, target, &renamed) != 0)
            return -1;
        (*published)++;
    }
    if (unlink(intent_path) != 0 || sync_parent(intent_path) != 0)
        return -1;
    *record_removed = 1;
    return 0;
}

static unsigned long lock_wait_seconds(void)
{
#if defined(SLOPUSER_TEST) || defined(SLOPPASSWD_TEST)
    /* Test builds only: a shorter wait keeps the lock-timeout tests fast. */
    const char *value = getenv("SLOPUSER_TEST_LOCK_WAIT");
    unsigned long number;

    if (value != NULL && db_parse_uint(value, 600, &number) == 0)
        return number;
#endif
    return DB_LOCK_WAIT_SECONDS;
}

/*
 * Take the flock without blocking forever: retry every 50 ms and give up with ETIMEDOUT
 * after lock_wait_seconds(). A holder that is stopped or hung can then delay an edit,
 * but never block one indefinitely (D-083).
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
     * (D-083). SIGKILL and SIGSTOP cannot be blocked.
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
        recovery->published = 0;
        recovery->record_removed = 0;
        recovery->removed = 0;
    }
    {
        unsigned long removed = 0;
        unsigned long published = 0;
        int record_removed = 0;

        /* First finish a committed change: its staged files look like leftovers. */
        if (recover_intent(root, &published, &record_removed) != 0) {
            int saved = errno;

            db_unlock();
            errno = saved;
            return -1;
        }
        if (recovery != NULL) {
            recovery->published = published;
            recovery->record_removed = record_removed;
        }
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

/*
 * The highest user and group ID of all accounts and groups that were deleted (#586). Files
 * of them may still be on the disk, so a new one gets a higher ID, unless root names one.
 * The file has the header and the line "UID GID", and is written only by remember_ids().
 */
struct used_ids {
    unsigned long uid;
    unsigned long gid;
};

static int format_ids(const struct used_ids *ids, char *out, size_t size)
{
    return snprintf(out, size, DB_IDS_HEADER "%lu %lu\n", ids->uid, ids->gid);
}

/* Without the file no ID was used. A file with anything but the exact bytes that
 * format_ids() gives is refused with EINVAL. */
static int read_ids(const char *path, struct used_ids *ids)
{
    static const char header[] = DB_IDS_HEADER;
    struct text_file file;
    char expected[80];
    char text[80];
    char *uid;
    char *gid;
    char *end;

    ids->uid = DB_ID_FLOOR;
    ids->gid = DB_ID_FLOOR;
    if (db_read(path, &file) != 0)
        return -1;
    if (!file.exists)
        return 0;
    if (file.length < sizeof header - 1 || file.length >= sizeof text ||
        memcmp(file.data, header, sizeof header - 1) != 0) {
        free(file.data);
        errno = EINVAL;
        return -1;
    }
    memcpy(text, file.data, file.length + 1);
    free(file.data);
    uid = text + sizeof header - 1;
    gid = strchr(uid, ' ');
    end = strchr(uid, '\n');
    if (gid == NULL || end == NULL || gid > end)
        goto invalid;
    *gid++ = '\0';
    *end = '\0';
    if (db_parse_uint(uid, 4294967294UL, &ids->uid) != 0 ||
        db_parse_uint(gid, 4294967294UL, &ids->gid) != 0 ||
        ids->uid < DB_ID_FLOOR || ids->gid < DB_ID_FLOOR)
        goto invalid;
    /* Put the two separators back and compare: no other spelling, nothing after it. */
    gid[-1] = ' ';
    *end = '\n';
    if (format_ids(ids, expected, sizeof expected) < 0 || strcmp(text, expected) != 0)
        goto invalid;
    return 0;

invalid:
    errno = EINVAL;
    return -1;
}

static const char *ids_reason(int error)
{
    return error == EINVAL ? "not as slopuser writes it; remove it if no files of deleted "
                             "users and groups are left" : strerror(error);
}

/* The path of the record in `path`, and what is in it. */
static int load_ids(const char *root, char *path, size_t size, struct used_ids *ids)
{
    int saved;

    if (db_etc_path(path, size, root, DB_IDS_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (read_ids(path, ids) == 0)
        return 0;
    saved = errno;
    (void)snprintf(explanation, sizeof explanation, "%s: %s", path, ids_reason(saved));
    explained = saved;
    errno = saved;
    return -1;
}

/* Record the IDs of what is going to be deleted, before it is deleted: after a crash in
 * between an ID may be passed over, but none is given twice. */
static int remember_ids(const char *root, unsigned long uid, unsigned long gid)
{
    struct used_ids ids;
    char path[4096];
    char text[80];
    int length;

    if (load_ids(root, path, sizeof path, &ids) != 0)
        return -1;
    if (uid <= ids.uid && gid <= ids.gid)
        return 0;
    if (uid > ids.uid)
        ids.uid = uid;
    if (gid > ids.gid)
        ids.gid = gid;
    length = format_ids(&ids, text, sizeof text);
    if (length < 0 || (size_t)length >= sizeof text) {
        errno = EOVERFLOW;
        return -1;
    }
    return db_write_atomic(path, text, (size_t)length, 0600);
}

long db_check_leftovers(const char *root, db_leftover_fn report, void *context)
{
    char path[4096];
    struct used_ids ids;
    struct stat st;
    DIR *dir;
    struct dirent *entry;
    long problems = 0;
    int saved = 0;

    if (db_etc_path(path, sizeof path, root, DB_INTENT_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (lstat(path, &st) == 0) {
        report(context, path, "an interrupted account change is pending; "
                              "`slopuser repair` or the next edit completes it");
        problems++;
    } else if (errno != ENOENT) {
        return -1;
    }
    if (db_etc_path(path, sizeof path, root, DB_IDS_NAME) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (read_ids(path, &ids) != 0) {
        report(context, path, ids_reason(errno));
        problems++;
    }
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
                                  "`slopuser repair` or the next edit applies or removes it");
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
    return db_parse_uint(buffer, 4294967294UL, value);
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

    if (!auth_valid_name(name))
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

    if (!auth_valid_name(name))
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
    struct used_ids ids;
    char path[4096];
    unsigned long maximum;
    char *line;

    if (load_ids(root, path, sizeof path, &ids) != 0 ||
        user_line(path, sizeof path, root) != 0)
        return -1;
    maximum = ids.uid;
    if (db_read(path, &file) != 0)
        return -1;
    for (line = file.data; line != NULL && *line != '\0'; ) {
        char *end = strchr(line, '\n');
        size_t line_length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long id;

        if (line_length > 0 && field_is_uint(line, line_length, 2, &id) == 0 &&
            id > maximum)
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
    struct used_ids ids;
    char path[4096];
    unsigned long maximum;
    char *line;

    if (load_ids(root, path, sizeof path, &ids) != 0 ||
        group_line(path, sizeof path, root) != 0)
        return -1;
    maximum = ids.gid;
    if (db_read(path, &file) != 0)
        return -1;
    for (line = file.data; line != NULL && *line != '\0'; ) {
        char *end = strchr(line, '\n');
        size_t line_length = end == NULL ? strlen(line) : (size_t)(end - line);
        unsigned long id;

        if (line_length > 0 && field_is_uint(line, line_length, 2, &id) == 0 &&
            id > maximum)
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

    time_t now = aging_time();
    if (now < 0)
        return -1;
    long today = now / 86400;
    if (!auth_valid_name(name) || shadow_line(path, sizeof path, root) != 0)
        return -1;
    if (!db_user_exists(root, name)) {
        errno = ENOENT;
        return -1;
    }
    if (db_read(path, &file) != 0)
        return -1;
    line = find_line(&file, name, &length);
    if (line == NULL) {
        if (snprintf(replacement, sizeof replacement, "%s:%s:%ld:0:99999:7:::\n",
                     name, hash, today) < 0)
            goto fail;
        if (append_line(&file, replacement) != 0)
            goto fail;
    } else {
        if (field(line, length, 2, &start, &field_length) != 0) {
            errno = EINVAL;
            goto fail;
        }
        size_t suffix = (size_t)(start - line) + field_length;
        int n = snprintf(replacement, sizeof replacement, "%s:%s:%ld", name, hash, today);
        if (n < 0 || (size_t)n >= sizeof replacement ||
            length - suffix >= sizeof replacement - (size_t)n) {
            errno = E2BIG;
            goto fail;
        }
        memcpy(replacement + n, line + suffix, length - suffix);
        replacement[n + length - suffix] = '\0';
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

    if (!auth_valid_name(name) || shadow_line(path, sizeof path, root) != 0)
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

    if (!auth_valid_name(name) || shadow_line(path, sizeof path, root) != 0)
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

    if (!auth_valid_name(name) || group_line(path, sizeof path, root) != 0) {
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

    if (!auth_valid_name(name) || group_line(path, sizeof path, root) != 0)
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
    if (remember_ids(root, 0, gid) != 0 ||
        db_write_database(path, SLOP_USERDB_GROUP, file.data, file.length, 0644) != 0)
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

/* What prepare_home() changed, so a failed add can undo it. */
struct home_change {
    int created;
    int chowned;
    uid_t old_uid;
    gid_t old_gid;
};

/*
 * Create the home directory (or adopt an existing one that is not a symlink) and give
 * it to the new account, before the account is committed: after the commit point
 * nothing can fail except publishing (D-083). The test builds cannot chown.
 */
static int prepare_home(const char *home, uid_t uid, gid_t gid,
                        struct home_change *change)
{
    struct stat st;

    change->created = 0;
    change->chowned = 0;
    if (lstat(home, &st) != 0) {
        if (errno != ENOENT || mkdir(home, 0700) != 0)
            return -1;
        change->created = 1;
    } else if (S_ISLNK(st.st_mode)) {
        errno = ELOOP;
        return -1;
    } else {
        change->old_uid = st.st_uid;
        change->old_gid = st.st_gid;
    }
#if !defined(SLOPUSER_TEST) && !defined(SLOPPASSWD_TEST)
    if (chown(home, uid, gid) != 0)
        return -1;
    change->chowned = 1;
#else
    if (getenv("SLOPUSER_TEST_FAIL_CHOWN") != NULL) {
        errno = EPERM;
        return -1;
    }
    (void)uid;
    (void)gid;
#endif
    return 0;
}

static void undo_home(const char *home, const struct home_change *change)
{
    if (change->created)
        (void)rmdir(home);
    else if (change->chowned)
        (void)chown(home, change->old_uid, change->old_gid);
}

int db_add_user(const char *root, const char *name, uid_t uid, gid_t gid,
                const char *gecos, const char *home, const char *shell)
{
    struct text_file passwd = {0};
    struct text_file shadow = {0};
    struct text_file group = {0};
    struct staged_file files[3];
    struct home_change home_change;
    char passwd_path[4096];
    char shadow_path[4096];
    char group_path[4096];
    char line[4096];
    char *old;
    size_t length;
    int have_group = 0;
    int committed = 0;
    int result = -1;

    if (!auth_valid_name(name) || user_line(passwd_path, sizeof passwd_path, root) != 0 ||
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
    if (prepare_home(home, uid, gid, &home_change) != 0) {
        int saved = errno;

        undo_home(home, &home_change);
        errno = saved;
        goto fail;
    }
    /* The group and the locked shadow entry are published before the passwd line, so
     * until the change is complete the account does not exist (D-083). */
    files[0].name = "group";
    files[0].contents = &group;
    files[0].mode = 0644;
    files[1].name = "shadow";
    files[1].contents = &shadow;
    files[1].mode = 0600;
    files[2].name = "passwd";
    files[2].contents = &passwd;
    files[2].mode = 0644;
    if (commit_files(root, files, 3, &committed) != 0) {
        if (!committed) {
            int saved = errno;

            undo_home(home, &home_change);
            errno = saved;
        }
        goto fail;
    }
    result = 0;

fail:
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
    struct staged_file files[3];
    char passwd_path[4096];
    char shadow_path[4096];
    char group_path[4096];
    char *line;
    size_t length;
    unsigned long uid;
    int committed = 0;
    int result = -1;

    if (!auth_valid_name(name) || user_line(passwd_path, sizeof passwd_path, root) != 0 ||
        shadow_line(shadow_path, sizeof shadow_path, root) != 0 ||
        group_line(group_path, sizeof group_path, root) != 0)
        return -1;
    if (db_read(passwd_path, &passwd) != 0)
        return -1;
    if (db_read(shadow_path, &shadow) != 0)
        goto fail;
    if (db_read(group_path, &group) != 0)
        goto fail;

    line = find_line(&passwd, name, &length);
    if (line == NULL) {
        errno = ENOENT;
        goto fail;
    }
    if (field_is_uint(line, length, 2, &uid) != 0) {
        errno = EINVAL;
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
    /* The passwd line goes first, so the account stops existing at the first rename
     * (D-083). */
    files[0].name = "passwd";
    files[0].contents = &passwd;
    files[0].mode = 0644;
    files[1].name = "shadow";
    files[1].contents = &shadow;
    files[1].mode = 0600;
    files[2].name = "group";
    files[2].contents = &group;
    files[2].mode = 0644;
    if (remember_ids(root, uid, 0) != 0)
        goto fail;
    if (commit_files(root, files, 3, &committed) != 0)
        goto fail;
    result = 0;

fail:
    file_free(&group);
    file_free(&shadow);
    file_free(&passwd);
    return result;
}
