/* QEMU-only PID 1 fixture for the native Rust compiler package (R6, D-167).
 * It installs the signed package as uid 1000 with SPAM, verifies it, compiles
 * and runs a std Rust program with the packaged rustc and rust-slopld, removes the
 * package and verifies that the base system still works. */
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define PACKAGE "/input/rust-1.100.1-x86_64.slpkg"
#define KEY "/input/packages.pub"
#define HOME_DIR "/home/guest"
#define LOG "/home/guest/last.log"

static int checks;
static int failed;

static void say(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    size_t len = (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1;
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(1, buf + done, len - done);
        if (w <= 0)
            break;
        done += (size_t)w;
    }
}

static void check(int ok, const char *label)
{
    checks++;
    if (!ok)
        failed++;
    say("rustc-native: %s: %s\n", ok ? "PASS" : "FAIL", label);
}

static int dump_file(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char buf[512];
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        ssize_t done = 0;
        while (done < n) {
            ssize_t w = write(1, buf + done, (size_t)(n - done));
            if (w <= 0)
                break;
            done += w;
        }
    }
    (void)close(fd);
    return 0;
}

static char *const child_env[] = {
    "HOME=" HOME_DIR,
    "PATH=" HOME_DIR "/.local/bin:/bin",
    "TMPDIR=" HOME_DIR "/tmp",
    "LC_ALL=C",
    NULL,
};

/* Run an absolute program as uid (gid == uid), redirecting stdout/stderr to
 * out_path (or /dev/null), returning the exit status (or -1). */
static int run_program(int uid, const char *program, char *const argv[],
                       const char *out_path)
{
    int fd = open(out_path != NULL ? out_path : "/dev/null",
                  O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0) {
        (void)close(fd);
        return -1;
    }
    if (pid == 0) {
        if (setgid(uid) != 0 || setuid(uid) != 0)
            _exit(126);
        if (dup2(fd, 1) != 1 || dup2(fd, 2) != 2)
            _exit(126);
        if (fd > 2)
            (void)close(fd);
        execve(program, argv, (char *const *)child_env);
        _exit(127);
    }
    (void)close(fd);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return -1;
}

static int run_command(int uid, const char *program, char *const argv[],
                       const char *label)
{
    int status = run_program(uid, program, argv, LOG);
    if (status != 0) {
        say("rustc-native: %s failed with status %d; log follows\n",
                label, status);
        (void)dump_file(LOG);
    }
    return status;
}

static int read_text(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    size_t used = 0;
    while (used + 1 < cap) {
        ssize_t n = read(fd, buf + used, cap - 1 - used);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            (void)close(fd);
            return -1;
        }
        if (n == 0)
            break;
        used += (size_t)n;
    }
    (void)close(fd);
    buf[used] = '\0';
    return (int)used;
}

static int prepare_fs(void)
{
    if (mkdir("/dev", 0755) != 0 && errno != EEXIST)
        return -1;
    if (mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3)) != 0 &&
        errno != EEXIST)
        return -1;
    if (mkdir("/proc", 0755) != 0 && errno != EEXIST)
        return -1;
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC,
              NULL) != 0 && errno != EBUSY)
        return -1;
    if (mkdir("/tmp", 01777) != 0 && errno != EEXIST)
        return -1;
    if (chmod("/tmp", 01777) != 0)
        return -1;
    if (mkdir("/home", 0755) != 0 && errno != EEXIST)
        return -1;
    if (mkdir(HOME_DIR, 0755) != 0 && errno != EEXIST)
        return -1;
    char tmp[64];
    strcpy(tmp, HOME_DIR "/tmp");
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
        return -1;
    const char *owned[] = {HOME_DIR, HOME_DIR "/tmp"};
    for (size_t i = 0; i < sizeof owned / sizeof owned[0]; i++) {
        if (chown(owned[i], 1000, 1000) != 0)
            return -1;
    }
    return 0;
}

static void prepare_loopback(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    struct ifreq req;
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, "lo", 3);
    if (ioctl(fd, SIOCGIFFLAGS, &req) == 0 &&
        (req.ifr_flags & IFF_LOOPBACK) != 0) {
        req.ifr_flags = (short)(req.ifr_flags | IFF_UP);
        (void)ioctl(fd, SIOCSIFFLAGS, &req);
    }
    (void)close(fd);
}

static int fixture_main(void)
{
    if (getpid() != 1) {
        say("rustc-native: QEMU PID 1 only\n");
        return 2;
    }
    if (prepare_fs() != 0) {
        say("rustc-native: filesystem setup failed: %d\n", errno);
        failed++;
    }
    prepare_loopback();

    struct stat st;
    check(lstat(HOME_DIR "/.local/bin/rustc", &st) != 0 && errno == ENOENT &&
          lstat(HOME_DIR "/.local/bin/rust-slopld", &st) != 0 && errno == ENOENT &&
          lstat(HOME_DIR "/.local/lib/rustlib", &st) != 0 && errno == ENOENT,
          "the rust tools and library are absent before install");

    char *const install[] = {
        "/bin/spam", "install", PACKAGE, "--key", KEY, NULL
    };
    check(run_command(1000, "/bin/spam", install, "spam install") == 0,
          "SPAM installs the signed rust package");

    char *const verify[] = {"/bin/spam", "verify", "rust", NULL};
    check(run_command(1000, "/bin/spam", verify, "spam verify") == 0,
          "SPAM verify checks the installed package");

    char *const version[] = {
        HOME_DIR "/.local/bin/rustc", "--version", NULL
    };
    char out[256];
    int vstatus = run_program(1000, version[0], version, LOG);
    int vlen = read_text(LOG, out, sizeof out);
    check(vstatus == 0 && vlen > 0 &&
              strstr(out, "rustc 1.100.1") != NULL,
          "packaged rustc reports its version");

    char *const compile[] = {
        HOME_DIR "/.local/bin/rustc", "--edition=2024",
        "/input/hello.rs", "-o", HOME_DIR "/hello", NULL
    };
    check(run_command(1000, compile[0], compile, "rustc compile") == 0,
          "packaged rustc compiles a std Rust program");

    char *const run_hello[] = {HOME_DIR "/hello", NULL};
    check(run_program(1000, run_hello[0], run_hello, LOG) == 0,
          "the native Rust program runs");
    int hlen = read_text(LOG, out, sizeof out);
    check(hlen > 0 &&
              strstr(out, "native rustc: hello\n") != NULL &&
              strstr(out, "threads ok\n") != NULL &&
              strstr(out, "fs ok\n") != NULL,
          "the Rust program's std output matches");

    char *const remove[] = {"/bin/spam", "remove", "rust", NULL};
    check(run_command(1000, "/bin/spam", remove, "spam remove") == 0,
          "SPAM removes the rust package");

    check(lstat(HOME_DIR "/.local/bin/rustc", &st) != 0 && errno == ENOENT &&
          lstat(HOME_DIR "/.local/bin/rust-slopld", &st) != 0 && errno == ENOENT &&
          lstat(HOME_DIR "/.local/lib/rustlib", &st) != 0 && errno == ENOENT,
          "removing the package removes both executable links and lib/rustlib");

    char *const base[] = {"/bin/slophello", NULL};
    check(run_program(0, "/bin/slophello", base, LOG) == 0,
          "the base system still works after removal");

    say("rustc-native: %s (%d checks)\n",
            failed == 0 ? "PASS" : "FAIL", checks);
    if (failed == 0)
        say("rustc-native: PASS\n");
    (void)slop_reboot(SLOP_REBOOT_POWER_OFF);
    for (;;) {
        for (volatile unsigned i = 0; i < 100000000U; i++)
            ;
    }
    return failed == 0 ? 0 : 1;
}

int main(void)
{
    return fixture_main();
}
