/*
 * Filesystem tests for the Stage 3 additions (D-019): mkdir/rmdir, chdir, umask,
 * symlinks/readlink, mknod (QEMU only, root), opendir/readdir and sync; memfd_create
 * (SPAM's download sinks, D-118).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/mman.h>
#include <sys/module.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/utsname.h>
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

static void test_statfs(void)
{
    struct statfs root;
    struct statfs file;
    int fd;

    expect(statfs(".", &root) == 0, "statfs succeeds on the current directory");
    expect(root.f_bsize > 0, "statfs reports a positive block size");
    expect(root.f_blocks > 0, "statfs reports a non-zero block count");
    expect(root.f_namelen > 0, "statfs reports a positive name limit");

    (void)unlink(FS_FILE);
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "statfs: create a file");
    if (fd >= 0) {
        expect(fstatfs(fd, &file) == 0, "fstatfs succeeds on an open file");
        expect(file.f_bsize == root.f_bsize,
               "fstatfs reports the same block size as statfs");
        expect(close(fd) == 0, "statfs: close the file");
        errno = 0;
        expect(fstatfs(fd, &file) == -1, "fstatfs of a closed fd fails");
        expect(errno == EBADF, "fstatfs of a closed fd sets EBADF");
    }
    errno = 0;
    expect(statfs(FS_MISSING, &file) == -1, "statfs of a missing path fails");
    expect(errno == ENOENT, "statfs of a missing path sets ENOENT");
    expect(unlink(FS_FILE) == 0, "statfs: remove the file");
}

static void test_klog(void)
{
    int size;

    errno = 0;
    expect(klogctl(99, NULL, 0) == -1, "klogctl rejects an invalid action");
    expect(errno == EINVAL || errno == EPERM,
           "klogctl invalid action sets EINVAL or EPERM");

    errno = 0;
    size = klogctl(KLOG_ACTION_SIZE_BUFFER, NULL, 0);
    expect(size >= 0 || errno == EPERM,
           "klogctl size query succeeds or needs CAP_SYSLOG");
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

/*
 * mknod(2) takes a 32-bit device number. One that needs more bits (major above
 * 4095) must fail with EINVAL before the call, not be cut down to a different
 * device. This runs unprivileged: the check comes before any permission check.
 */
static void test_mknod_wide_device(void)
{
    struct stat st;

    (void)unlink(FS_NODE);
    errno = 0;
    expect(mknod(FS_NODE, S_IFCHR | 0600, makedev(4096, 3)) == -1,
           "mknod rejects a device number wider than 32 bits");
    expect(errno == EINVAL, "mknod reports EINVAL for a wide device number");
    expect(lstat(FS_NODE, &st) != 0, "mknod creates no node for a wide device number");
    (void)unlink(FS_NODE);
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

static void test_getcwd(void)
{
    char buf[256];
    char small[2];

    (void)rmdir(FS_DIR);
    expect(mkdir(FS_DIR, 0700) == 0, "getcwd: create the directory");
    expect(chdir(FS_DIR) == 0, "getcwd: enter the directory");
    expect(getcwd(buf, sizeof buf) == buf, "getcwd returns the buffer");
    expect(strstr(buf, FS_DIR) != NULL, "getcwd contains the directory name");
    errno = 0;
    expect(getcwd(small, sizeof small) == NULL, "getcwd with a short buffer fails");
    expect(errno == ERANGE, "getcwd with a short buffer sets ERANGE");
    expect(chdir("..") == 0, "getcwd: return to the parent");
    expect(rmdir(FS_DIR) == 0, "getcwd: remove the directory");
}

static void test_rename_link(void)
{
    struct stat st;
    int fd;

    (void)unlink(FS_FILE);
    (void)unlink(FS_DIR "/renamed");
    (void)unlink(FS_DIR "/hard");
    expect(mkdir(FS_DIR, 0755) == 0 || errno == EEXIST, "rename: make the directory");
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "rename: create the source file");
    if (fd >= 0) {
        expect(write(fd, "x", 1) == 1, "rename: write the source file");
        expect(close(fd) == 0, "rename: close the source file");
    }
    expect(rename(FS_FILE, FS_DIR "/renamed") == 0, "rename moves a file");
    errno = 0;
    expect(stat(FS_FILE, &st) == -1, "the old name is gone after rename");
    expect(errno == ENOENT, "the old name after rename sets ENOENT");
    expect(stat(FS_DIR "/renamed", &st) == 0, "the new name exists after rename");

    expect(link(FS_DIR "/renamed", FS_DIR "/hard") == 0, "link creates a hard link");
    expect(stat(FS_DIR "/hard", &st) == 0 && st.st_nlink == 2,
           "the hard link raises the link count");
    errno = 0;
    expect(link(FS_MISSING, FS_DIR "/badlink") == -1, "link of a missing file fails");
    expect(errno == ENOENT, "link of a missing file sets ENOENT");
    expect(unlink(FS_DIR "/hard") == 0, "unlink removes the hard link");
    expect(unlink(FS_DIR "/renamed") == 0, "unlink removes the renamed file");
    expect(rmdir(FS_DIR) == 0, "rename: remove the directory");
}

static void test_uname_and_ids(void)
{
    struct utsname u;
    uid_t uid = getuid();
    gid_t gid = getgid();
    struct stat st;
    int fd;

    expect(uid != (uid_t)-1, "getuid returns an id");
    /* No test binary is setuid, so the effective id is the real one. */
    expect(geteuid() == uid, "geteuid equals getuid in a non-setuid process");
    expect(gid != (gid_t)-1, "getgid returns an id");
    expect(uname(&u) == 0, "uname succeeds");
    expect(strcmp(u.sysname, "Linux") == 0, "uname reports Linux");
    expect(u.machine[0] != '\0', "uname reports a machine");
    expect(memchr(u.sysname, '\0', sizeof u.sysname) != NULL,
           "uname fields are terminated");

    (void)unlink(FS_FILE);
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "chown: create a file");
    if (fd >= 0)
        expect(close(fd) == 0, "chown: close the file");
    expect(chown(FS_FILE, uid, gid) == 0, "chown accepts the current ids");
    expect(stat(FS_FILE, &st) == 0 && st.st_uid == uid && st.st_gid == gid,
           "chown keeps the current owner");
    errno = 0;
    expect(chown(FS_MISSING, uid, gid) == -1, "chown of a missing file fails");
    expect(errno == ENOENT, "chown of a missing file sets ENOENT");
    expect(unlink(FS_FILE) == 0, "chown: remove the file");
}

static void test_utimensat(void)
{
    struct stat st;
    struct timespec times[2];
    int fd;

    (void)unlink(FS_FILE);
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "utimensat: create a file");
    if (fd >= 0)
        expect(close(fd) == 0, "utimensat: close the file");
    times[0].tv_sec = 1000;
    times[0].tv_nsec = 0;
    times[1].tv_sec = 2000;
    times[1].tv_nsec = 0;
    expect(utimensat(AT_FDCWD, FS_FILE, times, 0) == 0,
           "utimensat sets explicit times");
    expect(stat(FS_FILE, &st) == 0, "utimensat: stat the file");
    expect(st.st_atim.tv_sec == 1000 && st.st_mtim.tv_sec == 2000,
           "utimensat stored the requested times");
    expect(utimensat(AT_FDCWD, FS_FILE, NULL, 0) == 0,
           "utimensat NULL updates to now");
    errno = 0;
    expect(utimensat(AT_FDCWD, FS_MISSING, NULL, 0) == -1,
           "utimensat of a missing file fails");
    expect(errno == ENOENT, "utimensat of a missing file sets ENOENT");
    expect(unlink(FS_FILE) == 0, "utimensat: remove the file");
}

/* Permission results depend on the caller: root passes read/write checks on mode 0. */
static void test_access(void)
{
    int fd;

    (void)unlink(FS_FILE);
    fd = open(FS_FILE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0, "access: create a file");
    if (fd >= 0)
        expect(close(fd) == 0, "access: close the file");
    expect(access(FS_FILE, F_OK) == 0, "access F_OK finds an existing file");
    expect(access(FS_FILE, R_OK | W_OK) == 0, "access R_OK|W_OK on a 0600 file");
    errno = 0;
    expect(access(FS_FILE, X_OK) == -1, "access X_OK fails on a 0600 file");
    expect(errno == EACCES, "access X_OK on a 0600 file sets EACCES");
    expect(chmod(FS_FILE, 0700) == 0, "access: chmod 0700");
    expect(access(FS_FILE, X_OK) == 0, "access X_OK on a 0700 file");
    expect(chmod(FS_FILE, 0) == 0, "access: chmod 0");
    if (getuid() != 0) {
        errno = 0;
        expect(access(FS_FILE, R_OK) == -1, "access R_OK fails on a mode 0 file");
        expect(errno == EACCES, "access R_OK on a mode 0 file sets EACCES");
    } else {
        expect(access(FS_FILE, R_OK | W_OK) == 0, "access: root reads a mode 0 file");
    }
    errno = 0;
    expect(access(FS_MISSING, F_OK) == -1, "access of a missing file fails");
    expect(errno == ENOENT, "access of a missing file sets ENOENT");
    errno = 0;
    expect(access(FS_FILE "/x", F_OK) == -1, "access through a regular file fails");
    expect(errno == ENOTDIR, "access through a regular file sets ENOTDIR");
    errno = 0;
    expect(access(FS_FILE, 8) == -1, "access with an invalid mode fails");
    expect(errno == EINVAL, "access with an invalid mode sets EINVAL");
    expect(unlink(FS_FILE) == 0, "access: remove the file");
}

/*
 * finit_module (D-071). Unprivileged, the kernel refuses before reading the file. As
 * /init in QEMU (root) only files that are not modules are offered, which the kernel
 * rejects; the slopnet QEMU suite loads a real driver through slopbox insmod.
 */
static void test_module(void)
{
    const char *path = "slop-not-a-module.ko";
    int fd;

    (void)unlink(path);
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0 && write(fd, "not a module\n", 13) == 13 && close(fd) == 0,
           "create a file that is not a module");
    fd = open(path, O_RDONLY | O_CLOEXEC);
    expect(fd >= 0, "open the non-module file");
    if (!libc_test_is_init && geteuid() != 0) {
        errno = 0;
        expect(finit_module(fd, "", 0) == -1 && errno == EPERM,
               "finit_module without CAP_SYS_MODULE fails with EPERM");
    } else if (libc_test_is_init) {
        errno = 0;
        expect(finit_module(-1, "", 0) == -1 && errno == EBADF,
               "finit_module of fd -1 fails with EBADF");
        errno = 0;
        expect(finit_module(fd, "", 0x40000000) == -1 && errno == EINVAL,
               "finit_module with an unknown flag fails with EINVAL");
        errno = 0;
        expect(finit_module(fd, "", 0) == -1 && errno == ENOEXEC,
               "finit_module of a text file fails with ENOEXEC");
    }
    if (fd >= 0)
        (void)close(fd);
    expect(unlink(path) == 0, "remove the non-module file");
}


static void test_fdopendir(void)
{
    int fd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *dir;
    struct dirent *entry;
    int found = 0;
    expect(fd >= 0, "fdopendir opens a readable directory fd");
    if (fd < 0)
        return;
    dir = fdopendir(fd);
    expect(dir != NULL, "fdopendir adopts a directory fd");
    if (dir != NULL) {
        errno = 0;
        while ((entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0)
                found = 1;
        }
        expect(errno == 0 && found, "fdopendir lists to clean EOF");
        expect(closedir(dir) == 0, "fdopendir stream closes");
        errno = 0;
        expect(fcntl(fd, F_GETFD) == -1 && errno == EBADF,
               "closedir closes the adopted fd");
    } else {
        (void)close(fd);
    }
    errno = 0;
    expect(fdopendir(-1) == NULL && errno == EBADF, "fdopendir bad fd");
    fd = open(FS_FILE, O_CREAT | O_EXCL | O_RDWR, 0600);
    expect(fd >= 0, "fdopendir create non-directory fixture");
    if (fd >= 0) {
        errno = 0;
        expect(fdopendir(fd) == NULL && errno == ENOTDIR, "fdopendir rejects non-directory");
        expect(fcntl(fd, F_GETFD) >= 0, "failed fdopendir retains caller ownership");
        expect(close(fd) == 0, "close failed fdopendir fixture");
        expect(unlink(FS_FILE) == 0, "remove fdopendir fixture");
    }
}

static void test_at_calls(void)
{
    int dir, fd;
    struct stat st;
    char buf[8] = {0};
    expect(mkdirat(AT_FDCWD, "slop-at", 0700) == 0, "mkdirat AT_FDCWD");
    dir = open("slop-at", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    expect(dir >= 0, "at calls open directory");
    if (dir < 0)
        return;
    expect(mkdirat(dir, "sub", 0700) == 0, "mkdirat relative to fd");
    fd = openat(dir, "file", O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    expect(fd >= 0, "openat creates relative file");
    if (fd >= 0) {
        expect(write(fd, "data", 4) == 4, "openat file is writable");
        expect(close(fd) == 0, "close openat file");
    }
    expect(symlinkat("file", dir, "link") == 0, "symlinkat relative to fd");
    expect(linkat(dir, "file", dir, "hard", 0) == 0, "linkat relative to fd");
    errno = 0;
    expect(linkat(dir, "file", dir, "link", 0) == -1 && errno == EEXIST,
           "linkat refuses to replace a symlink");
    expect(unlinkat(dir, "hard", 0) == 0, "remove linkat hard link");
    expect(readlinkat(dir, "link", buf, sizeof buf) == 4 && memcmp(buf, "file", 4) == 0,
           "readlinkat returns target bytes");
    expect(fstatat(dir, "link", &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode),
           "fstatat does not follow final link");
    expect(fstatat(dir, "link", &st, 0) == 0 && S_ISREG(st.st_mode) && st.st_size == 4,
           "fstatat follows link when requested");
    errno = 0;
    fd = openat(dir, "link", O_RDONLY | O_NOFOLLOW);
    expect(fd == -1 && errno == ELOOP, "openat O_NOFOLLOW refuses symlink");
    if (fd >= 0)
        (void)close(fd);
    fd = openat(dir, "file", O_RDONLY);
    expect(fd >= 0, "openat without O_CREAT needs no mode");
    if (fd >= 0)
        expect(close(fd) == 0, "close non-creating openat");
    expect(renameat(dir, "file", dir, "renamed") == 0, "renameat relative to fd");
    expect(unlinkat(dir, "renamed", 0) == 0, "unlinkat removes file");
    expect(unlinkat(dir, "link", 0) == 0, "unlinkat removes link");
    expect(unlinkat(dir, "sub", AT_REMOVEDIR) == 0, "unlinkat removes directory");
    expect(close(dir) == 0, "close at directory");
    expect(unlinkat(AT_FDCWD, "slop-at", AT_REMOVEDIR) == 0, "unlinkat AT_FDCWD");
    errno = 0;
    fd = openat(-1, "missing", O_RDONLY);
    expect(fd == -1 && errno == EBADF, "openat bad directory fd");
    if (fd >= 0)
        (void)close(fd);
    errno = 0;
    expect(mkdirat(-1, "missing", 0700) == -1 && errno == EBADF, "mkdirat bad fd");
    errno = 0;
    expect(fstatat(-1, "missing", &st, 0) == -1 && errno == EBADF, "fstatat bad fd");
    errno = 0;
    expect(renameat(-1, "a", -1, "b") == -1 && errno == EBADF, "renameat bad fd");
    errno = 0;
    expect(unlinkat(-1, "missing", 0) == -1 && errno == EBADF, "unlinkat bad fd");
    errno = 0;
    expect(symlinkat("a", -1, "b") == -1 && errno == EBADF, "symlinkat bad fd");
    errno = 0;
    expect(readlinkat(-1, "missing", buf, sizeof buf) == -1 && errno == EBADF,
           "readlinkat bad fd");
}

/* memfd_create(2): an unnamed read-write regular file that keeps what is written. */
static void test_memfd(void)
{
    char long_name[300];
    char back[8];
    struct stat st;
    int fd = memfd_create("slop-test", MFD_CLOEXEC);
    int flags;

    expect(fd >= 0, "memfd_create returns a descriptor");
    if (fd < 0)
        return;
    expect(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0,
           "a memfd is an empty regular file");
    flags = fcntl(fd, F_GETFD);
    expect(flags >= 0 && (flags & FD_CLOEXEC), "MFD_CLOEXEC sets close-on-exec");
    flags = fcntl(fd, F_GETFL);
    expect(flags >= 0 && (flags & O_ACCMODE) == O_RDWR, "a memfd is open read-write");
    expect(write(fd, "payload", 7) == 7, "write to a memfd");
    expect(lseek(fd, 0, SEEK_SET) == 0, "seek in a memfd");
    memset(back, 0, sizeof back);
    expect(read(fd, back, sizeof back) == 7 && memcmp(back, "payload", 7) == 0,
           "a memfd reads back what was written");
    expect(ftruncate(fd, 3) == 0 && fstat(fd, &st) == 0 && st.st_size == 3,
           "a memfd can be truncated");
    expect(close(fd) == 0, "close a memfd");
    fd = memfd_create("fixed", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    int got = -1;
    if (fd >= 0 && !ftruncate(fd, 4096) && !fcntl(fd, F_ADD_SEALS, seals))
        got = fcntl(fd, F_GET_SEALS);
    expect(got >= 0 && (got & seals) == seals, "fix the extent of a shared memfd");
    if (fd >= 0) {
        expect(ftruncate(fd, 0) < 0 && errno == EPERM &&
               ftruncate(fd, 8192) < 0 && errno == EPERM &&
               write(fd, "x", 1) == 1, "fixed extent rejects resizing but permits draws");
        expect(close(fd) == 0, "close fixed memfd");
    }
    memset(long_name, 'n', sizeof long_name - 1);
    long_name[sizeof long_name - 1] = '\0';
    errno = 0;
    expect(memfd_create(long_name, 0) == -1 && errno == EINVAL, "memfd_create refuses a 299-byte name");
    errno = 0;
    expect(memfd_create("x", 0x80000000U) == -1 && errno == EINVAL, "memfd_create refuses unknown flags");
}

void test_filesystem(void)
{
    test_memfd();
    test_at_calls();
    test_fdopendir();
    test_access();
    test_mkdir_chdir();
    test_getcwd();
    test_rename_link();
    test_uname_and_ids();
    test_module();
    test_utimensat();
    test_statfs();
    test_klog();
    test_umask();
    test_symlinks();
    test_mknod();
    test_mknod_wide_device();
    test_directory_listing();
    sync();
}
