/*
 * Tests for the Stage 8 #2 calls: openat, mkdirat, fstatat, unlinkat, renameat,
 * fchmod, fchown, ftruncate, fsync, fdatasync and flock. They run in the current
 * directory (a scratch directory under build/ on the host, / in QEMU).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libc-test.h"

#define AT_DIR "slop-at-dir"

static void cleanup(void)
{
    (void)unlink(AT_DIR "/sub/moved");
    (void)unlink(AT_DIR "/sub/file");
    (void)unlink(AT_DIR "/link");
    (void)unlink(AT_DIR "/file");
    (void)rmdir(AT_DIR "/sub");
    (void)rmdir(AT_DIR);
}

static void test_openat_family(void)
{
    struct stat st;
    int dir, sub, fd;
    char buf[8];

    cleanup();
    expect(mkdir(AT_DIR, 0755) == 0, "fsat: mkdir the scratch directory");
    dir = open(AT_DIR, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    expect(dir >= 0, "fsat: open the scratch directory with O_DIRECTORY");
    if (dir < 0)
        return;

    expect(mkdirat(dir, "sub", 0750) == 0, "fsat: mkdirat creates a subdirectory");
    expect(fstatat(dir, "sub", &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode) &&
               (st.st_mode & 0777) == 0750,
           "fsat: fstatat sees the subdirectory with its mode");
    errno = 0;
    expect(mkdirat(dir, "sub", 0750) == -1 && errno == EEXIST,
           "fsat: mkdirat of an existing name sets EEXIST");

    fd = openat(dir, "file", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    expect(fd >= 0, "fsat: openat creates a file relative to the directory");
    if (fd >= 0) {
        expect(write(fd, "abcdef", 6) == 6, "fsat: write to the openat file");
        expect(ftruncate(fd, 3) == 0, "fsat: ftruncate shortens the file");
        expect(fchmod(fd, 0640) == 0, "fsat: fchmod changes the mode");
        expect(fchown(fd, getuid(), getgid()) == 0, "fsat: fchown to the owner's ids");
        expect(fsync(fd) == 0, "fsat: fsync a regular file");
        expect(fdatasync(fd) == 0, "fsat: fdatasync a regular file");
        expect(close(fd) == 0, "fsat: close the openat file");
    }
    expect(fstatat(dir, "file", &st, 0) == 0 && S_ISREG(st.st_mode) && st.st_size == 3 &&
               (st.st_mode & 0777) == 0640,
           "fsat: fstatat sees the truncated size and the new mode");
    fd = openat(dir, "file", O_RDONLY | O_CLOEXEC);
    expect(fd >= 0 && read(fd, buf, sizeof buf) == 3 && memcmp(buf, "abc", 3) == 0,
           "fsat: openat reads the truncated contents");
    if (fd >= 0)
        (void)close(fd);
    errno = 0;
    expect(openat(dir, "file", O_WRONLY | O_CREAT | O_EXCL, 0600) == -1 && errno == EEXIST,
           "fsat: O_EXCL refuses an existing name");

    /* A symlink in the tree is neither followed nor opened with O_NOFOLLOW. */
    expect(symlink("file", AT_DIR "/link") == 0, "fsat: create a symlink");
    expect(fstatat(dir, "link", &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode),
           "fsat: fstatat AT_SYMLINK_NOFOLLOW reports the link itself");
    expect(fstatat(dir, "link", &st, 0) == 0 && S_ISREG(st.st_mode),
           "fsat: fstatat without the flag follows the link");
    errno = 0;
    expect(openat(dir, "link", O_RDONLY | O_NOFOLLOW) == -1 && errno == ELOOP,
           "fsat: openat O_NOFOLLOW refuses a symlink with ELOOP");
    errno = 0;
    expect(openat(dir, "link", O_RDONLY | O_DIRECTORY | O_NOFOLLOW) == -1,
           "fsat: a symlink cannot be opened as a directory step");

    sub = openat(dir, "sub", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    expect(sub >= 0, "fsat: openat opens the subdirectory");
    if (sub >= 0) {
        expect(renameat(dir, "file", sub, "moved") == 0,
               "fsat: renameat moves a file between directory descriptors");
        errno = 0;
        expect(fstatat(dir, "file", &st, 0) == -1 && errno == ENOENT,
               "fsat: the old name is gone after renameat");
        expect(fstatat(sub, "moved", &st, 0) == 0 && st.st_size == 3,
               "fsat: the new name holds the file");
        errno = 0;
        expect(unlinkat(dir, "sub", AT_REMOVEDIR) == -1 && errno == ENOTEMPTY,
               "fsat: unlinkat AT_REMOVEDIR refuses a non-empty directory");
        errno = 0;
        expect(unlinkat(sub, "moved", AT_REMOVEDIR) == -1 && errno == ENOTDIR,
               "fsat: unlinkat AT_REMOVEDIR refuses a file with ENOTDIR");
        expect(unlinkat(sub, "moved", 0) == 0, "fsat: unlinkat removes a file");
        (void)close(sub);
    }
    {
        int copy = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        DIR *listing = copy >= 0 ? fdopendir(copy) : NULL;
        struct dirent *entry;
        int seen_sub = 0, seen_link = 0;

        expect(listing != NULL, "fsat: fdopendir takes an open directory descriptor");
        if (listing != NULL) {
            expect(dirfd(listing) == copy, "fsat: dirfd returns that descriptor");
            while ((entry = readdir(listing)) != NULL) {
                if (strcmp(entry->d_name, "sub") == 0)
                    seen_sub = 1;
                if (strcmp(entry->d_name, "link") == 0)
                    seen_link = 1;
            }
            expect(seen_sub && seen_link, "fsat: fdopendir lists the directory");
            expect(closedir(listing) == 0, "fsat: closedir closes the fdopendir stream");
        } else if (copy >= 0) {
            (void)close(copy);
        }
        fd = openat(dir, "plain", O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        errno = 0;
        expect(fd >= 0 && fdopendir(fd) == NULL && errno == ENOTDIR,
               "fsat: fdopendir refuses a regular file with ENOTDIR");
        if (fd >= 0)
            (void)close(fd);
        (void)unlinkat(dir, "plain", 0);
    }
    expect(unlinkat(dir, "link", 0) == 0, "fsat: unlinkat removes the symlink");
    expect(unlinkat(dir, "sub", AT_REMOVEDIR) == 0, "fsat: unlinkat removes the directory");
    errno = 0;
    expect(openat(-1, "x", O_RDONLY) == -1 && errno == EBADF,
           "fsat: openat on a bad directory descriptor sets EBADF");
    errno = 0;
    expect(fsync(-1) == -1 && errno == EBADF, "fsat: fsync(-1) sets EBADF");
    errno = 0;
    expect(fchmod(-1, 0600) == -1 && errno == EBADF, "fsat: fchmod(-1) sets EBADF");
    (void)close(dir);
    expect(rmdir(AT_DIR) == 0, "fsat: remove the scratch directory");
}

static void test_flock(void)
{
    int a, b;

    (void)unlink(AT_DIR "-lock");
    a = open(AT_DIR "-lock", O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    b = open(AT_DIR "-lock", O_RDWR | O_CLOEXEC);
    expect(a >= 0 && b >= 0, "flock: open one file twice");
    if (a >= 0 && b >= 0) {
        expect(flock(a, LOCK_EX | LOCK_NB) == 0, "flock: take an exclusive lock");
        errno = 0;
        expect(flock(b, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK,
               "flock: a second open file cannot take the lock (EWOULDBLOCK)");
        errno = 0;
        expect(flock(b, LOCK_SH | LOCK_NB) == -1 && errno == EWOULDBLOCK,
               "flock: nor a shared lock while it is held exclusively");
        expect(flock(a, LOCK_UN) == 0, "flock: release the lock");
        expect(flock(b, LOCK_EX | LOCK_NB) == 0, "flock: the second file takes it now");
        expect(flock(b, LOCK_UN) == 0, "flock: release it again");
    }
    if (a >= 0)
        (void)close(a);
    if (b >= 0)
        (void)close(b);
    errno = 0;
    expect(flock(-1, LOCK_EX) == -1 && errno == EBADF, "flock(-1) sets EBADF");
    (void)unlink(AT_DIR "-lock");
}

void test_fsat(void)
{
    test_openat_family();
    test_flock();
}
