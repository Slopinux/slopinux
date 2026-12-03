/*
 * Filesystem tests for the Stage 3 additions (D-019): mkdir/rmdir, chdir, umask,
 * symlinks/readlink, mknod (QEMU only, root), opendir/readdir and sync.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libc-test.h"

#define FS_DIR "slop-fs-dir"
#define FS_FILE "slop-fs-file"
#define FS_LINK "slop-fs-link"
#define FS_NODE "slop-fs-node"
#define FS_MISSING "slop-fs-missing"

static void remove_tree(void)
{
    (void)unlink(FS_DIR "/a");
    (void)unlink(FS_LINK);
    (void)unlink(FS_NODE);
    (void)unlink(FS_FILE);
    (void)rmdir(FS_DIR);
}

static void test_mkdir_chdir(void)
{
    struct stat st;
    int fd;

    remove_tree();
    expect(mkdir(FS_DIR, 0700) == 0, "mkdir creates a directory");
    expect(stat(FS_DIR, &st) == 0, "stat sees the new directory");
    expect(S_ISDIR(st.st_mode), "the new entry is a directory");
    expect((st.st_mode & 0777) == 0700, "mkdir applies the requested mode");

    errno = 0;
    expect(mkdir(FS_DIR, 0700) == -1, "mkdir of an existing directory fails");
    expect(errno == EEXIST, "mkdir of an existing directory sets EEXIST");

    expect(chdir(FS_DIR) == 0, "chdir enters the directory");
    fd = open("a", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0, "a relative file can be created after chdir");
    if (fd >= 0) {
        expect(write(fd, "x", 1) == 1, "write to the relative file");
        expect(close(fd) == 0, "close the relative file");
    }
    expect(chdir("..") == 0, "chdir leaves the directory");
    expect(stat(FS_DIR "/a", &st) == 0, "the file is visible from the parent");
    expect(S_ISREG(st.st_mode), "the relative file is regular");

    errno = 0;
    expect(rmdir(FS_DIR) == -1, "rmdir of a non-empty directory fails");
    expect(errno == ENOTEMPTY, "rmdir of a non-empty directory sets ENOTEMPTY");
    expect(unlink(FS_DIR "/a") == 0, "unlink removes the file");
    expect(rmdir(FS_DIR) == 0, "rmdir removes the empty directory");

    errno = 0;
    expect(chdir(FS_MISSING) == -1, "chdir to a missing directory fails");
    expect(errno == ENOENT, "chdir to a missing directory sets ENOENT");
    errno = 0;
    expect(rmdir(FS_MISSING) == -1, "rmdir of a missing directory fails");
    expect(errno == ENOENT, "rmdir of a missing directory sets ENOENT");
}

static void test_umask(void)
{
    struct stat st;
    mode_t old;
    int fd;

    (void)unlink(FS_FILE);
    old = umask(077);
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    expect(fd >= 0, "open creates a file under umask 077");
    if (fd >= 0)
        expect(close(fd) == 0, "close the umask file");
    (void)umask(old);

    expect(stat(FS_FILE, &st) == 0, "stat the umask file");
    expect((st.st_mode & 0777) == 0600, "umask 077 removes group and other bits");
    expect(chmod(FS_FILE, 0640) == 0, "chmod changes the mode");
    expect(stat(FS_FILE, &st) == 0, "stat after chmod");
    expect((st.st_mode & 0777) == 0640, "chmod stored the new mode");
    errno = 0;
    expect(chmod(FS_MISSING, 0640) == -1, "chmod of a missing file fails");
    expect(errno == ENOENT, "chmod of a missing file sets ENOENT");
    expect(unlink(FS_FILE) == 0, "unlink the umask file");
}

static void test_symlinks(void)
{
    struct stat st;
    char buf[16];
    ssize_t len;

    (void)unlink(FS_FILE);
    (void)unlink(FS_LINK);
    {
        int fd = open(FS_FILE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);

        expect(fd >= 0, "create the symlink target");
        if (fd >= 0)
            expect(close(fd) == 0, "close the symlink target");
    }

    expect(symlink(FS_FILE, FS_LINK) == 0, "symlink creates a link");
    errno = 0;
    expect(symlink(FS_FILE, FS_LINK) == -1, "symlink to an existing name fails");
    expect(errno == EEXIST, "symlink to an existing name sets EEXIST");

    expect(lstat(FS_LINK, &st) == 0, "lstat sees the symlink");
    expect(S_ISLNK(st.st_mode), "lstat reports a symlink");
    expect(stat(FS_LINK, &st) == 0, "stat follows the symlink");
    expect(S_ISREG(st.st_mode), "stat of the link reports the target type");

    memset(buf, 'z', sizeof buf);
    len = readlink(FS_LINK, buf, sizeof buf);
    expect(len == (ssize_t)strlen(FS_FILE), "readlink returns the target length");
    expect(len >= 0 && memcmp(buf, FS_FILE, (size_t)len) == 0,
           "readlink returns the target");
    if (len >= 0)
        expect(buf[len] == 'z', "readlink does not add a NUL");

    memset(buf, 'z', sizeof buf);
    expect(readlink(FS_LINK, buf, 2) == 2, "a short readlink buffer truncates");
    expect(buf[0] == FS_FILE[0] && buf[1] == FS_FILE[1],
           "the truncated bytes are the target prefix");
    expect(buf[2] == 'z', "truncated readlink writes only the returned bytes");

    errno = 0;
    expect(readlink(FS_LINK, buf, 0) == -1, "readlink with size 0 fails");
    expect(errno == EINVAL, "readlink with size 0 sets EINVAL");

    errno = 0;
    expect(readlink(FS_MISSING, buf, sizeof buf) == -1,
           "readlink of a missing path fails");
    expect(errno == ENOENT, "readlink of a missing path sets ENOENT");

    expect(unlink(FS_LINK) == 0, "unlink removes the symlink");
    expect(unlink(FS_FILE) == 0, "unlink removes the target");
}

static void test_mknod(void)
{
    struct stat st;

    /* A device node needs CAP_MKNOD; the host run is unprivileged. */
    if (!libc_test_is_init)
        return;

    (void)unlink(FS_NODE);
    expect(mknod(FS_NODE, S_IFCHR | 0600, makedev(1, 3)) == 0,
           "mknod creates a character device");
    expect(lstat(FS_NODE, &st) == 0, "lstat sees the device node");
    expect(S_ISCHR(st.st_mode), "mknod created a character device");
    expect(st.st_rdev == makedev(1, 3), "mknod stores the device number");
    expect(unlink(FS_NODE) == 0, "unlink removes the device node");
}

static void test_directory_listing(void)
{
    DIR *dir;
    struct dirent *entry;
    int saw_a = 0;
    int saw_dot = 0;
    int saw_dotdot = 0;
    int fd;

    remove_tree();
    expect(mkdir(FS_DIR, 0700) == 0, "opendir: create the directory");
    fd = open(FS_DIR "/a", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0, "opendir: create a child file");
    if (fd >= 0)
        expect(close(fd) == 0, "opendir: close the child file");

    dir = opendir(FS_DIR);
    expect(dir != NULL, "opendir opens the directory");
    if (dir != NULL) {
        while ((entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, "a") == 0) {
                saw_a = 1;
                expect(entry->d_type == DT_REG || entry->d_type == DT_UNKNOWN,
                       "readdir reports the child type or DT_UNKNOWN");
            }
            if (strcmp(entry->d_name, ".") == 0)
                saw_dot = 1;
            if (strcmp(entry->d_name, "..") == 0)
                saw_dotdot = 1;
        }
        expect(closedir(dir) == 0, "closedir closes the directory");
    }
    expect(saw_a, "readdir lists the child");
    expect(saw_dot, "readdir lists .");
    expect(saw_dotdot, "readdir lists ..");

    errno = 0;
    expect(opendir(FS_MISSING) == NULL, "opendir of a missing directory fails");
    expect(errno == ENOENT, "opendir of a missing directory sets ENOENT");

    expect(unlink(FS_DIR "/a") == 0, "opendir: remove the child");
    expect(rmdir(FS_DIR) == 0, "opendir: remove the directory");
}

void test_filesystem(void)
{
    test_mkdir_chdir();
    test_umask();
    test_symlinks();
    test_mknod();
    test_directory_listing();
    sync();
}
