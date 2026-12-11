/*
 * The kernel interfaces of SPAM's build sandbox (D-112): namespaces, root changes and
 * the host name. On a host only harmless paths run: invalid arguments, operations on
 * missing paths, and namespace changes inside a forked child that then exits. As PID 1
 * in QEMU (root) a forked child also builds a private mount namespace, moves a tmpfs
 * onto "/", pivots into a second tmpfs and checks what it sees.
 */

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/capability.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"

/* Waits for `pid` and returns its exit status, or -1 if it did not exit normally. */
static int child_status(pid_t pid)
{
    int status = 0;

    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}

static int userns_errno(int e)
{
    return e == EPERM || e == EINVAL || e == ENOSPC || e == EUSERS;
}

/*
 * Host runs only: records a skipped check as one line in the file "libc-test-skips" in
 * the working directory (a fresh directory per run); scripts/tests/libc-test.sh turns
 * each line into a "libc-test: SKIP:" line in its output, log and report. stdout is
 * compared byte for byte, so the binary itself does not print the line there.
 */
static void note_skip(const char *reason)
{
    static const char newline = '\n';
    int fd = open("libc-test-skips", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);

    if (fd < 0) {
        expect(0, "a skipped check could not be recorded in libc-test-skips");
        return;
    }
    if (write(fd, reason, strlen(reason)) != (ssize_t)strlen(reason) ||
        write(fd, &newline, 1) != 1)
        expect(0, "a skipped check could not be recorded in libc-test-skips");
    (void)close(fd);
}

/* expect() with the returned value and errno in the failure message. */
static void expect_value(int ok, const char *what, long value, int error)
{
    char message[256];

    if (ok) {
        expect(1, what);
        return;
    }
    (void)snprintf(message, sizeof message, "%s (returned %ld, errno %d)", what, value, error);
    expect(0, message);
}

static void test_unshare_and_clone(void)
{
    pid_t pid;
    long r;
    int e;

    errno = 0;
    expect(strcmp(strerror(EUSERS), "Too many users") == 0, "strerror describes EUSERS");
    errno = 0;
    r = unshare(0);
    e = errno;
    if (r == -1 && e == EPERM && !libc_test_is_init) {
        /* With no flags the kernel checks nothing and returns 0 (kernel/fork.c,
         * ksys_unshare), so EPERM can only come from a system-call filter, such as a
         * container's default seccomp profile, which refuses every unshare. Only the
         * three unshare checks are skipped, and only on a host; as PID 1 in QEMU this
         * is a failure like any other. */
        note_skip("unshare: refused by a system-call filter (unshare(0) returned EPERM, "
                  "which the kernel never does)");
    } else {
        expect_value(r == 0, "unshare(0) changes nothing and succeeds", r, e);
        errno = 0;
        r = unshare(0x1);
        e = errno;
        expect_value(r == -1 && e == EINVAL, "unshare rejects an unknown flag with EINVAL", r, e);

        pid = fork();
        if (pid == 0)
            _exit(unshare(CLONE_FILES) == 0 ? 0 : (errno > 0 && errno < 200 ? errno : 200));
        r = child_status(pid);
        expect_value(r == 0, "unshare(CLONE_FILES) succeeds in a child (value: the child's errno)",
                     r, 0);
    }

    errno = 0;
    expect(slop_clone(CLONE_VM) == -1 && errno == EINVAL,
           "slop_clone refuses CLONE_VM with EINVAL");
    errno = 0;
    expect(slop_clone(17) == -1 && errno == EINVAL,
           "slop_clone refuses an exit-signal or other non-namespace bit");
    errno = 0;
    expect(slop_clone(CLONE_THREAD | CLONE_SIGHAND | CLONE_VM) == -1 && errno == EINVAL,
           "slop_clone refuses thread flags");

    pid = slop_clone(0);
    if (pid == 0)
        _exit(23);
    expect(child_status(pid) == 23, "slop_clone(0) forks and reports the child's status");

    pid = slop_clone(CLONE_NEWUSER | CLONE_NEWPID);
    if (pid == 0)
        _exit(getpid() == 1 ? 0 : 1);
    if (pid > 0)
        expect(child_status(pid) == 0, "a CLONE_NEWPID child is PID 1 of its namespace");
    else if (libc_test_is_init)
        expect(0, "slop_clone(CLONE_NEWUSER|CLONE_NEWPID) works as root in QEMU");
    else
        expect(userns_errno(errno), "a refused user namespace fails with a defined errno");
}

static void test_root_change_errors(void)
{
    errno = 0;
    expect(pivot_root("/slop-no-such-root", "/slop-no-such-root") == -1 &&
           (errno == EPERM || errno == ENOENT),
           "pivot_root on a missing path fails with EPERM or ENOENT");
    errno = 0;
    expect(chroot("/slop-no-such-root") == -1 && errno == ENOENT,
           "chroot on a missing path fails with ENOENT");
    errno = 0;
    expect(chroot("") == -1 && errno == ENOENT, "chroot on an empty path fails with ENOENT");
}

/* In a child: a new UTS namespace where possible, then the host name. */
static int hostname_child(void)
{
    static const char name[] = "slop-uts-test";
    static const char too_long[66] =
        "0123456789012345678901234567890123456789012345678901234567890123x";
    struct utsname u;

    if (unshare(CLONE_NEWUTS) != 0) {
        /* Without CAP_SYS_ADMIN the host name cannot be set either; a 65-byte name is
         * refused whatever the reason, so this never changes the host. */
        if (errno != EPERM)
            return 1;
        if (sethostname(too_long, 65) != -1 || (errno != EPERM && errno != EINVAL))
            return 2;
        return 0;
    }
    if (sethostname(name, sizeof name - 1) != 0)
        return 3;
    if (uname(&u) != 0 || strcmp(u.nodename, name) != 0)
        return 4;
    if (sethostname(too_long, 65) != -1 || errno != EINVAL)
        return 5;
    return 0;
}

static void test_hostname(void)
{
    long r;
    struct utsname before;
    struct utsname after;
    pid_t pid;

    expect(uname(&before) == 0, "uname before the host-name test");
    pid = fork();
    if (pid == 0)
        _exit(hostname_child());
    r = child_status(pid);
    expect_value(r == 0, "sethostname works in a new UTS namespace or is refused without one "
                 "(value: the failed step)", r, 0);
    expect(uname(&after) == 0 && strcmp(before.nodename, after.nodename) == 0,
           "the caller's host name is unchanged");
}

/* QEMU only (PID 1, root): returns 0 or the number of the step that failed. */
static int pivot_child(void)
{
    struct stat st;
    int fd;

    if (unshare(CLONE_NEWNS) != 0)
        return 1;
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) != 0)
        return 2;
    if (mount("tmpfs", "/slop-ns-a", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") != 0)
        return 3;
    if (chdir("/slop-ns-a") != 0)
        return 4;
    /* The initramfs root cannot be pivoted away; move the tmpfs onto it first. */
    if (mount(".", "/", NULL, MS_MOVE, NULL) != 0)
        return 5;
    if (chroot(".") != 0 || chdir("/") != 0)
        return 6;
    if (mkdir("/b", 0755) != 0)
        return 7;
    fd = open("/old-marker", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 || close(fd) != 0)
        return 8;
    if (mount("tmpfs", "/b", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") != 0)
        return 9;
    fd = open("/b/new-marker", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 || close(fd) != 0)
        return 10;
    if (chdir("/b") != 0)
        return 11;
    if (pivot_root(".", ".") != 0)
        return 12;
    if (umount2(".", MNT_DETACH) != 0)
        return 13;
    if (chdir("/") != 0)
        return 14;
    if (stat("/new-marker", &st) != 0)
        return 15;
    if (stat("/old-marker", &st) == 0 || errno != ENOENT)
        return 16;
    if (chroot("/no-such-dir") != -1 || errno != ENOENT)
        return 17;
    return 0;
}

static void test_pivot_root(void)
{
    long r;
    struct stat st;
    pid_t pid;

    expect(mkdir("/slop-ns-a", 0755) == 0, "mkdir the pivot test's mount point");
    pid = fork();
    if (pid == 0)
        _exit(pivot_child());
    r = child_status(pid);
    expect_value(r == 0, "a private mount namespace: tmpfs, MS_MOVE onto /, chroot, pivot_root, "
                 "umount2 (value: the failed step)", r, 0);
    expect(stat("/slop-ns-a/old-marker", &st) != 0 && errno == ENOENT,
           "the child's mounts and files are not visible to the parent");
    expect(rmdir("/slop-ns-a") == 0, "the pivot test's mount point is empty afterwards");
}

/* In a child (any user): returns 0 or the number of the step that failed. */
static int prctl_child(void)
{
    struct slop_cap_header header = {SLOP_CAPABILITY_VERSION_3, 0};
    struct slop_cap_data data[SLOP_CAPABILITY_U32S];
    struct slop_cap_data none[SLOP_CAPABILITY_U32S];
    int signal = 0;
    int bit;

    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 ||
        prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1)
        return 1;
    if (prctl(PR_SET_PDEATHSIG, 9, 0, 0, 0) != 0 ||
        prctl(PR_GET_PDEATHSIG, (unsigned long)&signal, 0, 0, 0) != 0 || signal != 9)
        return 2;
    if (prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0 || prctl(PR_GET_DUMPABLE, 0, 0, 0, 0) != 0 ||
        prctl(PR_SET_DUMPABLE, 1, 0, 0, 0) != 0 || prctl(PR_GET_DUMPABLE, 0, 0, 0, 0) != 1)
        return 3;
    bit = prctl(PR_CAPBSET_READ, CAP_CHOWN, 0, 0, 0);
    if (bit != 0 && bit != 1)
        return 4;
    if (prctl(PR_CAPBSET_READ, 1000, 0, 0, 0) != -1 || errno != EINVAL)
        return 5;
    if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0) != 0 ||
        prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, CAP_CHOWN, 0, 0) != 0)
        return 6;
    if (prctl(0x7fff0000, 0, 0, 0, 0) != -1 || errno != EINVAL)
        return 7;
    if (capget(&header, data) != 0)
        return 8;
    if (data[0].effective & (1U << CAP_SETPCAP)) {
        /* Root (QEMU, or the CI job as root): the bounding set and the security bits
         * can be changed, here only for this child. */
        if (prctl(PR_CAPBSET_DROP, CAP_CHOWN, 0, 0, 0) != 0 ||
            prctl(PR_CAPBSET_READ, CAP_CHOWN, 0, 0, 0) != 0)
            return 9;
        if (prctl(PR_SET_SECUREBITS, SECBIT_NOROOT | SECBIT_NOROOT_LOCKED, 0, 0, 0) != 0 ||
            prctl(PR_GET_SECUREBITS, 0, 0, 0, 0) !=
                (int)(SECBIT_NOROOT | SECBIT_NOROOT_LOCKED))
            return 10;
    } else if (prctl(PR_CAPBSET_DROP, CAP_CHOWN, 0, 0, 0) != -1 || errno != EPERM) {
        return 11;
    }
    header.version = 0x1234;
    if (capget(&header, data) != -1 || errno != EINVAL ||
        header.version != SLOP_CAPABILITY_VERSION_3)
        return 12;
    memset(none, 0, sizeof none);
    if (capset(&header, none) != 0)
        return 13;
    memset(data, 0xff, sizeof data);
    if (capget(&header, data) != 0)
        return 14;
    for (bit = 0; bit < SLOP_CAPABILITY_U32S; bit++) {
        if (data[bit].effective != 0 || data[bit].permitted != 0 ||
            data[bit].inheritable != 0)
            return 15;
    }
    /* Without CAP_SETPCAP neither the bounding set nor the security bits change. */
    if (prctl(PR_CAPBSET_DROP, CAP_SYS_ADMIN, 0, 0, 0) != -1 || errno != EPERM)
        return 16;
    if (prctl(PR_SET_SECUREBITS, SECBIT_KEEP_CAPS_LOCKED, 0, 0, 0) != -1 || errno != EPERM)
        return 17;
    /* A dropped permitted set cannot be raised again. */
    none[0].permitted = 1U << CAP_CHOWN;
    none[0].effective = 1U << CAP_CHOWN;
    if (capset(&header, none) != -1 || errno != EPERM)
        return 18;
    return 0;
}

static void test_prctl_and_capabilities(void)
{
    long r;
    pid_t pid = fork();

    if (pid == 0)
        _exit(prctl_child());
    r = child_status(pid);
    expect_value(r == 0,
           "prctl (no_new_privs, pdeathsig, dumpable, bounding set, ambient, securebits) "
           "and capget/capset in a child (value: the failed step)", r, 0);
}

/* In a child: returns 0 or the number of the step that failed. */
static int rlimit_child(void)
{
    static const char twenty[] = "01234567890123456789";
    struct rlimit r;
    struct rlimit got;
    struct sigaction ignore;
    int fd;

    if (getrlimit(RLIMIT_NOFILE, &r) != 0 || r.rlim_cur > r.rlim_max)
        return 1;
    if (r.rlim_max < 16)
        return 2;
    r.rlim_cur = 16;
    if (setrlimit(RLIMIT_NOFILE, &r) != 0 || getrlimit(RLIMIT_NOFILE, &got) != 0 ||
        got.rlim_cur != 16 || got.rlim_max != r.rlim_max)
        return 3;
    /* fcntl(F_DUPFD) instead of dup2: the analyzer does not treat these numbered
     * descriptors as leaks; fd 15 is closed again by close_range in this child. */
    if (fcntl(0, F_DUPFD, 15) != 15 || fcntl(0, F_DUPFD, 16) != -1 || errno != EINVAL)
        return 4;
    if (close_range(15, 15, 0) != 0)
        return 4;
    r.rlim_cur = 0;
    r.rlim_max = 0;
    if (setrlimit(RLIMIT_CORE, &r) != 0 || getrlimit(RLIMIT_CORE, &got) != 0 ||
        got.rlim_cur != 0 || got.rlim_max != 0)
        return 7;
    r.rlim_max = 1;
    if (setrlimit(RLIMIT_CORE, &r) == 0) {
        if (geteuid() != 0)
            return 8;
    } else if (errno != EPERM) {
        return 9;
    }
    /* A file-size limit: the write stops at the limit, then EFBIG (SIGXFSZ ignored). */
    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    if (sigaction(SIGXFSZ, &ignore, NULL) != 0)
        return 10;
    r.rlim_cur = 10;
    r.rlim_max = 10;
    if (setrlimit(RLIMIT_FSIZE, &r) != 0)
        return 11;
    fd = open("slop-fsize-test", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return 12;
    if (write(fd, twenty, 20) != 10 || write(fd, twenty, 1) != -1 || errno != EFBIG) {
        (void)close(fd);
        (void)unlink("slop-fsize-test");
        return 13;
    }
    if (close(fd) != 0 || unlink("slop-fsize-test") != 0)
        return 14;
    return 0;
}

static int close_range_child(void)
{
    int fd;

    if (fcntl(0, F_DUPFD, 40) != 40 || fcntl(0, F_DUPFD, 41) != 41 ||
        fcntl(0, F_DUPFD, 42) != 42)
        return 1;
    if (close_range(40, 41, CLOSE_RANGE_CLOEXEC) != 0)
        return 2;
    if (fcntl(40, F_GETFD) != FD_CLOEXEC || fcntl(41, F_GETFD) != FD_CLOEXEC ||
        fcntl(42, F_GETFD) != 0)
        return 3;
    if (close_range(41, 42, 0) != 0)
        return 4;
    if (fcntl(41, F_GETFD) != -1 || errno != EBADF || fcntl(42, F_GETFD) != -1 ||
        errno != EBADF || fcntl(40, F_GETFD) != FD_CLOEXEC)
        return 5;
    if (close_range(5, 4, 0) != -1 || errno != EINVAL)
        return 6;
    if (close_range(0, 0, 0x100) != -1 || errno != EINVAL)
        return 7;
    if (close_range(40, ~0U, 0) != 0 || fcntl(40, F_GETFD) != -1 || errno != EBADF)
        return 8;
    /* O_PATH: a descriptor that names the directory but cannot read it. */
    fd = open(".", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return 9;
    {
        char byte;
        struct stat st;
        int step = 0;

        if (read(fd, &byte, 1) != -1 || errno != EBADF)
            step = 10;
        else if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode))
            step = 11;
        if (close(fd) != 0 && step == 0)
            step = 12;
        return step;
    }
}

static void test_limits_and_descriptors(void)
{
    long r;
    pid_t pid = fork();

    if (pid == 0)
        _exit(rlimit_child());
    r = child_status(pid);
    expect_value(r == 0, "getrlimit/setrlimit: NOFILE, CORE, FSIZE (EFBIG at the limit) and "
                 "EINVAL cases (value: the failed step)", r, 0);
    pid = fork();
    if (pid == 0)
        _exit(close_range_child());
    r = child_status(pid);
    expect_value(r == 0, "close_range closes or marks a range; O_PATH descriptors "
                 "(value: the failed step)", r, 0);
}

void test_sandbox(void)
{
    test_limits_and_descriptors();
    test_prctl_and_capabilities();
    test_unshare_and_clone();
    test_root_change_errors();
    test_hostname();
    if (libc_test_is_init)
        test_pivot_root();
}
