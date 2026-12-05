/*
 * Stage 6 crash-test writer (D-NEW-E1, test-only): sustained appends with periodic
 * fsync on the ext4 root, so the QEMU suite can kill the VM while writes are in flight
 * and check after the next boot that everything acknowledged as durable survived.
 *
 * Usage:
 *   stage6-crash-writer write DIR TAG    append records to DIR/TAG.log until killed
 *   stage6-crash-writer verify DIR TAG   check DIR/TAG.log against DIR/TAG.state
 *
 * write: DIR is created (mode 0700) if missing and DIR/TAG.log must not exist yet.
 * Record i is 64 bytes, fully determined by TAG and i. After every BATCH records the
 * log is fsynced, then DIR/TAG.state is replaced with the durable record count (write
 * a temporary file, fsync it, rename it, fsync DIR), and only then is
 * "crash-writer: TAG durable N" printed. A printed N is therefore on disk before the
 * line leaves the program. The program never stops by itself before MAX_RECORDS.
 *
 * verify: counts the records at the start of the log that are exactly right (V),
 * reads the state count (S) and the bytes after the last valid record (tail), prints
 * "crash-writer: verify TAG records=V state=S tail=T" and then "ok" or "FAIL: why".
 * It fails when the state file is missing or malformed, or when S > V (the state
 * claims records the log does not hold). Whether V and S reach the last count the
 * test saw printed is checked by the test, which knows that count.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define RECORD_SIZE 64
#define BATCH 16
#define MAX_RECORDS 1000000UL
#define MAX_TAG 16
#define MAX_DIR 200
#define PATH_SIZE (MAX_DIR + MAX_TAG + 16)

static int print_line(const char *line)
{
    size_t length = strlen(line);
    size_t done = 0;

    while (done < length) {
        ssize_t n = write(1, line + done, length - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

static int fail(const char *tag, const char *what, int error)
{
    char line[256];

    (void)snprintf(line, sizeof line, "crash-writer: %s FAIL: %s: %s\n", tag, what,
                   strerror(error));
    (void)print_line(line);
    return 1;
}

static int write_all(int fd, const char *bytes, size_t length)
{
    size_t done = 0;

    while (done < length) {
        ssize_t n = write(fd, bytes + done, length - done);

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

/* FNV-1a over the tag and the index, so a record from another tag or slot differs. */
static unsigned int record_sum(const char *tag, unsigned long index)
{
    unsigned int hash = 2166136261U;
    const char *p;

    for (p = tag; *p != '\0'; p++)
        hash = (hash ^ (unsigned char)*p) * 16777619U;
    for (int shift = 0; shift < 64; shift += 8)
        hash = (hash ^ (unsigned int)((index >> shift) & 0xffU)) * 16777619U;
    return hash;
}

static void make_record(char record[RECORD_SIZE], const char *tag, unsigned long index)
{
    int n = snprintf(record, RECORD_SIZE, "%s %010lu %08x ", tag, index,
                     record_sum(tag, index));

    /* n < RECORD_SIZE: the tag is at most MAX_TAG bytes (checked in main). */
    for (int i = n; i < RECORD_SIZE - 1; i++)
        record[i] = '.';
    record[RECORD_SIZE - 1] = '\n';
}

static int valid_tag(const char *tag)
{
    size_t length = strlen(tag);

    if (length == 0 || length > MAX_TAG)
        return 0;
    for (size_t i = 0; i < length; i++) {
        char c = tag[i];

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return 0;
    }
    return 1;
}

static int make_path(char *out, const char *dir, const char *tag, const char *suffix)
{
    int n = snprintf(out, PATH_SIZE, "%s/%s%s", dir, tag, suffix);

    return n > 0 && n < PATH_SIZE ? 0 : -1;
}

static int write_state(int dirfd, const char *dir, const char *tag, unsigned long count)
{
    char tmp[PATH_SIZE];
    char final[PATH_SIZE];
    char text[32];
    int text_len;
    int fd;

    if (make_path(tmp, dir, tag, ".state.tmp") != 0 ||
        make_path(final, dir, tag, ".state") != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    text_len = snprintf(text, sizeof text, "%lu\n", count);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return -1;
    if (write_all(fd, text, (size_t)text_len) != 0 || fsync(fd) != 0) {
        int saved = errno;

        (void)close(fd);
        errno = saved;
        return -1;
    }
    if (close(fd) != 0 || rename(tmp, final) != 0 || fsync(dirfd) != 0)
        return -1;
    return 0;
}

/* Append records to the open log until MAX_RECORDS; see the header for the protocol. */
static int append_records(int logfd, int dirfd, const char *dir, const char *tag)
{
    char record[RECORD_SIZE];
    char line[128];

    (void)snprintf(line, sizeof line, "crash-writer: %s started\n", tag);
    if (print_line(line) != 0)
        return 1;
    for (unsigned long i = 0; i < MAX_RECORDS; i++) {
        make_record(record, tag, i);
        if (write_all(logfd, record, RECORD_SIZE) != 0)
            return fail(tag, "write record", errno);
        if ((i + 1) % BATCH != 0)
            continue;
        if (fsync(logfd) != 0)
            return fail(tag, "fsync log", errno);
        if (write_state(dirfd, dir, tag, i + 1) != 0)
            return fail(tag, "replace state", errno);
        (void)snprintf(line, sizeof line, "crash-writer: %s durable %lu\n", tag, i + 1);
        if (print_line(line) != 0)
            return 1;
    }
    (void)snprintf(line, sizeof line, "crash-writer: %s finished %lu\n", tag,
                   MAX_RECORDS);
    (void)print_line(line);
    return 0;
}

/* Make DIR's own directory entry durable before anything is acknowledged. */
static int sync_parent(const char *dir, const char *tag)
{
    char parent[PATH_SIZE];
    int parentfd;
    int status = 0;

    if (snprintf(parent, sizeof parent, "%s/..", dir) >= (int)sizeof parent)
        return fail(tag, "parent path", ENAMETOOLONG);
    parentfd = open(parent, O_RDONLY | O_DIRECTORY);
    if (parentfd < 0)
        return fail(tag, "open parent", errno);
    if (fsync(parentfd) != 0)
        status = fail(tag, "fsync parent", errno);
    if (close(parentfd) != 0 && status == 0)
        status = fail(tag, "close parent", errno);
    return status;
}

static int run_write(const char *dir, const char *tag)
{
    char path[PATH_SIZE];
    int dirfd;
    int logfd;
    int status;

    if (make_path(path, dir, tag, ".log") != 0)
        return fail(tag, "log path", ENAMETOOLONG);
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
        return fail(tag, "mkdir", errno);
    status = sync_parent(dir, tag);
    if (status != 0)
        return status;
    dirfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dirfd < 0)
        return fail(tag, "open directory", errno);
    logfd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_APPEND, 0600);
    if (logfd < 0) {
        status = fail(tag, "create log", errno);
    } else {
        if (fsync(logfd) != 0 || fsync(dirfd) != 0)
            status = fail(tag, "fsync new log", errno);
        else
            status = append_records(logfd, dirfd, dir, tag);
        if (close(logfd) != 0 && status == 0)
            status = fail(tag, "close log", errno);
    }
    if (close(dirfd) != 0 && status == 0)
        status = fail(tag, "close directory", errno);
    return status;
}

static int read_state(const char *dir, const char *tag, unsigned long *count)
{
    char path[PATH_SIZE];
    char text[32];
    ssize_t got;
    unsigned long value = 0;
    ssize_t i;
    int fd;

    if (make_path(path, dir, tag, ".state") != 0)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    got = read(fd, text, sizeof text);
    (void)close(fd);
    if (got < 2 || text[got - 1] != '\n')
        return -1;
    for (i = 0; i < got - 1; i++) {
        if (text[i] < '0' || text[i] > '9' || i >= 10)
            return -1;
        value = value * 10 + (unsigned long)(text[i] - '0');
    }
    *count = value;
    return 0;
}

static int run_verify(const char *dir, const char *tag)
{
    char path[PATH_SIZE];
    char buffer[RECORD_SIZE * 64];
    char expect[RECORD_SIZE];
    char line[256];
    unsigned long valid = 0;
    unsigned long long tail = 0;
    unsigned long state = 0;
    size_t have = 0;
    int matching = 1;
    int fd;

    if (make_path(path, dir, tag, ".log") != 0)
        return fail(tag, "log path", ENAMETOOLONG);
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return fail(tag, "open log", errno);
    for (;;) {
        ssize_t n = read(fd, buffer + have, sizeof buffer - have);
        size_t offset = 0;

        if (n < 0) {
            if (errno == EINTR)
                continue;
            int saved = errno;

            (void)close(fd);
            return fail(tag, "read log", saved);
        }
        have += (size_t)n;
        while (matching && have - offset >= RECORD_SIZE) {
            make_record(expect, tag, valid);
            if (memcmp(buffer + offset, expect, RECORD_SIZE) != 0) {
                matching = 0;
                break;
            }
            valid++;
            offset += RECORD_SIZE;
        }
        if (!matching) {
            tail += have - offset;
            have = 0;
        } else {
            memmove(buffer, buffer + offset, have - offset);
            have -= offset;
        }
        if (n == 0)
            break;
    }
    tail += have;
    if (close(fd) != 0)
        return fail(tag, "close log", errno);

    if (read_state(dir, tag, &state) != 0) {
        (void)snprintf(line, sizeof line,
                       "crash-writer: verify %s records=%lu state=none tail=%llu\n"
                       "crash-writer: verify %s FAIL: missing or malformed %s.state\n",
                       tag, valid, tail, tag, tag);
        (void)print_line(line);
        return 1;
    }
    (void)snprintf(line, sizeof line,
                   "crash-writer: verify %s records=%lu state=%lu tail=%llu\n", tag,
                   valid, state, tail);
    if (print_line(line) != 0)
        return 1;
    if (state > valid || state % BATCH != 0) {
        (void)snprintf(line, sizeof line,
                       "crash-writer: verify %s FAIL: state %lu does not match %lu "
                       "valid records\n", tag, state, valid);
        (void)print_line(line);
        return 1;
    }
    (void)snprintf(line, sizeof line, "crash-writer: verify %s ok\n", tag);
    return print_line(line) == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc != 4 || argv[2][0] != '/' || strlen(argv[2]) > MAX_DIR ||
        !valid_tag(argv[3])) {
        (void)fprintf(stderr, "usage: stage6-crash-writer write|verify /DIR TAG\n"
                              "  TAG: 1-16 characters of a-z, 0-9 and '-'\n");
        return 2;
    }
    if (strcmp(argv[1], "write") == 0)
        return run_write(argv[2], argv[3]);
    if (strcmp(argv[1], "verify") == 0)
        return run_verify(argv[2], argv[3]);
    (void)fprintf(stderr, "usage: stage6-crash-writer write|verify /DIR TAG\n");
    return 2;
}
