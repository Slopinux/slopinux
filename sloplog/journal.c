/*
 * Disk-backed journal storage for sloplogd (Stage 6 #7, D-048). The format is
 * documented in journal.h; the wire protocol stays in protocol.h. There is no
 * third-party code and no memory-mapped state: every record is encoded into a
 * fixed bound, written once and fsynced.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "journal.h"

static const unsigned char journal_magic[JOURNAL_MAGIC_SIZE] = {
    'S', 'L', 'O', 'P', 'J', 'N', 'L', '1'
};

#ifdef SLOPLOG_TEST
static int test_write_error;
static int test_fsync_error;

void journal_test_fail_next_write(int error)
{
    test_write_error = error;
}

void journal_test_fail_next_fsync(int error)
{
    test_fsync_error = error;
}
#endif

static unsigned int read_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned long long read_le64(const unsigned char *p)
{
    return (unsigned long long)read_le32(p) |
           ((unsigned long long)read_le32(p + 4) << 32);
}

static void write_le32(unsigned char *p, unsigned int value)
{
    p[0] = (unsigned char)(value & 0xffU);
    p[1] = (unsigned char)((value >> 8) & 0xffU);
    p[2] = (unsigned char)((value >> 16) & 0xffU);
    p[3] = (unsigned char)((value >> 24) & 0xffU);
}

static void write_le64(unsigned char *p, unsigned long long value)
{
    write_le32(p, (unsigned int)(value & 0xffffffffULL));
    write_le32(p + 4, (unsigned int)(value >> 32));
}

unsigned int journal_crc32c(const void *data, size_t length)
{
    const unsigned char *p = data;
    unsigned int crc = 0xffffffffU;
    size_t i;

    for (i = 0; i < length; i++) {
        unsigned int bit;

        crc ^= p[i];
        for (bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (0x82f63b78U & (0U - (crc & 1U)));
    }
    return ~crc;
}

static size_t bounded_length(const char *text, size_t capacity)
{
    size_t length = 0;

    while (length < capacity && text[length] != '\0')
        length++;
    return length;
}

int journal_encode(const struct journal_record *record, unsigned char *buffer,
                   size_t capacity, size_t *length)
{
    size_t service_len = bounded_length(record->service, JOURNAL_SERVICE_MAX);
    size_t ident_len = bounded_length(record->ident, JOURNAL_IDENT_MAX);
    size_t total;
    unsigned int crc;

    if (service_len >= JOURNAL_SERVICE_MAX || ident_len >= JOURNAL_IDENT_MAX ||
        record->len > JOURNAL_DATA_MAX ||
        record->origin > JOURNAL_ORIGIN_DEVLOG ||
        record->stream > JOURNAL_STREAM_ERR) {
        errno = EINVAL;
        return -1;
    }
    total = JOURNAL_HEADER_SIZE + service_len + ident_len + record->len;
    if (total > JOURNAL_RECORD_MAX || total > 0xffffffffUL || capacity < total) {
        errno = ENOSPC;
        return -1;
    }
    memcpy(buffer, journal_magic, JOURNAL_MAGIC_SIZE);
    write_le32(buffer + 8, (unsigned int)total);
    write_le32(buffer + 12, 0);
    write_le64(buffer + 16, record->seq);
    write_le64(buffer + 24, record->timestamp_ns);
    write_le32(buffer + 32, (unsigned int)record->pid);
    write_le32(buffer + 36, (unsigned int)record->uid);
    write_le32(buffer + 40, (unsigned int)record->gid);
    buffer[44] = (unsigned char)record->origin;
    buffer[45] = (unsigned char)record->stream;
    buffer[46] = (unsigned char)service_len;
    buffer[47] = (unsigned char)ident_len;
    memcpy(buffer + JOURNAL_HEADER_SIZE, record->service, service_len);
    memcpy(buffer + JOURNAL_HEADER_SIZE + service_len, record->ident, ident_len);
    memcpy(buffer + JOURNAL_HEADER_SIZE + service_len + ident_len, record->data,
           record->len);
    crc = journal_crc32c(buffer + 16, total - 16);
    write_le32(buffer + 12, crc);
    *length = total;
    return 0;
}

int journal_decode(const unsigned char *buffer, size_t length,
                   struct journal_record *record, size_t *used)
{
    unsigned int total;
    unsigned int crc;
    size_t service_len;
    size_t ident_len;
    size_t data_len;
    size_t strings;

    if (length < JOURNAL_HEADER_SIZE ||
        memcmp(buffer, journal_magic, JOURNAL_MAGIC_SIZE) != 0) {
        errno = EINVAL;
        return -1;
    }
    total = read_le32(buffer + 8);
    if (total < JOURNAL_HEADER_SIZE || total > JOURNAL_RECORD_MAX ||
        total > length) {
        errno = EINVAL;
        return -1;
    }
    crc = read_le32(buffer + 12);
    if (crc != journal_crc32c(buffer + 16, total - 16)) {
        errno = EINVAL;
        return -1;
    }
    service_len = buffer[46];
    ident_len = buffer[47];
    if (service_len >= JOURNAL_SERVICE_MAX || ident_len >= JOURNAL_IDENT_MAX) {
        errno = EINVAL;
        return -1;
    }
    strings = service_len + ident_len;
    if (strings > total - JOURNAL_HEADER_SIZE) {
        errno = EINVAL;
        return -1;
    }
    data_len = total - JOURNAL_HEADER_SIZE - strings;
    if (data_len > JOURNAL_DATA_MAX || buffer[44] > JOURNAL_ORIGIN_DEVLOG ||
        buffer[45] > JOURNAL_STREAM_ERR) {
        errno = EINVAL;
        return -1;
    }

    memset(record, 0, sizeof *record);
    record->seq = read_le64(buffer + 16);
    record->timestamp_ns = read_le64(buffer + 24);
    record->pid = (int)read_le32(buffer + 32);
    record->uid = (uid_t)read_le32(buffer + 36);
    record->gid = (gid_t)read_le32(buffer + 40);
    record->origin = buffer[44];
    record->stream = buffer[45];
    memcpy(record->service, buffer + JOURNAL_HEADER_SIZE, service_len);
    memcpy(record->ident, buffer + JOURNAL_HEADER_SIZE + service_len, ident_len);
    if (data_len != 0)
        memcpy(record->data,
               buffer + JOURNAL_HEADER_SIZE + service_len + ident_len, data_len);
    record->len = (unsigned int)data_len;
    *used = total;
    return 0;
}

static int path_for(const struct journal_store *store, unsigned int suffix,
                    char *buffer, size_t capacity)
{
    int n;

    if (suffix == 0)
        n = snprintf(buffer, capacity, "%s/journal.log", store->dir);
    else
        n = snprintf(buffer, capacity, "%s/journal.log.%u", store->dir, suffix);
    if (n <= 0 || (size_t)n >= capacity) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

/* Set a directory's mode through an O_NOFOLLOW directory descriptor so a path
 * component swapped for a symbolic link after mkdir is not followed. */
static int set_directory_mode(const char *path, mode_t mode)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    int saved;

    if (fd < 0)
        return -1;
    if (fchmod(fd, mode) != 0) {
        saved = errno;
        (void)close(fd);
        errno = saved;
        return -1;
    }
    if (close(fd) != 0)
        return -1;
    return 0;
}

/* Create one directory with exactly `mode`: sloplogd runs with umask 077 so the
 * journal files are private, but a masked mkdir would make /var or /var/log
 * unsearchable and break a system-scope SPAM state under /var/lib/spam.
 * Intermediate parents are 0755 and existing ones are left alone; the journal
 * directory itself is 0700 (D-053), whether new or reopened. */
static int make_directory(const char *path, mode_t mode)
{
    if (mkdir(path, mode) == 0)
        return set_directory_mode(path, mode);
    if (errno != EEXIST)
        return -1;
    if (mode == 0700)
        return set_directory_mode(path, mode);
    return 0;
}

static int ensure_directory(const char *path)
{
    char copy[JOURNAL_PATH_MAX];
    char *p;
    size_t length = strlen(path);

    if (length == 0 || length >= sizeof copy) {
        errno = length == 0 ? EINVAL : ENAMETOOLONG;
        return -1;
    }
    memcpy(copy, path, length + 1);
    for (p = copy + 1; *p != '\0'; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (make_directory(copy, 0755) != 0)
            return -1;
        *p = '/';
    }
    if (make_directory(copy, 0700) != 0)
        return -1;
    return 0;
}

static void sync_directory(const char *path)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd >= 0) {
        (void)fsync(fd);
        (void)close(fd);
    }
}

/*
 * Read exactly `length` bytes. Returns 1 when complete, 0 at EOF (including
 * a truncated tail), and -1 for a read error.
 */
static int read_full(int fd, unsigned char *buffer, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t n = read(fd, buffer + done, length - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return 0;
        done += (size_t)n;
    }
    return 1;
}

/*
 * Scan one open file. A truncated or corrupt tail stops the scan at the last good
 * record boundary. With `truncate`, the file is cut back to that boundary and the
 * descriptor is left at the end ready for appends.
 */
static int scan_fd(int fd, int truncate, unsigned long long *max_seq, int *found)
{
    unsigned char buffer[JOURNAL_RECORD_MAX];
    off_t offset = 0;

    for (;;) {
        struct journal_record record;
        size_t used;
        unsigned int total;
        int status;

        status = read_full(fd, buffer, JOURNAL_HEADER_SIZE);
        if (status != 1)
            break;
        if (memcmp(buffer, journal_magic, JOURNAL_MAGIC_SIZE) != 0)
            break;
        total = read_le32(buffer + 8);
        if (total < JOURNAL_HEADER_SIZE || total > JOURNAL_RECORD_MAX)
            break;
        if (total > JOURNAL_HEADER_SIZE &&
            read_full(fd, buffer + JOURNAL_HEADER_SIZE,
                      total - JOURNAL_HEADER_SIZE) != 1)
            break;
        if (journal_decode(buffer, total, &record, &used) != 0 ||
            used != total)
            break;
        offset += (off_t)total;
        *found = 1;
        if (record.seq > *max_seq)
            *max_seq = record.seq;
    }

    if (truncate) {
        if (ftruncate(fd, offset) != 0)
            return -1;
        if (lseek(fd, offset, SEEK_SET) < 0)
            return -1;
    }
    return 0;
}

static int scan_path(const char *path, int truncate, unsigned long long *max_seq,
                     int *found)
{
    int fd;
    int status;

    fd = open(path, truncate ? O_RDWR | O_CLOEXEC | O_NOFOLLOW
                             : O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    status = scan_fd(fd, truncate, max_seq, found);
    (void)close(fd);
    return status;
}

int journal_open(struct journal_store *store, const char *dir,
                 unsigned long long max_file_size, unsigned int keep_files)
{
    char path[JOURNAL_PATH_MAX];
    struct stat st;
    unsigned long long max_seq = 0;
    unsigned int suffix;
    int found = 0;
    int status;

    memset(store, 0, sizeof *store);
    store->fd = -1;
    if (dir == NULL || strlen(dir) >= sizeof store->dir || max_file_size == 0 ||
        keep_files == 0) {
        errno = EINVAL;
        return -1;
    }
    memcpy(store->dir, dir, strlen(dir) + 1);
    store->max_file_size = max_file_size;
    store->keep_files = keep_files;
    if (ensure_directory(store->dir) != 0)
        return -1;

    if (path_for(store, 0, path, sizeof path) != 0)
        return -1;
    store->fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (store->fd < 0)
        return -1;
    if (fstat(store->fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        chmod(path, 0600) != 0) {
        int saved = errno;

        (void)close(store->fd);
        store->fd = -1;
        errno = saved == 0 ? EINVAL : saved;
        return -1;
    }
    if (scan_fd(store->fd, 1, &max_seq, &found) != 0) {
        int saved = errno;

        (void)close(store->fd);
        store->fd = -1;
        errno = saved;
        return -1;
    }
    if (fstat(store->fd, &st) != 0) {
        int saved = errno;

        (void)close(store->fd);
        store->fd = -1;
        errno = saved;
        return -1;
    }
    store->current_size = (unsigned long long)st.st_size;

    for (suffix = store->keep_files > 1 ? store->keep_files - 1 : 0; suffix > 0;
         suffix--) {
        if (path_for(store, suffix, path, sizeof path) != 0)
            continue;
        status = scan_path(path, 0, &max_seq, &found);
        if (status != 0 && errno != ENOENT) {
            int saved = errno;

            (void)close(store->fd);
            store->fd = -1;
            errno = saved;
            return -1;
        }
    }
    store->next_seq = found && max_seq == ~0ULL ? 1 : max_seq + 1;
    sync_directory(store->dir);
    return 0;
}

void journal_close(struct journal_store *store)
{
    if (store->fd >= 0)
        (void)close(store->fd);
    store->fd = -1;
}

static int write_all(int fd, const unsigned char *buffer, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t n = write(fd, buffer + done, length - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int journal_rotate(struct journal_store *store)
{
    char active[JOURNAL_PATH_MAX];
    char from[JOURNAL_PATH_MAX];
    char to[JOURNAL_PATH_MAX];
    unsigned int suffix;

    if (path_for(store, 0, active, sizeof active) != 0)
        return -1;
    if (store->keep_files <= 1) {
        if (ftruncate(store->fd, 0) != 0 || lseek(store->fd, 0, SEEK_SET) < 0)
            return -1;
        store->current_size = 0;
        (void)fsync(store->fd);
        return 0;
    }

    if (path_for(store, store->keep_files - 1, to, sizeof to) != 0)
        return -1;
    if (unlink(to) != 0 && errno != ENOENT)
        return -1;
    for (suffix = store->keep_files - 1; suffix > 1; suffix--) {
        if (path_for(store, suffix - 1, from, sizeof from) != 0 ||
            path_for(store, suffix, to, sizeof to) != 0)
            return -1;
        if (rename(from, to) != 0 && errno != ENOENT)
            return -1;
    }
    if (path_for(store, 1, to, sizeof to) != 0)
        return -1;

    if (close(store->fd) != 0) {
        store->fd = -1;
        return -1;
    }
    store->fd = -1;
    if (rename(active, to) != 0) {
        int saved = errno;

        store->fd = open(active, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        errno = saved;
        return -1;
    }
    store->fd = open(active, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW,
                     0600);
    if (store->fd < 0)
        return -1;
    if (chmod(active, 0600) != 0) {
        int saved = errno;

        (void)close(store->fd);
        store->fd = -1;
        errno = saved;
        return -1;
    }
    store->current_size = 0;
    sync_directory(store->dir);
    return 0;
}

int journal_append(struct journal_store *store, struct journal_record *record)
{
    unsigned char buffer[JOURNAL_RECORD_MAX];
    size_t length;
    int saved;

    if (store->fd < 0) {
        errno = EBADF;
        return -1;
    }
    record->seq = store->next_seq;
    if (journal_encode(record, buffer, sizeof buffer, &length) != 0)
        return -1;

    if (store->current_size != 0 &&
        (length > store->max_file_size ||
         store->current_size > store->max_file_size - length)) {
        if (journal_rotate(store) != 0) {
            store->disk_drops++;
            return -1;
        }
    }

#ifdef SLOPLOG_TEST
    if (test_write_error != 0) {
        errno = test_write_error;
        test_write_error = 0;
        goto fail;
    }
#endif
    if (write_all(store->fd, buffer, length) != 0)
        goto fail;
#ifdef SLOPLOG_TEST
    if (test_fsync_error != 0) {
        errno = test_fsync_error;
        test_fsync_error = 0;
        goto fail;
    }
#endif
    if (fsync(store->fd) != 0)
        goto fail;

    store->current_size += length;
    if (store->next_seq == ~0ULL)
        store->next_seq = 1;
    else
        store->next_seq++;
    return 0;

fail:
    saved = errno;
    (void)ftruncate(store->fd, (off_t)store->current_size);
    (void)lseek(store->fd, (off_t)store->current_size, SEEK_SET);
    store->disk_drops++;
    errno = saved;
    return -1;
}

int journal_trim(const struct journal_store *store)
{
    char path[JOURNAL_PATH_MAX];
    unsigned int i;

    for (i = store->keep_files; i < 64; i++) {
        if (path_for(store, i, path, sizeof path) != 0 ||
            (unlink(path) != 0 && errno != ENOENT))
            return -1;
    }
    return 0;
}

struct cursor {
    const struct journal_store *store;
    unsigned int remaining;
    int fd;
    struct journal_record record;
};

/* One lookahead per ring, even for an unfiltered query on a full disk.
 * A damaged tail ends only its file. */
static int advance(struct cursor *c)
{
    unsigned char buffer[JOURNAL_RECORD_MAX];
    for (;;) {
        size_t used;
        unsigned int total;
        int rc;

        if (c->fd < 0) {
            char path[JOURNAL_PATH_MAX];

            if (!c->remaining)
                return 0;
            if (path_for(c->store, --c->remaining, path, sizeof path) != 0)
                return -1;
            c->fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
            if (c->fd < 0) {
                if (errno == ENOENT)
                    continue;
                return -1;
            }
        }
        rc = read_full(c->fd, buffer, JOURNAL_HEADER_SIZE);
        if (rc == 1 && memcmp(buffer, journal_magic, JOURNAL_MAGIC_SIZE) == 0) {
            total = read_le32(buffer + 8);
            if (total >= JOURNAL_HEADER_SIZE && total <= JOURNAL_RECORD_MAX) {
                rc = read_full(c->fd, buffer + JOURNAL_HEADER_SIZE,
                               total - JOURNAL_HEADER_SIZE);
                if (rc == 1 && journal_decode(buffer, total, &c->record, &used) == 0 &&
                    used == total)
                    return 1;
            }
        }
        (void)close(c->fd);
        c->fd = -1;
        if (rc < 0)
            return -1;
    }
}

int journal_merge(const struct journal_store *first, const struct journal_store *second,
                  unsigned long long after, const char *service, const char *ident,
                  journal_visit visit, void *context)
{
    struct cursor c[2] = {
        { .store = first, .remaining = first->keep_files, .fd = -1 },
        { .store = second, .remaining = second ? second->keep_files : 0, .fd = -1 }
    };
    int have[2] = { advance(&c[0]), advance(&c[1]) };
    int result = 0;

    while (have[0] > 0 || have[1] > 0) {
        int i = !have[0] || (have[1] && c[1].record.seq < c[0].record.seq);
        const struct journal_record *r = &c[i].record;

        if (have[0] < 0 || have[1] < 0)
            break;
        if (r->seq > after &&
            (!service || (r->origin == JOURNAL_ORIGIN_MANAGED && !strcmp(service, r->service))) &&
            (!ident || (r->origin == JOURNAL_ORIGIN_DEVLOG && !strcmp(ident, r->ident)))) {
            result = visit(r, context);
            if (result != 0)
                break;
        }
        have[i] = advance(&c[i]);
    }
    for (int i = 0; i < 2; i++) {
        if (c[i].fd >= 0)
            (void)close(c[i].fd);
        if (have[i] < 0)
            result = -1;
    }
    return result;
}

int journal_walk(const struct journal_store *store, unsigned long long after,
                 const char *service, const char *ident, journal_visit visit,
                 void *context)
{
    return journal_merge(store, NULL, after, service, ident, visit, context);
}
