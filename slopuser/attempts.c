/*
 * Per-account policy for non-root passwd reauthentication
 * (issue #118, D-194).
 *
 * The state file is root-owned, mode 0600 and at most 64 KiB, with a fixed
 * header and sorted records:
 *
 *     slopuser-attempts 1
 *     NAME FAILURES LAST_UNIX_TIME
 *
 * It is always read and written under a short exclusive flock(2) on
 * .slopuser.attempts.lock and replaced atomically through write_state_atomic().
 * A byte-range record lock on the same lock file (one byte chosen by a hash
 * of the account name) is held for the duration of one account's password
 * verification, so concurrent attempts for that account serialize and see
 * each other's failure updates. The state lock itself is released before
 * PBKDF2 runs. fcntl(2) locks are released automatically when the process
 * exits or is killed.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#ifdef SLOPPASSWD_TEST
#include <signal.h>
#endif
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "attempts.h"
#include "auth.h"
#include "slopcrypto.h"

#define ATTEMPTS_STATE_NAME ".slopuser.attempts"
#define ATTEMPTS_LOCK_NAME ".slopuser.attempts.lock"
#define ATTEMPTS_TIME_MAX 999999999999ULL
#define ATTEMPTS_LINE_MAX 320
#define ATTEMPTS_LOCK_WAIT_DEFAULT 10UL
#define ATTEMPTS_PENDING_SLOTS (1UL << 20)

struct parsed_line {
    const char *name;
    size_t name_len;
    unsigned long failures;
    unsigned long long last;
    size_t start;
    size_t end;
};

static int valid_name(const char *name, size_t length)
{
    size_t i;

    if (length == 0 || length > AUTH_NAME_MAX)
        return 0;
    if (name[0] == '-' || name[0] == '.')
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int valid_name_string(const char *name)
{
    return name != NULL && valid_name(name, strlen(name));
}

static int compare_names(const char *a, size_t a_len, const char *b, size_t b_len)
{
    size_t common = a_len < b_len ? a_len : b_len;
    int result = memcmp(a, b, common);

    if (result != 0)
        return result;
    if (a_len < b_len)
        return -1;
    if (a_len > b_len)
        return 1;
    return 0;
}

static int parse_decimal(const char *text, size_t length, unsigned long long max,
                         unsigned long long *value)
{
    unsigned long long result = 0;
    size_t i;

    if (length == 0 || (length > 1 && text[0] == '0'))
        return -1;
    for (i = 0; i < length; i++) {
        unsigned long long digit;

        if (text[i] < '0' || text[i] > '9')
            return -1;
        digit = (unsigned long long)(text[i] - '0');
        if (result > (max - digit) / 10)
            return -1;
        result = result * 10 + digit;
    }
    *value = result;
    return 0;
}

static int parse_line(const char *data, size_t length, size_t start,
                      struct parsed_line *line)
{
    const char *text = data + start;
    const char *newline;
    const char *first_space;
    const char *second_space;
    size_t line_length;
    size_t name_len;
    size_t count_length;
    size_t time_length;
    unsigned long long value;

    if (start >= length) {
        errno = EINVAL;
        return -1;
    }
    newline = memchr(text, '\n', length - start);
    if (newline == NULL) {
        errno = EINVAL;
        return -1;
    }
    line_length = (size_t)(newline - text);
    if (line_length == 0 || line_length > ATTEMPTS_LINE_MAX) {
        errno = EINVAL;
        return -1;
    }
    first_space = memchr(text, ' ', line_length);
    if (first_space == NULL) {
        errno = EINVAL;
        return -1;
    }
    name_len = (size_t)(first_space - text);
    if (!valid_name(text, name_len)) {
        errno = EINVAL;
        return -1;
    }
    second_space = memchr(first_space + 1, ' ',
                          line_length - name_len - 1);
    if (second_space == NULL) {
        errno = EINVAL;
        return -1;
    }
    count_length = (size_t)(second_space - (first_space + 1));
    if (parse_decimal(first_space + 1, count_length,
                      AUTH_ATTEMPTS_FAILURE_CAP, &value) != 0 ||
        value == 0) {
        errno = EINVAL;
        return -1;
    }
    line->failures = (unsigned long)value;
    time_length = (size_t)(newline - (second_space + 1));
    if (parse_decimal(second_space + 1, time_length, ATTEMPTS_TIME_MAX,
                      &value) != 0) {
        errno = EINVAL;
        return -1;
    }
    line->last = value;
    line->name = text;
    line->name_len = name_len;
    line->start = start;
    line->end = start + line_length + 1;
    return 0;
}

/* Validate the whole file (header, sorted unique records, field syntax) and
 * copy the target account's record, if present, into `target`. */
static int validate_state(const char *data, size_t length, const char *target,
                          struct parsed_line *target_line)
{
    static const char header[] = AUTH_ATTEMPTS_HEADER;
    size_t header_length = sizeof header - 1;
    const char *previous = NULL;
    size_t previous_len = 0;
    size_t position = header_length;

    memset(target_line, 0, sizeof *target_line);
    if (length < header_length ||
        memcmp(data, header, header_length) != 0) {
        errno = EINVAL;
        return -1;
    }
    while (position < length) {
        struct parsed_line line;

        if (parse_line(data, length, position, &line) != 0)
            return -1;
        if (previous != NULL &&
            compare_names(previous, previous_len, line.name, line.name_len) >= 0) {
            errno = EINVAL;
            return -1;
        }
        if (target != NULL && line.name_len == strlen(target) &&
            memcmp(line.name, target, line.name_len) == 0)
            *target_line = line;
        previous = line.name;
        previous_len = line.name_len;
        position = line.end;
    }
    return 0;
}

static int make_path(char *out, size_t size, const char *root, const char *name)
{
    int written = snprintf(out, size, "%s/%s", root, name);

    if (written < 0 || (size_t)written >= size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static unsigned long lock_wait_seconds(void)
{
#if defined(SLOPUSER_TEST) || defined(SLOPPASSWD_TEST)
    const char *text = getenv("SLOPUSER_TEST_LOCK_WAIT");

    if (text != NULL) {
        unsigned long long value;

        if (parse_decimal(text, strlen(text), 600, &value) == 0)
            return (unsigned long)value;
    }
#endif
    return ATTEMPTS_LOCK_WAIT_DEFAULT;
}

static int elapsed_seconds(const struct timespec *start, const struct timespec *now,
                           unsigned long long *seconds)
{
    long long diff;

    diff = (long long)(now->tv_sec - start->tv_sec);
    if (diff < 0)
        return -1;
    *seconds = (unsigned long long)diff;
    return 0;
}

static int open_lock_file(const char *path, int allow_nonroot_owner)
{
    struct stat st;
    int fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    int saved = 0;

    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0) {
        saved = errno;
    } else if (!S_ISREG(st.st_mode)) {
        saved = EINVAL;
    } else if (st.st_nlink != 1) {
        saved = EPERM;
    } else if (fchmod(fd, 0600) != 0 ||
               (!allow_nonroot_owner && fchown(fd, 0, 0) != 0)) {
        saved = errno;
    }
    if (saved != 0) {
        (void)close(fd);
        errno = saved;
        return -1;
    }
    return fd;
}

static int wait_for_flock(int fd, int operation)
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
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
            elapsed_seconds(&start, &now, &waited) != 0)
            return -1;
        if (waited >= limit) {
            errno = ETIMEDOUT;
            return -1;
        }
        pause.tv_sec = 0;
        pause.tv_nsec = 50000000L;
        (void)nanosleep(&pause, NULL);
    }
}

static off_t account_slot(const char *name)
{
    unsigned long long hash = 1469598103934665603ULL;
    const unsigned char *bytes = (const unsigned char *)name;
    size_t i;

    for (i = 0; bytes[i] != '\0'; i++) {
        hash ^= (unsigned long long)bytes[i];
        hash *= 1099511628211ULL;
    }
    return (off_t)(hash % ATTEMPTS_PENDING_SLOTS);
}

static int wait_for_pending(int fd, const char *name)
{
    struct flock lock;
    struct timespec start;
    off_t slot = account_slot(name);
    unsigned long limit = lock_wait_seconds();

    memset(&lock, 0, sizeof lock);
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = slot;
    lock.l_len = 1;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
        return -1;
    for (;;) {
        struct timespec now;
        struct timespec pause;
        unsigned long long waited;

        if (fcntl(fd, F_SETLK, &lock) == 0)
            return 0;
        if (errno != EACCES && errno != EAGAIN && errno != EINTR)
            return -1;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
            elapsed_seconds(&start, &now, &waited) != 0)
            return -1;
        if (waited >= limit) {
            errno = ETIMEDOUT;
            return -1;
        }
        pause.tv_sec = 0;
        pause.tv_nsec = 50000000L;
        (void)nanosleep(&pause, NULL);
    }
}

static int read_all(int fd, char *buffer, size_t size)
{
    size_t used = 0;

    while (used < size) {
        ssize_t got = read(fd, buffer + used, size - used);

        if (got < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (got == 0)
            return -1;
        used += (size_t)got;
    }
    return 0;
}

/* Read and validate the state file under the state lock. Missing file is an
 * empty state. On success *data is a heap copy (or NULL when missing). */
static int read_state(const char *path, const char *name, int allow_nonroot_owner,
                      char **data, size_t *length, int *exists,
                      struct parsed_line *target)
{
    struct stat st;
    char *buffer;
    size_t size;
    int fd;
    int saved;

    *data = NULL;
    *length = 0;
    *exists = 0;
    memset(target, 0, sizeof *target);
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    if (fstat(fd, &st) != 0) {
        saved = errno;
        (void)close(fd);
        errno = saved;
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        (void)close(fd);
        errno = EINVAL;
        return -1;
    }
    if (st.st_nlink != 1) {
        (void)close(fd);
        errno = EPERM;
        return -1;
    }
    if (!allow_nonroot_owner && st.st_uid != 0) {
        (void)close(fd);
        errno = EPERM;
        return -1;
    }
    if ((st.st_mode & (mode_t)07777) != 0600) {
        (void)close(fd);
        errno = EPERM;
        return -1;
    }
    if (st.st_size < 0 || (unsigned long long)st.st_size > AUTH_ATTEMPTS_FILE_MAX) {
        (void)close(fd);
        errno = E2BIG;
        return -1;
    }
    size = (size_t)st.st_size;
    buffer = malloc(size + 1);
    if (buffer == NULL) {
        (void)close(fd);
        errno = ENOMEM;
        return -1;
    }
    if (size > 0 && read_all(fd, buffer, size) != 0) {
        saved = errno != 0 ? errno : EINVAL;
        (void)close(fd);
        free(buffer);
        errno = saved;
        return -1;
    }
    if (close(fd) != 0) {
        saved = errno;
        free(buffer);
        errno = saved;
        return -1;
    }
    buffer[size] = '\0';
    if (validate_state(buffer, size, name, target) != 0) {
        saved = errno;
        free(buffer);
        errno = saved;
        return -1;
    }
    *data = buffer;
    *length = size;
    *exists = 1;
    return 0;
}

static int entry_stale(time_t now, unsigned long long last)
{
    unsigned long long current = (unsigned long long)now;

    /* A future timestamp (clock step or tampering) must never lock an account
     * forever: treat it as an old record that is reset on the next write. */
    if (last > current)
        return 1;
    return current - last >= AUTH_ATTEMPTS_RESET_SECONDS;
}

unsigned long auth_attempt_cooldown(unsigned long failures)
{
    unsigned long shift;
    unsigned long seconds = 30;

    if (failures < AUTH_ATTEMPTS_FAILURES_BEFORE_COOLDOWN)
        return 0;
    shift = failures - AUTH_ATTEMPTS_FAILURES_BEFORE_COOLDOWN;
    if (shift >= 4)
        return AUTH_ATTEMPTS_COOLDOWN_MAX;
    seconds <<= shift;
    if (seconds > AUTH_ATTEMPTS_COOLDOWN_MAX)
        seconds = AUTH_ATTEMPTS_COOLDOWN_MAX;
    return seconds;
}

static int append_bytes(char *out, size_t *used, const char *bytes, size_t length)
{
    if (length > AUTH_ATTEMPTS_FILE_MAX - *used) {
        errno = E2BIG;
        return -1;
    }
    memcpy(out + *used, bytes, length);
    *used += length;
    return 0;
}

/* Build the new state contents from validated old contents. When
 * `add_failure` is set the target record is replaced (or appended) in sorted
 * order; otherwise it is removed. With `prune_stale`, records 15 minutes old
 * are dropped too. */
static int build_state(const char *old_data, size_t old_length, int old_exists,
                       const char *name, int add_failure,
                       unsigned long new_failures, unsigned long long new_last,
                       time_t now, int prune_stale, char **out_data,
                       size_t *out_length, int *changed)
{
    static const char header[] = AUTH_ATTEMPTS_HEADER;
    size_t header_length = sizeof header - 1;
    size_t position = header_length;
    size_t used = 0;
    int inserted = 0;
    char *out;

    *out_data = NULL;
    *out_length = 0;
    *changed = 0;
    out = malloc(AUTH_ATTEMPTS_FILE_MAX + 1);
    if (out == NULL) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(out, header, header_length);
    used = header_length;
    if (old_exists) {
        while (position < old_length) {
            struct parsed_line line;
            int is_target;
            int stale;
            int keep;

            if (parse_line(old_data, old_length, position, &line) != 0)
                goto fail;
            position = line.end;
            is_target = line.name_len == strlen(name) &&
                        memcmp(line.name, name, line.name_len) == 0;
            stale = prune_stale && entry_stale(now, line.last);
            if (is_target)
                *changed = 1;
            if (stale)
                *changed = 1;
            keep = !is_target && !stale;
            if (add_failure && !inserted &&
                compare_names(name, strlen(name), line.name, line.name_len) <= 0) {
                char record[AUTH_NAME_MAX + 64];
                int written = snprintf(record, sizeof record, "%s %lu %llu\n",
                                       name, new_failures, new_last);

                if (written < 0 || (size_t)written >= sizeof record ||
                    append_bytes(out, &used, record, (size_t)written) != 0)
                    goto fail;
                inserted = 1;
            }
            if (keep &&
                append_bytes(out, &used, old_data + line.start,
                             line.end - line.start) != 0)
                goto fail;
        }
    }
    if (add_failure && !inserted) {
        char record[AUTH_NAME_MAX + 64];
        int written = snprintf(record, sizeof record, "%s %lu %llu\n", name,
                               new_failures, new_last);

        if (written < 0 || (size_t)written >= sizeof record ||
            append_bytes(out, &used, record, (size_t)written) != 0)
            goto fail;
        inserted = 1;
    }
    if (add_failure)
        *changed = 1;
    out[used] = '\0';
    *out_data = out;
    *out_length = used;
    return 0;
fail:
    {
        int saved = errno;

        free(out);
        errno = saved;
        return -1;
    }
}

/* 1 when `name` is exactly ".slopuser.attempts.tmp.<1-10 digits>.<16 lowercase hex>". */
static int is_state_temporary(const char *name)
{
    static const char prefix[] = ATTEMPTS_STATE_NAME ".tmp.";
    size_t prefix_len = sizeof prefix - 1;
    size_t digits = 0;
    size_t i;

    if (strncmp(name, prefix, prefix_len) != 0)
        return 0;
    name += prefix_len;
    while (name[digits] >= '0' && name[digits] <= '9')
        digits++;
    if (digits == 0 || digits > 10 || name[digits] != '.')
        return 0;
    name += digits + 1;
    for (i = 0; i < 16; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') ||
              (name[i] >= 'a' && name[i] <= 'f')))
            return 0;
    }
    return name[16] == '\0';
}

/* Remove temporary files a killed writer left behind. The caller holds the state
 * lock, and every writer creates its temporary name only while holding it. */
static int cleanup_stale_state(const char *root)
{
    DIR *dir;
    struct dirent *entry;
    int removed = 0;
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
            saved = errno;
            break;
        }
        if (!is_state_temporary(entry->d_name))
            continue;
        if (make_path(path, sizeof path, root, entry->d_name) != 0) {
            saved = errno;
            break;
        }
        if (lstat(path, &st) != 0) {
            if (errno == ENOENT)
                continue;
            saved = errno;
            break;
        }
        if (!S_ISREG(st.st_mode))
            continue;
        if (unlink(path) != 0) {
            if (errno == ENOENT)
                continue;
            saved = errno;
            break;
        }
        removed++;
    }
    if (closedir(dir) != 0 && saved == 0)
        saved = errno;
    if (saved == 0 && removed > 0) {
        int fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

        if (fd < 0)
            return -1;
        if (fsync(fd) != 0) {
            saved = errno;
            (void)close(fd);
            errno = saved;
            return -1;
        }
        if (close(fd) != 0)
            return -1;
    }
    if (saved != 0) {
        errno = saved;
        return -1;
    }
    return 0;
}

static int write_all_state(int fd, const char *data, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t written = write(fd, data + done, length - done);

        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return -1;
        done += (size_t)written;
    }
    return 0;
}

static int sync_directory(const char *path)
{
    char directory[4096];
    const char *slash;
    int fd;
    int saved;

    if (strlen(path) >= sizeof directory) {
        errno = ENAMETOOLONG;
        return -1;
    }
    strcpy(directory, path);
    slash = strrchr(directory, '/');
    if (slash == NULL)
        strcpy(directory, ".");
    else if (slash == directory)
        directory[1] = '\0';
    else
        directory[slash - directory] = '\0';
    fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fsync(fd) != 0) {
        saved = errno;
        (void)close(fd);
        errno = saved;
        return -1;
    }
    return close(fd);
}

/* Replace the state file atomically (mode 0600, fsync, rename, directory
 * fsync), preserving the owner of an existing file. */
static int write_state_atomic(const char *path, const char *data, size_t length,
                              int allow_nonroot_owner)
{
    static const char digits[] = "0123456789abcdef";
    unsigned char random[8];
    char suffix[17];
    char temporary[4096];
    struct stat source;
    uid_t owner;
    gid_t group;
    int source_fd;
    int fd;
    int saved;
    size_t i;
    int written;

    source_fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (source_fd >= 0) {
        if (fstat(source_fd, &source) != 0) {
            saved = errno;
            (void)close(source_fd);
            errno = saved;
            return -1;
        }
        if (!S_ISREG(source.st_mode)) {
            (void)close(source_fd);
            errno = EINVAL;
            return -1;
        }
        if (source.st_nlink != 1 ||
            (!allow_nonroot_owner && source.st_uid != 0) ||
            (source.st_mode & (mode_t)07777) != 0600) {
            (void)close(source_fd);
            errno = EPERM;
            return -1;
        }
        owner = source.st_uid;
        group = allow_nonroot_owner ? source.st_gid : 0;
        (void)close(source_fd);
    } else if (errno == ENOENT) {
        owner = geteuid();
        group = allow_nonroot_owner ? getegid() : 0;
    } else {
        return -1;
    }
    if (slop_getrandom(random, sizeof random) != 0)
        return -1;
    for (i = 0; i < sizeof random; i++) {
        suffix[2 * i] = digits[random[i] >> 4];
        suffix[2 * i + 1] = digits[random[i] & 15];
    }
    suffix[16] = '\0';
    written = snprintf(temporary, sizeof temporary, "%s.tmp.%ld.%s", path,
                       (long)getpid(), suffix);
    if (written < 0 || (size_t)written >= sizeof temporary) {
        errno = ENAMETOOLONG;
        return -1;
    }
    fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    if (fchown(fd, owner, group) != 0 || fchmod(fd, 0600) != 0 ||
        write_all_state(fd, data, length) != 0 || fsync(fd) != 0) {
        saved = errno;
        (void)close(fd);
        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    if (close(fd) != 0) {
        saved = errno;
        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    if (rename(temporary, path) != 0) {
        saved = errno;
        (void)unlink(temporary);
        errno = saved;
        return -1;
    }
    /* The replacement is in place even if flushing the directory fails. */
    return sync_directory(path);
}

static int attempt_begin(const char *root, const char *name, int allow_nonroot_owner,
                         int use_wall_clock, time_t now, struct auth_attempt *attempt)
{
    char lock_path[4096];
    char state_path[4096];
    char *data = NULL;
    size_t length = 0;
    int exists = 0;
    struct parsed_line target;
    int fd;
    int result = -1;
    int saved;
    int cooldown = 0;

    if (attempt == NULL)
        return errno = EINVAL, -1;
    attempt->lock_fd = -1;
    if (root == NULL || !valid_name_string(name) ||
        (!use_wall_clock && now < 0)) {
        errno = EINVAL;
        return -1;
    }
    if (auth_dir_is_safe(root, allow_nonroot_owner) != 0)
        return -1;
    if (make_path(lock_path, sizeof lock_path, root, ATTEMPTS_LOCK_NAME) != 0 ||
        make_path(state_path, sizeof state_path, root, ATTEMPTS_STATE_NAME) != 0)
        return -1;
    fd = open_lock_file(lock_path, allow_nonroot_owner);
    if (fd < 0)
        return -1;
    if (wait_for_pending(fd, name) != 0 || wait_for_flock(fd, LOCK_EX) != 0)
        goto cleanup;
    if (use_wall_clock) {
        now = time(NULL);
        if (now == (time_t)-1) {
            errno = EIO;
            goto cleanup;
        }
    }
    if (cleanup_stale_state(root) != 0 ||
        read_state(state_path, name, allow_nonroot_owner, &data, &length,
                   &exists, &target) != 0)
        goto cleanup;
    if (exists && target.name != NULL && !entry_stale(now, target.last) &&
        target.failures >= AUTH_ATTEMPTS_FAILURES_BEFORE_COOLDOWN) {
        unsigned long seconds = auth_attempt_cooldown(target.failures);
        unsigned long long elapsed = (unsigned long long)now - target.last;

        if (elapsed < (unsigned long long)seconds)
            cooldown = 1;
    }
    /* Commit the charge before the caller can learn the verification result.
     * Only success reverses it; abort, death and I/O errors fail closed. */
    if (!cooldown) {
        char *charged = NULL;
        size_t size = 0;
        int changed = 0;
        unsigned long failures = 1;

        if (exists && target.name != NULL && !entry_stale(now, target.last))
            failures = target.failures < AUTH_ATTEMPTS_FAILURE_CAP ?
                       target.failures + 1 : AUTH_ATTEMPTS_FAILURE_CAP;
        if (build_state(data, length, exists, name, 1, failures,
                        (unsigned long long)now, now, 1, &charged, &size,
                        &changed) != 0)
            goto cleanup;
        int status = write_state_atomic(state_path, charged, size, allow_nonroot_owner);
        saved = errno;
        free(charged);
        if (status != 0) {
            errno = saved;
            goto cleanup;
        }
#ifdef SLOPPASSWD_TEST
        /* Freeze after the durable charge, before releasing the global flock. */
        const char *stop = getenv("SLOPUSER_TEST_STOP_AT");
        if (stop && strcmp(stop, "charged:attempts") == 0 && kill(getpid(), SIGSTOP) != 0)
            goto cleanup;
#endif
    }
    free(data);
    data = NULL;
    if (flock(fd, LOCK_UN) != 0)
        goto cleanup;
    if (cooldown) {
        (void)close(fd);
        return 1;
    }
    attempt->lock_fd = fd;
    return 0;

cleanup:
    saved = errno;
    free(data);
    if (fd >= 0) {
        (void)flock(fd, LOCK_UN);
        (void)close(fd);
    }
    errno = saved;
    return result;
}

int auth_attempt_begin(const char *root, const char *name, int allow_nonroot_owner,
                       time_t now, struct auth_attempt *attempt)
{
    return attempt_begin(root, name, allow_nonroot_owner, 0, now, attempt);
}

int auth_attempt_begin_now(const char *root, const char *name,
                           int allow_nonroot_owner,
                           struct auth_attempt *attempt)
{
#ifdef SLOPPASSWD_TEST
    /* A parallel burst must fit inside one cooldown even on slow test builds.
     * Lock deadlines still use the real monotonic clock. */
    const char *text = getenv("SLOPUSER_TEST_ATTEMPT_TIME");
    if (text != NULL) {
        unsigned long long value;
        if (parse_decimal(text, strlen(text), ATTEMPTS_TIME_MAX, &value) != 0)
            return errno = EINVAL, -1;
        return auth_attempt_begin(root, name, allow_nonroot_owner, (time_t)value, attempt);
    }
#endif
    return attempt_begin(root, name, allow_nonroot_owner, 1, 0, attempt);
}

static int attempt_finish(const char *root, const char *name,
                          int allow_nonroot_owner, int use_wall_clock,
                          time_t now, int success, struct auth_attempt *attempt)
{
    char state_path[4096];
    char *old_data = NULL;
    char *new_data = NULL;
    size_t old_length = 0;
    size_t new_length = 0;
    int exists = 0;
    int changed = 0;
    struct parsed_line target;
    int fd;
    int saved_errno = 0;

    if (attempt == NULL || attempt->lock_fd < 0)
        return errno = EINVAL, -1;
    fd = attempt->lock_fd;
    attempt->lock_fd = -1;
    if (!success)
        return close(fd); /* The charge is already durable. */
    if (root == NULL || !valid_name_string(name) ||
        (!use_wall_clock && now < 0)) {
        (void)close(fd);
        errno = EINVAL;
        return -1;
    }
    if (auth_dir_is_safe(root, allow_nonroot_owner) != 0 ||
        make_path(state_path, sizeof state_path, root, ATTEMPTS_STATE_NAME) != 0) {
        saved_errno = errno;
        goto fail_close;
    }
    if (wait_for_flock(fd, LOCK_EX) != 0) {
        saved_errno = errno;
        goto fail_close;
    }
    if (use_wall_clock) {
        now = time(NULL);
        if (now == (time_t)-1) {
            saved_errno = EIO;
            goto fail_unlock;
        }
    }
    if (cleanup_stale_state(root) != 0 ||
        read_state(state_path, name, allow_nonroot_owner, &old_data, &old_length,
                   &exists, &target) != 0) {
        saved_errno = errno;
        goto fail_unlock;
    }
    if (build_state(old_data, old_length, exists, name, 0, 0,
                    (unsigned long long)now, now, 1, &new_data, &new_length,
                    &changed) != 0) {
        saved_errno = errno;
        goto fail_unlock;
    }
    if (changed && write_state_atomic(state_path, new_data, new_length,
                                      allow_nonroot_owner) != 0) {
        saved_errno = errno;
        goto fail_unlock;
    }
    (void)flock(fd, LOCK_UN);
    (void)close(fd);
    free(old_data);
    free(new_data);
    return 0;

fail_unlock:
    (void)flock(fd, LOCK_UN);
fail_close:
    (void)close(fd);
    free(old_data);
    free(new_data);
    errno = saved_errno;
    return -1;
}

int auth_attempt_finish(const char *root, const char *name, int allow_nonroot_owner,
                        time_t now, int success, struct auth_attempt *attempt)
{
    return attempt_finish(root, name, allow_nonroot_owner, 0, now, success,
                          attempt);
}

int auth_attempt_finish_now(const char *root, const char *name,
                            int allow_nonroot_owner, int success,
                            struct auth_attempt *attempt)
{
    return attempt_finish(root, name, allow_nonroot_owner, 1, 0, success,
                          attempt);
}

void auth_attempt_abort(struct auth_attempt *attempt)
{
    if (attempt != NULL && attempt->lock_fd >= 0) {
        (void)close(attempt->lock_fd);
        attempt->lock_fd = -1;
    }
}

static int check_or_reset(const char *root, const char *name, int allow_nonroot_owner,
                          int reset)
{
    char lock_path[4096];
    char state_path[4096];
    char *old_data = NULL;
    char *new_data = NULL;
    size_t old_length = 0;
    size_t new_length = 0;
    int exists = 0;
    int changed = 0;
    struct parsed_line target;
    int fd = -1;
    int result = -1;
    int saved;

    if (root == NULL || !valid_name_string(name)) {
        errno = EINVAL;
        return -1;
    }
    if (auth_dir_is_safe(root, allow_nonroot_owner) != 0)
        return -1;
    if (make_path(lock_path, sizeof lock_path, root, ATTEMPTS_LOCK_NAME) != 0 ||
        make_path(state_path, sizeof state_path, root, ATTEMPTS_STATE_NAME) != 0)
        return -1;
    fd = open_lock_file(lock_path, allow_nonroot_owner);
    if (fd < 0)
        return -1;
    if (wait_for_pending(fd, name) != 0 || wait_for_flock(fd, LOCK_EX) != 0)
        goto cleanup;
    if (cleanup_stale_state(root) != 0 ||
        read_state(state_path, name, allow_nonroot_owner, &old_data, &old_length,
                   &exists, &target) != 0)
        goto cleanup;
    if (reset && exists) {
        if (build_state(old_data, old_length, exists, name, 0, 0, 0, 0, 0,
                        &new_data, &new_length, &changed) != 0)
            goto cleanup;
        if (changed &&
            write_state_atomic(state_path, new_data, new_length,
                               allow_nonroot_owner) != 0)
            goto cleanup;
    }
    result = 0;
cleanup:
    saved = errno;
    if (fd >= 0) {
        (void)flock(fd, LOCK_UN);
        (void)close(fd);
    }
    free(old_data);
    free(new_data);
    if (result != 0)
        errno = saved;
    return result;
}

int auth_attempt_validate(const char *root, const char *name, int allow_nonroot_owner)
{
    return check_or_reset(root, name, allow_nonroot_owner, 0);
}

int auth_attempt_reset(const char *root, const char *name, int allow_nonroot_owner)
{
    return check_or_reset(root, name, allow_nonroot_owner, 1);
}
