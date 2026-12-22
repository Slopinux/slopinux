/*
 * Tests for the file-operation wrappers (Stage 2 #4): open, read, write, close, lseek,
 * stat, fstat, lstat, unlink.
 *
 * Files are created with relative names in the current directory: a fresh directory
 * under build/ on the host (scripts/tests/libc-test.sh), the initramfs root in QEMU.
 * The wrappers only pass the kernel's result through, so the error paths check that a
 * representative set of kernel errors reaches errno unchanged.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"

#define FILE_A "slop-file-a"
#define FILE_FCNTL "slop-file-fcntl"
#define FILE_B "slop-file-b"
#define FILE_TRUNC "slop-file-trunc"
#define MISSING "slop-file-missing"

/* Call `expr`, then check it returned -1 and set errno to `err`. */
#define EXPECT_ERR(expr, err, what)                                  \
    do {                                                             \
        errno = 0;                                                   \
        expect((expr) == -1, what " fails");                         \
        expect(errno == (err), what " sets " #err);                  \
    } while (0)

/* Like EXPECT_ERR for open(), but closes the fd if open unexpectedly succeeds. */
#define EXPECT_OPEN_ERR(path, flags, err, what)                      \
    do {                                                             \
        int bad_fd_;                                                 \
        errno = 0;                                                   \
        bad_fd_ = open(path, flags);                                 \
        expect(bad_fd_ == -1, what " fails");                        \
        expect(errno == (err), what " sets " #err);                  \
        if (bad_fd_ >= 0)                                            \
            (void)close(bad_fd_);                                    \
    } while (0)

/*
 * The error-path tests below misuse descriptors on purpose (fd -1, a double close,
 * writing to a read-only fd) to prove the kernel's error reaches errno. GCC's
 * -fanalyzer rightly flags such misuse in real code, so exactly these three checks are
 * disabled for the deliberate cases only; the region is marked BEGIN/END and listed in
 * docs/STATUS.md.
 */
#define DELIBERATE_FD_MISUSE_BEGIN                                           \
    _Pragma("GCC diagnostic push")                                           \
    _Pragma("GCC diagnostic ignored \"-Wanalyzer-fd-use-without-check\"")   \
    _Pragma("GCC diagnostic ignored \"-Wanalyzer-fd-double-close\"")        \
    _Pragma("GCC diagnostic ignored \"-Wanalyzer-fd-access-mode-mismatch\"")
#define DELIBERATE_FD_MISUSE_END _Pragma("GCC diagnostic pop")

static void test_vectors(void)
{
    int fd = open(FILE_A, O_CREAT | O_EXCL | O_RDWR, 0600);
    expect(fd >= 0, "create vector file");
    if (fd < 0)
        return;
    expect(unlink(FILE_A) == 0, "unlink open vector file");
    struct iovec out[] = {{"ab", 2}, {NULL, 0}, {"cde", 3}};
    char buf[8] = {0};
    struct iovec in[] = {{buf, 3}, {buf + 3, 5}};
    off_t far = (1L << 32) + 1;
    expect(writev(fd, out, 3) == 5 && pwrite(fd, "XY", 2, 1) == 2 &&
           preadv(fd, in, 2, 0) == 5 && strcmp(buf, "aXYde") == 0 &&
           lseek(fd, 0, SEEK_CUR) == 5, "short scatter read and independent file position");
    expect(pwritev(fd, out, 3, far) == 5 && pread(fd, buf, 5, far) == 5 &&
           strcmp(buf, "abcde") == 0 && preadv(fd, in, 2, far + 2) == 3 &&
           memcmp(buf, "cde", 3) == 0 && lseek(fd, 0, SEEK_CUR) == 5,
           "positional vector offsets retain high bits");
    EXPECT_ERR(readv(fd, in, IOV_MAX + 1), EINVAL, "too many vectors");
    EXPECT_ERR(preadv(fd, in, 2, -1), EINVAL, "negative offset");
    /* A real kernel short write in the middle of the second nonempty
     * vector, independent of host pipe capacity. */
    pid_t pid = fork();
    if (pid == 0) {
        struct rlimit limit = {3, 3};
        if (setrlimit(RLIMIT_FSIZE, &limit) != 0)
            _exit(1);
        _exit(pwritev(fd, out, 3, 0) == 3 ? 0 : 2);
    }
    int status;
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0 && pread(fd, buf, 5, 0) == 5 && !memcmp(buf, "abcde", 5),
           "short positional vector write under file size limit");
    expect(close(fd) == 0, "close vector file");
    int fds[2];
    if (pipe(fds) != 0) {
        expect(0, "create vector pipe");
        return;
    }
    expect(writev(fds[1], out, 3) == 5 && readv(fds[0], in, 2) == 5 &&
           memcmp(buf, "abcde", 5) == 0, "short pipe vector transfer");
    EXPECT_ERR(pread(fds[0], buf, 1, 0), ESPIPE, "positional pipe read");
    expect(close(fds[0]) == 0 && close(fds[1]) == 0, "close vector pipe");
}

static void test_create_write_seek(void)
{
    struct stat st;
    int fd;

    (void)unlink(FILE_A); /* may not exist; the result is checked below */

    fd = open(FILE_A, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0, "open O_CREAT|O_EXCL creates a file");
    if (fd < 0)
        return;
    expect(write(fd, "hello", 5) == 5, "write 5 bytes to a new file");

    EXPECT_ERR(open(FILE_A, O_WRONLY | O_CREAT | O_EXCL, 0600), EEXIST,
               "open O_EXCL of an existing file");
    {
        char c;

        EXPECT_ERR(read(fd, &c, 1), EBADF, "read from a write-only fd");
    }

    expect(lseek(fd, 0, SEEK_CUR) == 5, "lseek SEEK_CUR reports the position");
    expect(lseek(fd, 0, SEEK_END) == 5, "lseek SEEK_END reports the size");
    expect(lseek(fd, 10, SEEK_SET) == 10, "lseek SEEK_SET past the end");
    expect(write(fd, "X", 1) == 1, "write after seeking past the end");
    EXPECT_ERR(lseek(fd, 0, 99), EINVAL, "lseek with a bad whence");
    EXPECT_ERR(lseek(fd, -100, SEEK_SET), EINVAL, "lseek to a negative offset");
    expect(lseek(fd, 0, SEEK_CUR) == 11, "failed lseeks keep the position");

    memset(&st, 0, sizeof st);
    expect(fstat(fd, &st) == 0, "fstat of an open file");
    expect(S_ISREG(st.st_mode), "fstat: regular file");
    expect(st.st_size == 11, "fstat: size includes the hole");
    expect(st.st_nlink == 1, "fstat: one link");
    expect((st.st_mode & 0777) == 0600, "fstat: permissions from open");
    expect(st.st_blksize > 0, "fstat: block size");
    expect(st.st_ino != 0, "fstat: inode number");

    expect(close(fd) == 0, "close an open fd");
    DELIBERATE_FD_MISUSE_BEGIN
    EXPECT_ERR(close(fd), EBADF, "close an already closed fd");
    DELIBERATE_FD_MISUSE_END
}

static void test_fcntl(void)
{
    int fd;
    int flags;
    int copy;

    (void)unlink(FILE_FCNTL);
    fd = open(FILE_FCNTL, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "fcntl test: open a file");
    if (fd < 0)
        return;

    flags = fcntl(fd, F_GETFL, 0);
    expect(flags >= 0 && (flags & O_ACCMODE) == O_RDWR,
           "fcntl F_GETFL reports the access mode");
    expect(fcntl(fd, F_GETFD, 0) == FD_CLOEXEC,
           "fcntl F_GETFD reports O_CLOEXEC");
    expect(fcntl(fd, F_SETFD, 0) == 0, "fcntl F_SETFD clears FD_CLOEXEC");
    expect(fcntl(fd, F_GETFD, 0) == 0, "fcntl F_SETFD took effect");
    expect(fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0,
           "fcntl F_SETFL sets O_NONBLOCK");
    expect((fcntl(fd, F_GETFL, 0) & O_NONBLOCK) != 0,
           "fcntl F_SETFL took effect");
    expect(fcntl(fd, F_SETFL, flags) == 0, "fcntl F_SETFL restores the flags");

    copy = fcntl(fd, F_DUPFD, 10);
    expect(copy >= 10, "fcntl F_DUPFD returns a descriptor at or above the minimum");
    if (copy >= 0)
        expect(close(copy) == 0, "close the F_DUPFD copy");

    copy = fcntl(fd, F_DUPFD_CLOEXEC, 10);
    expect(copy >= 10, "fcntl F_DUPFD_CLOEXEC observes the minimum");
    if (copy >= 0) {
        expect(fcntl(copy, F_GETFD) == FD_CLOEXEC, "F_DUPFD_CLOEXEC sets FD_CLOEXEC");
        expect(close(copy) == 0, "close the F_DUPFD_CLOEXEC copy");
    }

    {
        struct flock held = {0};
        struct flock probe;
        int sync[2];
        pid_t child;
        pid_t parent_pid = getpid();
        int status;

        held.l_type = F_WRLCK;
        held.l_whence = SEEK_SET;
        held.l_start = 17;
        held.l_len = 1;
        expect(fcntl(fd, F_SETLK, &held) == 0,
               "fcntl F_SETLK takes a record lock");
        probe = held;
        expect(fcntl(fd, F_GETLK, &probe) == 0 && probe.l_type == F_UNLCK,
               "fcntl F_GETLK ignores the caller's own record lock");
        if (pipe2(sync, O_CLOEXEC) != 0) {
            expect(0, "create a pipe for the record-lock child");
        } else {
            child = fork();
            if (child == 0) {
                struct flock conflict = held;
                struct flock other = held;
                struct flock query = held;
                int cfd = open(FILE_FCNTL, O_RDWR);
                char ready = 0;

                if (cfd < 0)
                    _exit(1);
                errno = 0;
                if (fcntl(cfd, F_SETLK, &conflict) != -1 ||
                    (errno != EAGAIN && errno != EACCES))
                    _exit(2);
                other.l_start++;
                if (fcntl(cfd, F_SETLK, &other) != 0)
                    _exit(3);
                if (fcntl(cfd, F_GETLK, &query) != 0 ||
                    query.l_type != F_WRLCK || query.l_pid != parent_pid)
                    _exit(4);
                ready = 'r';
                if (write(sync[1], &ready, 1) != 1)
                    _exit(5);
                _exit(0);
            }
            if (child > 0) {
                char ready = 0;

                expect(read(sync[0], &ready, 1) == 1 && ready == 'r' &&
                           waitpid(child, &status, 0) == child &&
                           WIFEXITED(status) && WEXITSTATUS(status) == 0,
                       "record locks conflict across processes and report the holder");
            } else {
                expect(0, "fork the record-lock child");
            }
            expect(close(sync[0]) == 0, "close the record-lock read pipe");
            expect(close(sync[1]) == 0, "close the record-lock write pipe");
        }
        probe = held;
        probe.l_type = F_UNLCK;
        expect(fcntl(fd, F_SETLK, &probe) == 0, "fcntl F_SETLK releases a record lock");

        if (pipe2(sync, O_CLOEXEC) != 0) {
            expect(0, "create a second pipe for the blocking lock child");
        } else {
            child = fork();
            if (child == 0) {
                struct flock blocking = held;
                struct timespec pause = {0, 50000000L};
                int cfd = open(FILE_FCNTL, O_RDWR);
                char ready = 'r';

                blocking.l_start = 21;
                if (cfd < 0 || fcntl(cfd, F_SETLK, &blocking) != 0)
                    _exit(1);
                if (write(sync[1], &ready, 1) != 1)
                    _exit(2);
                (void)nanosleep(&pause, NULL);
                _exit(0);
            }
            if (child > 0) {
                char ready = 0;
                struct flock blocking = held;

                blocking.l_start = 21;
                expect(read(sync[0], &ready, 1) == 1 && ready == 'r' &&
                           fcntl(fd, F_SETLKW, &blocking) == 0,
                       "fcntl F_SETLKW waits for a held record lock");
                expect(waitpid(child, &status, 0) == child &&
                           WIFEXITED(status) && WEXITSTATUS(status) == 0,
                       "the blocking lock holder exits cleanly");
                blocking.l_type = F_UNLCK;
                expect(fcntl(fd, F_SETLK, &blocking) == 0,
                       "release the blocking record lock");
            } else {
                expect(0, "fork the blocking lock child");
            }
            expect(close(sync[0]) == 0, "close the second record-lock read pipe");
            expect(close(sync[1]) == 0, "close the second record-lock write pipe");
        }
    }

    errno = 0;
    expect(fcntl(fd, 999, 0) == -1, "fcntl rejects an unknown command");
    expect(errno == EINVAL, "an unknown fcntl command sets EINVAL");
    expect(close(fd) == 0, "close the fcntl test file");
    expect(unlink(FILE_FCNTL) == 0, "unlink the fcntl test file");
}

static void test_read_back(void)
{
    static const char want[11] = {'h', 'e', 'l', 'l', 'o', 0, 0, 0, 0, 0, 'X'};
    char buf[64];
    struct stat by_fd;
    struct stat by_path;
    struct stat by_lpath;
    int fd;

    fd = open(FILE_A, O_RDONLY);
    expect(fd >= 0, "open an existing file read-only");
    if (fd < 0)
        return;

    memset(buf, 'z', sizeof buf);
    expect(read(fd, buf, sizeof buf) == 11, "read returns the file size");
    expect(memcmp(buf, want, 11) == 0, "read returns the bytes and a zero hole");
    expect(buf[11] == 'z', "read writes nothing past the count it returns");
    expect(read(fd, buf, sizeof buf) == 0, "read at end of file returns 0");
    DELIBERATE_FD_MISUSE_BEGIN
    EXPECT_ERR(write(fd, "x", 1), EBADF, "write to a read-only fd");
    DELIBERATE_FD_MISUSE_END

    expect(lseek(fd, 2, SEEK_SET) == 2, "lseek back into the file");
    expect(read(fd, buf, 3) == 3 && memcmp(buf, "llo", 3) == 0, "read after lseek");
    expect(lseek(fd, -1, SEEK_CUR) == 4, "lseek SEEK_CUR backwards");
    expect(read(fd, buf, 1) == 1 && buf[0] == 'o', "read after a relative seek");

    expect(fstat(fd, &by_fd) == 0, "fstat for comparison");
    expect(stat(FILE_A, &by_path) == 0, "stat an existing file");
    expect(lstat(FILE_A, &by_lpath) == 0, "lstat an existing file");
    expect(by_path.st_ino == by_fd.st_ino && by_path.st_dev == by_fd.st_dev,
           "stat and fstat see the same inode");
    expect(by_lpath.st_ino == by_fd.st_ino, "lstat of a regular file follows nothing");
    expect(by_path.st_size == 11 && by_lpath.st_size == 11, "stat and lstat sizes");

    expect(close(fd) == 0, "close the read-only fd");
}

static void test_ftruncate(void)
{
    struct stat st;
    char buf[8];
    int fd;

    (void)unlink(FILE_TRUNC);
    fd = open(FILE_TRUNC, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "open the ftruncate test file");
    if (fd < 0)
        return;
    expect(write(fd, "hello", 5) == 5, "write before ftruncate");
    expect(ftruncate(fd, 3) == 0, "ftruncate shrinks a file");
    expect(fstat(fd, &st) == 0 && st.st_size == 3,
           "fstat reports the truncated size");
    expect(lseek(fd, 0, SEEK_SET) == 0, "rewind after ftruncate");
    memset(buf, 0, sizeof buf);
    expect(read(fd, buf, sizeof buf) == 3 && memcmp(buf, "hel", 3) == 0,
           "read returns the surviving bytes");
    expect(ftruncate(fd, 8) == 0, "ftruncate grows a file");
    expect(fstat(fd, &st) == 0 && st.st_size == 8,
           "fstat reports the grown size");
    expect(lseek(fd, 5, SEEK_SET) == 5, "seek into the grown hole");
    memset(buf, 1, sizeof buf);
    expect(read(fd, buf, 3) == 3 && buf[0] == 0 && buf[1] == 0 && buf[2] == 0,
           "the grown region reads as zeros");
    EXPECT_ERR(ftruncate(fd, -1), EINVAL, "ftruncate with a negative length");
    EXPECT_ERR(ftruncate(-1, 0), EBADF, "ftruncate a bad fd");
    expect(close(fd) == 0, "close the ftruncate test file");
    expect(unlink(FILE_TRUNC) == 0, "unlink the ftruncate test file");
}

static void test_flags(void)
{
    struct stat st;
    char buf[16];
    int fd;

    fd = open(FILE_B, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    expect(fd >= 0, "open O_CREAT|O_TRUNC");
    if (fd < 0)
        return;
    expect(write(fd, "abcdef", 6) == 6, "write for the truncation test");
    expect(close(fd) == 0, "close after writing");

    fd = open(FILE_B, O_WRONLY | O_APPEND);
    expect(fd >= 0, "open O_APPEND");
    if (fd >= 0) {
        expect(lseek(fd, 0, SEEK_SET) == 0, "lseek to the start of an append fd");
        expect(write(fd, "gh", 2) == 2, "write on an append fd");
        expect(fstat(fd, &st) == 0 && st.st_size == 8, "O_APPEND writes at the end");
        expect(close(fd) == 0, "close the append fd");
    }

    fd = open(FILE_B, O_RDONLY);
    if (fd >= 0) {
        expect(read(fd, buf, sizeof buf) == 8 && memcmp(buf, "abcdefgh", 8) == 0,
               "appended bytes follow the original ones");
        expect(close(fd) == 0, "close after the append check");
    }

    fd = open(FILE_B, O_WRONLY | O_TRUNC);
    expect(fd >= 0, "open O_TRUNC of an existing file");
    if (fd >= 0) {
        expect(fstat(fd, &st) == 0 && st.st_size == 0, "O_TRUNC empties the file");
        expect(close(fd) == 0, "close the truncated fd");
    }
    expect(unlink(FILE_B) == 0, "unlink the second file");
}

static void test_errors(void)
{
    char longname[301];
    struct stat st;
    char c;
    int fd;

    memset(longname, 'n', sizeof longname - 1);
    longname[sizeof longname - 1] = '\0';

    EXPECT_OPEN_ERR(MISSING, O_RDONLY, ENOENT, "open a missing file");
    EXPECT_OPEN_ERR(FILE_A "/x", O_RDONLY, ENOTDIR, "open through a regular file");
    EXPECT_OPEN_ERR(".", O_WRONLY, EISDIR, "open a directory for writing");
    EXPECT_OPEN_ERR(FILE_A, O_RDONLY | O_DIRECTORY, ENOTDIR,
                    "open O_DIRECTORY of a regular file");
    EXPECT_OPEN_ERR(longname, O_RDONLY, ENAMETOOLONG, "open a 300-byte name");
    EXPECT_OPEN_ERR(NULL, O_RDONLY, EFAULT, "open a NULL path");

    EXPECT_ERR(stat(MISSING, &st), ENOENT, "stat a missing file");
    EXPECT_ERR(stat(FILE_A "/x", &st), ENOTDIR, "stat through a regular file");
    EXPECT_ERR(stat(longname, &st), ENAMETOOLONG, "stat a 300-byte name");
    EXPECT_ERR(stat(FILE_A, NULL), EFAULT, "stat into a NULL buffer");
    EXPECT_ERR(lstat(MISSING, &st), ENOENT, "lstat a missing file");
    EXPECT_ERR(fstat(-1, &st), EBADF, "fstat a bad fd");

    DELIBERATE_FD_MISUSE_BEGIN
    EXPECT_ERR(read(-1, &c, 1), EBADF, "read a bad fd");
    EXPECT_ERR(write(-1, &c, 1), EBADF, "write a bad fd");
    DELIBERATE_FD_MISUSE_END
    EXPECT_ERR(close(-1), EBADF, "close a bad fd");
    EXPECT_ERR(lseek(-1, 0, SEEK_SET), EBADF, "lseek a bad fd");
    EXPECT_ERR(unlink(MISSING), ENOENT, "unlink a missing file");

    expect(stat(".", &st) == 0 && S_ISDIR(st.st_mode), "stat of . is a directory");
    fd = open(".", O_RDONLY | O_DIRECTORY);
    expect(fd >= 0, "open . O_DIRECTORY");
    if (fd >= 0) {
        EXPECT_ERR(read(fd, &c, 1), EISDIR, "read from a directory fd");
        expect(close(fd) == 0, "close the directory fd");
    }

    /* lstat versus stat on a symlink. /proc is mounted on the host only (Stage 3
     * mounts it in the image). */
    if (!libc_test_is_init) {
        expect(lstat("/proc/self/exe", &st) == 0 && S_ISLNK(st.st_mode),
               "lstat does not follow a symlink");
        expect(stat("/proc/self/exe", &st) == 0 && S_ISREG(st.st_mode),
               "stat follows a symlink");
    }
}

void test_files(void)
{
    test_vectors();
    struct stat st;

    test_create_write_seek();
    test_fcntl();
    test_read_back();
    test_ftruncate();
    test_flags();
    test_errors();

    expect(unlink(FILE_A) == 0, "unlink the test file");
    EXPECT_ERR(stat(FILE_A, &st), ENOENT, "stat after unlink");
}
