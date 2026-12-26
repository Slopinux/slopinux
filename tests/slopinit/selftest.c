/*
 * End-to-end slopinit test, run as the "selftest" service in QEMU. It talks to the real
 * slopctl/sloplog binaries, checks the mounts, environment, service lifecycle, journal
 * and orphan reaping, then powers the VM off.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "control-messages.h"

static int failures;

static void sleep_ms(unsigned int ms)
{
    struct timespec req;

    req.tv_sec = (time_t)(ms / 1000U);
    req.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&req, &req) != 0 && errno == EINTR)
        ;
}

static void check(int condition, const char *what)
{
    if (condition) {
        (void)printf("slopinit-selftest: PASS: %s\n", what);
    } else {
        failures++;
        (void)printf("slopinit-selftest: FAIL: %s\n", what);
    }
}

static int contains(const char *haystack, const char *needle)
{
    return strstr(haystack, needle) != NULL;
}

static int count_occurrences(const char *haystack, const char *needle)
{
    int count = 0;
    size_t len = strlen(needle);

    while ((haystack = strstr(haystack, needle)) != NULL) {
        count++;
        haystack += len;
    }
    return count;
}

static int run_capture(const char *program, char *const argv[], char *output,
                       size_t cap)
{
    int fds[2];
    pid_t pid;
    int status;
    size_t used = 0;

    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        (void)dup2(fds[1], 1);
        (void)dup2(fds[1], 2);
        (void)close(fds[0]);
        if (fds[1] > 2)
            (void)close(fds[1]);
        execve(program, argv, environ);
        _exit(127);
    }
    (void)close(fds[1]);
    if (pid < 0) {
        (void)close(fds[0]);
        return -1;
    }
    for (;;) {
        size_t room = cap - 1 - used;
        ssize_t n;

        if (room != 0) {
            n = read(fds[0], output + used, room);
        } else {
            char discard[4096];

            n = read(fds[0], discard, sizeof discard);
        }
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        if (room != 0)
            used += (size_t)n;
    }
    output[used] = '\0';
    (void)close(fds[0]);
    do {
        pid = waitpid(pid, &status, 0);
    } while (pid < 0 && errno == EINTR);
    if (pid < 0)
        return -1;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
}

static int start_capture(const char *program, char *const argv[], int *read_fd,
                         pid_t *child)
{
    int fds[2];
    pid_t pid;

    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        (void)dup2(fds[1], 1);
        (void)dup2(fds[1], 2);
        (void)close(fds[0]);
        if (fds[1] > 2)
            (void)close(fds[1]);
        execve(program, argv, environ);
        _exit(127);
    }
    (void)close(fds[1]);
    if (pid < 0) {
        (void)close(fds[0]);
        return -1;
    }
    *read_fd = fds[0];
    *child = pid;
    return 0;
}

static unsigned long long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000ULL +
           (unsigned long long)ts.tv_nsec / 1000000ULL;
}

/*
 * Read from FD until NEEDLE appears or TIMEOUT_MS passes. The bound is time, not the
 * number of reads, so a talkative writer cannot use it up early. When OUTPUT fills,
 * the newer half is kept (a sliding tail), so a late NEEDLE is still found.
 */
static int read_until(int fd, char *output, size_t cap, const char *needle,
                      unsigned int timeout_ms)
{
    size_t used = 0;
    unsigned long long deadline = now_ms() + timeout_ms;

    if (cap < 2)
        return 0;
    output[0] = '\0';
    for (;;) {
        struct pollfd descriptor;
        unsigned long long now = now_ms();
        int ready;
        ssize_t n;

        if (now >= deadline)
            return 0;
        descriptor.fd = fd;
        descriptor.events = POLLIN | POLLHUP;
        descriptor.revents = 0;
        ready = poll(&descriptor, 1, (int)(deadline - now < 250 ? deadline - now : 250));
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (ready == 0)
            continue;
        if (used + 1 >= cap) {
            size_t keep = (cap - 1) / 2;

            memmove(output, output + used - keep, keep);
            used = keep;
            output[used] = '\0';
        }
        n = read(fd, output + used, cap - used - 1);
        if (n > 0) {
            used += (size_t)n;
            output[used] = '\0';
            if (contains(output, needle))
                return 1;
        } else if (n == 0) {
            return contains(output, needle);
        } else if (errno != EINTR) {
            return 0;
        }
    }
}

static int run(const char *program, const char *arg1, const char *arg2,
               char *output, size_t cap)
{
    char *argv[4];

    argv[0] = (char *)program;
    argv[1] = (char *)arg1;
    argv[2] = (char *)arg2;
    argv[3] = NULL;
    if (arg1 == NULL) {
        argv[1] = NULL;
    } else if (arg2 == NULL) {
        argv[2] = NULL;
    }
    return run_capture(program, argv, output, cap);
}

static void test_mounts_and_environment(void)
{
    struct stat st;
    char output[4096];

    check(stat("/", &st) == 0 && S_ISDIR(st.st_mode) &&
              (st.st_mode & 0777) == 0755,
          "/ is a 0755 directory");
    check(stat("/proc/self/stat", &st) == 0 && S_ISREG(st.st_mode),
          "/proc is mounted");
    check(stat("/sys/kernel", &st) == 0 && S_ISDIR(st.st_mode),
          "/sys is mounted");
    check(stat("/dev/console", &st) == 0 && S_ISCHR(st.st_mode),
          "/dev/console is a character device");
    check(stat("/dev/null", &st) == 0 && S_ISCHR(st.st_mode),
          "devtmpfs provides /dev/null");
    check(stat("/run", &st) == 0 && S_ISDIR(st.st_mode), "/run exists");
    /* The tmpfs default is 1777; /run must not be world-writable (STATUS audit). */
    check(stat("/run", &st) == 0 && (st.st_mode & 07777) == 0755 &&
              st.st_uid == 0 && st.st_gid == 0,
          "/run is root:root 0755, not world-writable");
    check(stat("/tmp", &st) == 0 && (st.st_mode & 07777) == 01777,
          "/tmp is sticky and world-writable (1777)");
    {
        struct statfs fs;
        FILE *meminfo = fopen("/proc/meminfo", "r");
        char line[128];
        unsigned long pages = 0;
        int closed = -1;

        if (meminfo != NULL) {
            size_t used = 0;
            int c;

            while (used < sizeof line - 1 && (c = fgetc(meminfo)) != EOF) {
                line[used++] = (char)c;
                if (c == '\n')
                    break;
            }
            line[used] = '\0';
            if (ferror(meminfo) == 0 && strncmp(line, "MemTotal:", 9) == 0) {
                const char *p = line + 9;
                unsigned long kib = 0;
                int valid;

                while (*p == ' ')
                    p++;
                valid = *p >= '0' && *p <= '9';
                while (*p >= '0' && *p <= '9') {
                    unsigned long digit = (unsigned long)(*p++ - '0');

                    if (kib > (~0UL - digit) / 10) {
                        valid = 0;
                        break;
                    }
                    kib = kib * 10 + digit;
                }
                if (valid && strcmp(p, " kB\n") == 0)
                    pages = kib / 4;
            }
            closed = fclose(meminfo);
        }
        /* Linux x86_64 has 4096-byte pages; allow one page for rounding. Read
         * capacity instead of filling tmpfs, so the test cannot exhaust the VM. */
        check(pages >= 10 && closed == 0 && statfs("/run", &fs) == 0 &&
                  fs.f_type == 0x01021994 && fs.f_bsize == 4096 &&
                  fs.f_blocks >= pages / 10 && fs.f_blocks <= pages / 10 + 1,
              "/run tmpfs capacity is ten percent of guest RAM");
    }
    {
        int fd = open("/run/slop/selftest-probe", O_WRONLY | O_CREAT | O_TRUNC |
                                                    O_CLOEXEC, 0600);

        check(fd >= 0, "/run is writable");
        if (fd >= 0) {
            (void)write(fd, "ok", 2);
            (void)close(fd);
            (void)unlink("/run/slop/selftest-probe");
        }
    }
    check(getenv("PATH") != NULL && strcmp(getenv("PATH"), "/bin") == 0,
          "PATH is set");
    check(getenv("HOME") != NULL && strcmp(getenv("HOME"), "/root") == 0,
          "HOME is set");
    check(getenv("USER") != NULL && strcmp(getenv("USER"), "root") == 0,
          "USER is set");
    check(getenv("TERM") != NULL && strcmp(getenv("TERM"), "linux") == 0,
          "TERM is set");
    check(getenv("SHELL") != NULL && strcmp(getenv("SHELL"), "/bin/slopsh") == 0,
          "SHELL points to slopsh");

    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0,
          "slopctl list succeeds");
    check(contains(output, "logger") && contains(output, "sleeper") &&
              contains(output, "flaky") && contains(output, "stubborn"),
          "slopctl list shows the boot services and does not truncate at END");
    check(run("/bin/slopctl", "status", "sleeper", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "sleeper is running");
}

static void test_service_users(void)
{
    char output[4096];
    struct stat st;

    check(stat("/etc/slop/root-only", &st) == 0 &&
              (st.st_mode & 0777) == 0600,
          "the root-only service-user file is mode 0600");
    check(run("/bin/slopctl", "status", "baduser", output, sizeof output) == 0 &&
              contains(output, "state=failed"),
          "a unit with a missing user is failed at load");
    check(run("/bin/slopctl", "start", "baduser", output, sizeof output) != 0,
          "a unit with a missing user cannot be started");
    check(run("/bin/slopctl", "status", "badgroup", output, sizeof output) == 0 &&
              contains(output, "state=failed"),
          "a unit with a missing group is failed at load");
    check(run("/bin/slopctl", "start", "badgroup", output, sizeof output) != 0,
          "a unit with a missing group cannot be started");
    check(run("/bin/slopctl", "status", "badpriv", output, sizeof output) == 0 &&
              contains(output, "state=failed"),
          "a failed initgroups drop fails only its unit");
    check(run("/bin/slopctl", "status", "selftest", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "PID 1 still runs after the missing identity and failed-drop units");
    check(stat("/run/slop/control.sock", &st) == 0 &&
              (st.st_mode & 0777) == 0600,
          "the control socket stays root-only");
    check(stat("/run/slop/log.sock", &st) == 0 &&
              (st.st_mode & 0777) == 0600,
          "the journal ingest socket stays root-only");
}

static void test_slopbox(void)
{
    char output[4096];

    check(run("/bin/slopbox", "echo", "hello", output, sizeof output) == 0 &&
              contains(output, "hello\n"),
          "slopbox echo runs");
    check(run("/bin/echo", "from-symlink", NULL, output, sizeof output) == 0 &&
              contains(output, "from-symlink\n"),
          "slopbox dispatches through a command symlink");
    check(run("/bin/slopbox", "pwd", NULL, output, sizeof output) == 0 &&
              contains(output, "/\n"),
          "slopbox pwd runs");
    check(run("/bin/slopbox", "ls", "/", output, sizeof output) == 0 &&
              contains(output, "bin") && contains(output, "etc"),
          "slopbox ls runs");
    check(run("/bin/slopbox", "cat",
              "/etc/slop/services/available/hello.conf", output,
              sizeof output) == 0 &&
              contains(output, "exec = /bin/slopinit-test-service"),
          "slopbox cat reads a unit");
    check(run("/bin/slopbox", "uname", "-s", output, sizeof output) == 0 &&
              contains(output, "Linux"),
          "slopbox uname runs");
    check(run("/bin/slopbox", "printf", "x=%d", output,
              sizeof output) == 0, "slopbox printf runs");
}

static void test_slopbox_tools(void)
{
    char output[8192];
    char pid[32];
    char *find_args[] = { (char *)"/bin/slopbox", (char *)"find",
                          (char *)"/etc/slop/services/available",
                          (char *)"-name", (char *)"*.conf", NULL };
    char *grep_args[] = { (char *)"/bin/slopbox", (char *)"grep",
                          (char *)"exec",
                          (char *)"/etc/slop/services/available/hello.conf",
                          NULL };
    char *sort_args[] = { (char *)"/bin/slopbox", (char *)"sort", (char *)"-n",
                          (char *)"/tmp/slopbox-sort", NULL };
    char *ps_args[] = { (char *)"/bin/slopbox", (char *)"ps", NULL };
    char *kill_args[] = { (char *)"/bin/slopbox", (char *)"kill", (char *)"-0",
                          pid, NULL };
    char *kill_bad_args[] = { (char *)"/bin/slopbox", (char *)"kill",
                              (char *)"-BOGUS", pid, NULL };
    char *df_args[] = { (char *)"/bin/slopbox", (char *)"df", (char *)"/", NULL };
    char *df_mount_args[] = { (char *)"/bin/slopbox", (char *)"df",
                              (char *)"/tmp/slopbox-mnt", NULL };
    char *mount_args[] = { (char *)"/bin/slopbox", (char *)"mount",
                           (char *)"-t", (char *)"tmpfs", (char *)"-o",
                           (char *)"exec,relatime,mode=755", (char *)"tmpfs",
                           (char *)"/tmp/slopbox-mnt", NULL };
    char *mount_strict_args[] = { (char *)"/bin/slopbox", (char *)"mount",
                                  (char *)"-t", (char *)"tmpfs", (char *)"-o",
                                  (char *)"strictatime,mode=755", (char *)"tmpfs",
                                  (char *)"/tmp/slopbox-mnt", NULL };
    char *umount_args[] = { (char *)"/bin/slopbox", (char *)"umount",
                            (char *)"/tmp/slopbox-mnt", NULL };
    char *dmesg_args[] = { (char *)"/bin/slopbox", (char *)"dmesg", NULL };
    int fd;
    int mounted;

    check(run_capture(find_args[0], find_args, output, sizeof output) == 0 &&
              contains(output, "hello.conf"),
          "slopbox find finds a unit file");
    check(run_capture(grep_args[0], grep_args, output, sizeof output) == 0 &&
              contains(output, "exec = /bin/slopinit-test-service"),
          "slopbox grep finds the unit exec line");

    fd = open("/tmp/slopbox-sort", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
              0600);
    check(fd >= 0, "slopbox sort creates its input");
    if (fd >= 0) {
        check(write(fd, "10\n2\n1\n", 7) == 7, "slopbox sort writes its input");
        check(close(fd) == 0, "slopbox sort closes its input");
        check(run_capture(sort_args[0], sort_args, output, sizeof output) == 0 &&
                  strcmp(output, "1\n2\n10\n") == 0,
              "slopbox sort -n sorts numerically");
        check(unlink("/tmp/slopbox-sort") == 0, "slopbox sort removes its input");
    }

    check(run_capture(ps_args[0], ps_args, output, sizeof output) == 0 &&
              contains(output, "PID") && contains(output, "PPID"),
          "slopbox ps lists processes");
    (void)snprintf(pid, sizeof pid, "%d", (int)getpid());
    check(run_capture(kill_args[0], kill_args, output, sizeof output) == 0,
          "slopbox kill -0 checks its own process");
    check(run_capture(kill_bad_args[0], kill_bad_args, output,
                      sizeof output) == 2,
          "slopbox kill rejects an unknown signal");

    check(run_capture(df_args[0], df_args, output, sizeof output) == 0 &&
              contains(output, "Filesystem") && contains(output, "Use%"),
          "slopbox df reports the root filesystem");

    (void)rmdir("/tmp/slopbox-mnt");
    check(mkdir("/tmp/slopbox-mnt", 0700) == 0,
          "slopbox mount creates its mount point");
    mounted = run_capture(mount_args[0], mount_args, output,
                          sizeof output) == 0;
    check(mounted, "slopbox mount mounts tmpfs");
    if (mounted) {
        check(run_capture(df_mount_args[0], df_mount_args, output,
                          sizeof output) == 0 &&
                  contains(output, "/tmp/slopbox-mnt"),
              "slopbox df reports the tmpfs mount");
        check(run_capture(umount_args[0], umount_args, output,
                          sizeof output) == 0,
              "slopbox umount unmounts tmpfs");
    }
    check(rmdir("/tmp/slopbox-mnt") == 0,
          "slopbox umount leaves an empty mount point");

    check(mkdir("/tmp/slopbox-mnt", 0700) == 0,
          "slopbox mount creates a second mount point");
    mounted = run_capture(mount_strict_args[0], mount_strict_args, output,
                          sizeof output) == 0;
    check(mounted, "slopbox mount accepts strictatime");
    if (mounted)
        check(run_capture(umount_args[0], umount_args, output,
                          sizeof output) == 0,
              "slopbox umount unmounts the second tmpfs");
    check(rmdir("/tmp/slopbox-mnt") == 0,
          "slopbox umount leaves the second mount point empty");

    check(run_capture(dmesg_args[0], dmesg_args, output, sizeof output) == 0 &&
              (contains(output, "Linux version") ||
               contains(output, "Booting Linux")) &&
              !contains(output, "<6>"),
          "slopbox dmesg reads and strips kernel priorities");
}

static void test_slopsh(void)
{
    char output[4096];

    check(run("/bin/slopsh", "-c", "echo 'through PATH'; exit 7",
              output, sizeof output) == 7 && strcmp(output, "through PATH\n") == 0,
          "slopsh -c runs a slopbox symlink and preserves exit status");
    check(run("/bin/slopsh-smoke", "two words", NULL, output, sizeof output) == 19 &&
              contains(output, "hello from slopsh: [two words]\n") &&
              contains(output, "SLOPSH_SMOKE=hello from slopsh\n") &&
              !contains(output, "greeting="),
          "slopsh shebang, positional argument, local assignment and export");
    check(run("/bin/slopsh", "-c",
              "printf 'one\\ntwo\\n' | grep -F two >/tmp/slopsh-pipe;"
              " printf 'three\\n' >>/tmp/slopsh-pipe; cat </tmp/slopsh-pipe",
              output, sizeof output) == 0 && strcmp(output, "two\nthree\n") == 0,
          "slopsh pipes slopbox commands and redirects input, output and append");
    check(run("/bin/slopsh", "-c",
              "x=$(printf '%s' /bin/sl*box) &&\n"
              "  printf '%s|' \"$x\" /dev/con*le || printf failed",
              output, sizeof output) == 0 && strcmp(output, "/bin/slopbox|/dev/console|") == 0,
          "slopsh globs, command substitution, && and || across lines");
    check(run("/bin/slopsh", "-c",
              "f() {\n"
              "  local dir=\"$1\"\n"
              "  cd \"$dir\" && for x in *; do\n"
              "    case $x in console) printf '%s:' \"$x\";; esac\n"
              "  done\n"
              "}\n"
              "f /dev; (cd /; printf '%s:' \"$PWD\")\n"
              "cat <<EOF\n$PWD $dir\nEOF",
              output, sizeof output) == 0 && strcmp(output, "console:/:/dev \n") == 0,
          "slopsh functions, local, cd, for, case, subshell and here-document");
    /* As root, -r and -w pass on a mode 0 file but -x does not (access(2)). */
    check(run("/bin/slopsh", "-c",
              "printf '' >/tmp/slopsh-mode0 && chmod 0 /tmp/slopsh-mode0 &&\n"
              "[ -c /dev/console ] && [ -d /proc/1 ] && [ -x /bin/slopsh ] &&\n"
              "[ -r /tmp/slopsh-mode0 ] && [ -w /tmp/slopsh-mode0 ] &&\n"
              "! [ -x /tmp/slopsh-mode0 ] && ! [ -s /tmp/slopsh-mode0 ] &&\n"
              "true && ! false && test 3 -gt 2 && printf ok\n"
              "[ -b /dev/console ]; printf %s $?; [ a -eq 1 ] 2>/dev/null; printf %s $?",
              output, sizeof output) == 0 && strcmp(output, "ok12") == 0,
          "slopsh true, false, test and [ on the booted system");
    /* Stage 5 acceptance criterion 10: set --, shift, eval, a prefix assignment,
     * ${x:-default} and $((...)), with the other #13 features, via a #! line. */
    check(run("/bin/slopsh-posix", NULL, NULL, output, sizeof output) == 0 &&
              strcmp(output, "2:two words|eval:three|GREETING=prefix|default:5|set-once|"
                             "name.tar.gz:/archive/name|2|/home/slop/bin|command|0027|"
                             "first+rest of line|a|bvalue|dot-missing|dot|set-eu|\n") == 0,
          "slopsh POSIX script: set --, shift, eval, prefix assignment, ${:-}, $((...)), "
          "readonly, command, umask, read, getopts, ., set -eu from #!");
}

static void test_nolog(void)
{
    char output[4096];
    struct stat st;

    check(stat("/proc/self/stat", &st) == 0 && S_ISREG(st.st_mode),
          "without sloplogd: /proc is mounted");
    check(stat("/run/slop/control.sock", &st) == 0 && S_ISSOCK(st.st_mode),
          "without sloplogd: the control socket exists");
    errno = 0;
    check(stat("/run/slop/log.sock", &st) != 0 && errno == ENOENT,
          "without sloplogd: no journal socket exists");
    errno = 0;
    check(stat("/dev/log", &st) != 0 && errno == ENOENT,
          "without sloplogd: no /dev/log socket exists");
    errno = 0;
    check(stat("/bin/sloplogd", &st) != 0 && errno == ENOENT,
          "without sloplogd: the daemon binary is absent");
    check(run("/bin/slopctl", "status", "selftest", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "without sloplogd: PID 1 supervises selftest");
    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0 &&
              contains(output, "selftest"),
          "without sloplogd: PID 1 serves the control socket");
    /* A clean failure is exit 1 with the connect message, not a crash or exec error. */
    check(run("/bin/sloplog", "-u", "selftest", output, sizeof output) == 1 &&
              contains(output, "sloplog: cannot connect"),
          "without sloplogd: sloplog fails cleanly");
    /* flood wrote 80 KiB with no journal daemon: it exceeds its own 16 KiB share
     * of PID 1's 64 KiB queue, so the excess is dropped; PID 1 does not block and
     * the oneshot completed. */
    check(run("/bin/slopctl", "status", "flood", output, sizeof output) == 0 &&
              contains(output, "state=exited") && contains(output, "exit=0\n"),
          "without sloplogd: a share-overflowing oneshot completes");
    /* The logger unit points at the missing /bin/sloplogd with restart = always:
     * PID 1 records the failed exec (status 127 << 8) and keeps retrying. */
    {
        int settled = 0;

        for (int i = 0; i < 30 && !settled; i++) {
            if (run("/bin/slopctl", "status", "logger", output, sizeof output) == 0 &&
                contains(output, "state=restarting") && contains(output, "exit=32512\n"))
                settled = 1;
            else
                sleep_ms(100);
        }
        check(settled, "without sloplogd: the missing logger is being retried");
    }
    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0 &&
              contains(output, "logger") && contains(output, "flood"),
          "without sloplogd: PID 1 still answers after the overflow and failed execs");
    check(run("/bin/slopbox", "echo", "fallback", output, sizeof output) == 0 &&
              contains(output, "fallback\n"),
          "without sloplogd: slopbox still runs");
}

static void write_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

    if (fd < 0) {
        (void)printf("slopinit-selftest: cannot create %s: errno %d\n", path,
                     errno);
        return;
    }
    if (write(fd, text, strlen(text)) != (ssize_t)strlen(text))
        (void)printf("slopinit-selftest: cannot write %s\n", path);
    (void)close(fd);
}

static int read_text_file(const char *path, char *buffer, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    size_t used = 0;

    if (fd < 0)
        return -1;
    for (;;) {
        ssize_t n;

        if (used + 1 >= cap) {
            (void)close(fd);
            return -1;
        }
        n = read(fd, buffer + used, cap - used - 1);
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
    buffer[used] = '\0';
    return 0;
}

static int proc_status_contains(pid_t pid, const char *needle)
{
    char path[64];
    char buffer[4096];
    ssize_t n;
    int fd;

    if (snprintf(path, sizeof path, "/proc/%d/status", (int)pid) >=
        (int)sizeof path)
        return 0;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    n = read(fd, buffer, sizeof buffer - 1);
    (void)close(fd);
    if (n <= 0)
        return 0;
    buffer[n] = '\0';
    return contains(buffer, needle);
}

static int proc_environ_has(pid_t pid, const char *entry)
{
    char path[64];
    char buffer[4096];
    size_t entry_len = strlen(entry);
    size_t start = 0;
    size_t i;
    ssize_t n;
    int fd;

    if (snprintf(path, sizeof path, "/proc/%d/environ", (int)pid) >=
        (int)sizeof path)
        return 0;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    n = read(fd, buffer, sizeof buffer);
    (void)close(fd);
    if (n <= 0)
        return 0;
    for (i = 0; i < (size_t)n; i++) {
        if (buffer[i] == '\0') {
            if (i - start == entry_len &&
                memcmp(buffer + start, entry, entry_len) == 0)
                return 1;
            start = i + 1;
        }
    }
    return (size_t)n - start == entry_len &&
           memcmp(buffer + start, entry, entry_len) == 0;
}

static int status_field_int(const char *text, const char *key)
{
    const char *p = strstr(text, key);
    int value = 0;

    if (p == NULL)
        return -1;
    p += strlen(key);
    if (*p < '0' || *p > '9')
        return -1;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        p++;
    }
    return value;
}

static void test_notify(void)
{
    char output[4096];
    struct stat st;
    int fds[2];
    pid_t starter;
    pid_t spoof;
    int status;
    unsigned long long started;
    unsigned long long elapsed;

    check(run("/bin/slopctl", "status", "notify-ok", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "a notify unit that sends READY=1 is running after boot");
    check(run("/bin/slopctl", "status", "notify-timeout", output,
              sizeof output) == 0 &&
              contains(output, "state=failed"),
          "a notify unit that misses ready_timeout is failed");
    check(run("/bin/sloplog", "-u", "slopinit", output, sizeof output) == 0 &&
              contains(output, "notify-timeout: readiness timed out"),
          "PID 1 reports the readiness timeout");
    check(run("/bin/sloplog", "-u", "notify-ok", output, sizeof output) == 0 &&
              contains(output, "notify-ok: ready sent"),
          "the notify unit ran after reporting readiness");

    if (pipe2(fds, O_CLOEXEC) != 0) {
        check(0, "notify readiness isolation test starts");
        return;
    }
    started = now_ms();
    starter = fork();
    if (starter == 0) {
        (void)dup2(fds[1], 1);
        (void)dup2(fds[1], 2);
        (void)close(fds[0]);
        if (fds[1] > 2)
            (void)close(fds[1]);
        {
            char *argv[] = { (char *)"/bin/slopctl", (char *)"start",
                             (char *)"notify-slow", NULL };
            execve(argv[0], argv, environ);
        }
        _exit(127);
    }
    (void)close(fds[1]);
    if (starter < 0) {
        (void)close(fds[0]);
        check(0, "the notify start helper runs");
        return;
    }
    sleep_ms(400);
    check(stat("/run/slop/notify/notify-slow.sock", &st) == 0 &&
              S_ISSOCK(st.st_mode) && (st.st_mode & 0777) == 0600 &&
              st.st_uid == getuid() && st.st_gid == getgid(),
          "the readiness socket is a 0600 socket owned by the unit's uid/gid");
    {
        char *argv[] = { (char *)"/bin/slopinit-test-service",
                         (char *)"notify-spoof",
                         (char *)"/run/slop/notify/notify-slow.sock", NULL };
        char spoof_output[512];

        check(run_capture(argv[0], argv, spoof_output, sizeof spoof_output) == 0 &&
                  contains(spoof_output, "notify-spoof: connected"),
              "a process outside the unit can reach the socket path");
    }
    {
        int logged = 0;
        int attempt;
        char *const log_argv[] = {"/bin/sloplog", "-u", "slopinit",
                                  "-n", "20", NULL};

        /* Journal forwarding is asynchronous. Limit the query to recent
         * records so earlier startup logs cannot fill the capture buffer. */
        for (attempt = 0; attempt < 20 && !logged; attempt++) {
            if (run_capture(log_argv[0], log_argv, output, sizeof output) == 0 &&
                contains(output, "notify-slow: rejected readiness from pid") &&
                contains(output, "outside the unit"))
                logged = 1;
            else
                sleep_ms(100);
        }
        check(logged, "PID 1 records the foreign readiness peer rejection");
    }
    do {
        spoof = waitpid(starter, &status, 0);
    } while (spoof < 0 && errno == EINTR);
    elapsed = now_ms() - started;
    {
        size_t used = 0;
        ssize_t n;

        while (used + 1 < sizeof output &&
               (n = read(fds[0], output + used, sizeof output - 1 - used)) > 0)
            used += (size_t)n;
        output[used] = '\0';
    }
    (void)close(fds[0]);
    check(spoof == starter && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "the notify start request completes");
    check(elapsed >= 1500,
          "a readiness message from another unit's session is rejected");
    check(run("/bin/slopctl", "status", "notify-slow", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the notify unit becomes ready only after its own READY=1");
    check(run("/bin/slopctl", "stop", "notify-slow", output,
              sizeof output) == 0,
          "the slow notify unit stops");
    errno = 0;
    check(stat("/run/slop/notify/notify-slow.sock", &st) != 0 && errno == ENOENT,
          "the readiness socket is removed when the unit stops");
}

static void test_required_failure(void)
{
    char output[4096];
    int settled = 0;
    int logged = 0;
    int i;

    for (i = 0; i < 30 && !settled; i++) {
        char base[1024];
        char dependent[1024];

        if (run("/bin/slopctl", "status", "req-base", base, sizeof base) == 0 &&
            run("/bin/slopctl", "status", "req-dependent", dependent,
                sizeof dependent) == 0 &&
            contains(base, "state=failed") &&
            contains(base, "exit=256\n") &&
            contains(dependent, "state=failed") &&
            contains(dependent, "pid=0\n"))
            settled = 1;
        else
            sleep_ms(250);
    }
    check(settled,
          "a failed required unit stops and fails its dependent after starting");
    for (i = 0, logged = 0; i < 20 && !logged; i++) {
        errno = 0;
        static char *const log_argv[] = {"/bin/sloplog", "-u", "slopinit",
                                         "-n", "20", NULL};

        if (run_capture("/bin/sloplog", log_argv, output, sizeof output) == 0 &&
            contains(output, "required unit 'req-base' is down, stopping"))
            logged = 1;
        else
            sleep_ms(100);
    }
    check(logged,
          "PID 1 logs the required-unit failure cascade");
    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0 &&
              contains(output, "selftest"),
          "PID 1 survives the required-unit failure");
}

static void test_reload(void)
{
    char output[8192];
    int first_pid;

    (void)unlink("/etc/slop/services/enabled/reload-a.conf");
    (void)unlink("/etc/slop/services/available/reload-a.conf");
    (void)unlink("/etc/slop/services/available/reload-b.conf");
    write_text("/etc/slop/services/available/reload-a.conf",
               "description = Reload test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n");
    check(symlink("../available/reload-a.conf",
                  "/etc/slop/services/enabled/reload-a.conf") == 0,
          "the reload test writes its enabled link");
    write_text("/etc/slop/services/available/reload-b.conf",
               "description = Disabled reload test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n");

    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-a\tstarted"),
          "RELOAD starts a newly enabled unit and lists the action");
    check(run("/bin/slopctl", "status", "reload-a", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "the reloaded unit is running");
    first_pid = status_field_int(output, "pid=");
    check(first_pid > 0, "the reloaded unit has a pid");

    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-a\tunchanged"),
          "RELOAD leaves an unchanged unit alone");
    check(run("/bin/slopctl", "status", "reload-a", output, sizeof output) == 0 &&
              status_field_int(output, "pid=") == first_pid,
          "an unchanged unit keeps its pid");

    write_text("/etc/slop/services/available/reload-a.conf",
               "description = Reload test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "arg = extra\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n");
    check(run("/bin/slopctl", "reload", "reload-a", output, sizeof output) == 0 &&
              contains(output, "reload-a\trestarted"),
          "RELOAD NAME restarts a running unit whose definition changed");
    check(run("/bin/slopctl", "status", "reload-a", output, sizeof output) == 0 &&
              contains(output, "state=running") &&
              status_field_int(output, "pid=") != first_pid,
          "the restarted unit has a new pid");

    check(run("/bin/slopctl", "reload", "reload-b", output, sizeof output) != 0 &&
              contains(output, "disabled"),
          "RELOAD NAME rejects a disabled unit");
    check(run("/bin/slopctl", "reload", "no-such-unit", output,
              sizeof output) != 0 &&
              contains(output, "unknown service"),
          "RELOAD NAME rejects an unknown unit");

    check(unlink("/etc/slop/services/enabled/reload-a.conf") == 0,
          "the reload test removes the enabled link");
    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-a\tstopped"),
          "RELOAD stops a newly disabled unit and lists the action");
    check(run("/bin/slopctl", "status", "reload-a", output, sizeof output) == 0 &&
              contains(output, "state=stopped"),
          "the disabled unit is stopped");

    write_text("/etc/slop/services/available/reload-c.conf",
               "description = Removed reload test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n");
    check(symlink("../available/reload-c.conf",
                  "/etc/slop/services/enabled/reload-c.conf") == 0,
          "the reload test writes the removed unit's link");
    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-c\tstarted"),
          "RELOAD starts the unit that will be removed");
    check(unlink("/etc/slop/services/enabled/reload-c.conf") == 0 &&
              unlink("/etc/slop/services/available/reload-c.conf") == 0,
          "the reload test removes the unit's files");
    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-c\tstopped"),
          "RELOAD stops a removed running unit and lists the action");
    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0 &&
              !contains(output, "reload-c\t"),
          "a removed unit disappears from the service list");
    (void)unlink("/etc/slop/services/available/reload-a.conf");
    (void)unlink("/etc/slop/services/available/reload-b.conf");
}

/* A simple service is running from fork; wait for its post-exec environment. */
static int identity_ready(int pid, const char *uid, const char *home)
{
    for (int i = 0; pid > 0 && i < 100; i++) {
        if (proc_status_contains(pid, uid) && proc_environ_has(pid, home))
            return 1;
        sleep_ms(20);
    }
    return 0;
}

static void test_reload_identity(void)
{
    static char passwd_original[4096];
    static char passwd_changed[4096];
    static char group_original[32768];
    static char group_changed[32768];
    char output[8192];
    int first_pid;
    int second_pid;
    int third_pid;

    check(read_text_file("/etc/passwd", passwd_original,
                         sizeof passwd_original) == 0 &&
              read_text_file("/etc/group", group_original,
                             sizeof group_original) == 0,
          "the identity reload test reads the account databases");
    (void)snprintf(passwd_changed, sizeof passwd_changed,
                   "%s"
                   "reloaduser:x:1010:1010:Reload First:/home/reload-first:"
                   "/bin/slopsh\n"
                   "reloadnext:x:1011:1011:Reload Next:/home/reload-next:"
                   "/bin/slopsh\n",
                   passwd_original);
    write_text("/etc/passwd", passwd_changed);
    (void)snprintf(group_changed, sizeof group_changed,
                   "%s"
                   "extraid:x:1023:reloaduser\n"
                   "extraid2:x:1024:reloaduser\n"
                   "reloadgrp:x:1020:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);

    (void)unlink("/etc/slop/services/enabled/reload-id.conf");
    (void)unlink("/etc/slop/services/available/reload-id.conf");
    write_text("/etc/slop/services/available/reload-id.conf",
               "description = Reload identity test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n"
               "user = reloaduser\n"
               "group = reloadgrp\n");
    check(symlink("../available/reload-id.conf",
                  "/etc/slop/services/enabled/reload-id.conf") == 0,
          "the identity reload test writes its enabled link");
    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-id\tstarted"),
          "RELOAD starts the identity reload test unit");
    check(run("/bin/slopctl", "status", "reload-id", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the identity reload unit is running");
    first_pid = status_field_int(output, "pid=");
    check(identity_ready(first_pid, "Uid:\t1010\t", "HOME=/home/reload-first") &&
              proc_status_contains(first_pid, "Gid:\t1020\t"),
          "the identity reload unit initially has the resolved uid and gid");
    check(proc_environ_has(first_pid, "HOME=/home/reload-first") &&
              proc_environ_has(first_pid, "SHELL=/bin/slopsh"),
          "the identity reload unit initially has the resolved home and shell");
    check(proc_status_contains(first_pid, "Groups:\t1020 1023 1024 "),
          "the first service has both supplementary groups in gid order");
    (void)snprintf(group_changed, sizeof group_changed,
                   "%s"
                   "extraid2:x:1024:reloaduser\n"
                   "extraid:x:1023:reloaduser\n"
                   "reloadgrp:x:1020:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);
    check(run("/bin/slopctl", "reload", "reload-id", output, sizeof output) == 0 &&
              contains(output, "reload-id\tunchanged"),
          "reordering only supplementary group lines leaves the unit unchanged");
    check(run("/bin/slopctl", "status", "reload-id", output, sizeof output) == 0 &&
              status_field_int(output, "pid=") == first_pid,
          "reordering /etc/group keeps the running pid");
    check(identity_ready(first_pid, "Uid:\t1010\t", "HOME=/home/reload-first") &&
              proc_status_contains(first_pid, "Groups:\t1020 1023 1024 "),
          "the kept process keeps both supplementary groups after reordering");
    (void)snprintf(group_changed, sizeof group_changed,
                   "%sextraid:x:1023:\n"
                   "extraid2:x:1024:reloaduser\n"
                   "reloadgrp:x:1020:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);
    check(run("/bin/slopctl", "reload", "reload-id", output, sizeof output) == 0 &&
              contains(output, "reload-id\trestarted"),
          "removing only a supplementary membership restarts the unit");
    check(run("/bin/slopctl", "status", "reload-id", output, sizeof output) == 0,
          "identity status after membership removal");
    int replacement = status_field_int(output, "pid=");
    check(replacement != first_pid &&
              identity_ready(replacement, "Uid:\t1010\t", "HOME=/home/reload-first") &&
              proc_status_contains(replacement, "Groups:\t1020 1024 \n"),
          "the replacement no longer has the revoked group");
    first_pid = replacement;

    /* A unit without an explicit group= key has the same resolved gid through the
     * passwd entry, so a damaged /etc/group line hits only its supplementary list. */
    (void)unlink("/etc/slop/services/enabled/reload-nogroup.conf");
    (void)unlink("/etc/slop/services/available/reload-nogroup.conf");
    write_text("/etc/slop/services/available/reload-nogroup.conf",
               "description = Reload identity no-group test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n"
               "user = reloaduser\n");
    check(symlink("../available/reload-nogroup.conf",
                  "/etc/slop/services/enabled/reload-nogroup.conf") == 0,
          "the no-group identity unit writes its enabled link");
    check(run("/bin/slopctl", "reload", "reload-nogroup", output,
              sizeof output) == 0 &&
              contains(output, "reload-nogroup\tstarted"),
          "RELOAD starts the no-group identity unit");
    check(run("/bin/slopctl", "status", "reload-nogroup", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the no-group identity unit is running");
    int nogroup_pid = status_field_int(output, "pid=");
    check(identity_ready(nogroup_pid, "Uid:\t1010\t", "HOME=/home/reload-first") &&
              proc_status_contains(nogroup_pid, "Gid:\t1010\t") &&
              proc_status_contains(nogroup_pid, "Groups:\t1010 1024 \n"),
          "the no-group identity unit has the passwd gid and supplementary group");

    (void)snprintf(group_changed, sizeof group_changed,
                   "%s"
                   "brokengroup:x:not-a-gid:\n"
                   "extraid:x:1023:\n"
                   "extraid2:x:1024:reloaduser\n"
                   "reloadgrp:x:1020:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);
    check(run("/bin/slopctl", "reload", "reload-nogroup", output,
              sizeof output) == 0 &&
              contains(output, "reload-nogroup\tunchanged"),
          "a malformed unrelated group line leaves the running unit unchanged");
    check(run("/bin/slopctl", "status", "reload-nogroup", output,
              sizeof output) == 0 &&
              contains(output, "state=running") &&
              status_field_int(output, "pid=") == nogroup_pid,
          "the unit keeps its pid after a failed group lookup on reload");
    check(identity_ready(nogroup_pid, "Uid:\t1010\t",
                         "HOME=/home/reload-first") &&
              proc_status_contains(nogroup_pid, "Groups:\t1010 1024 \n"),
          "the kept process keeps its group list after the failed lookup");
    {
        int logged = 0;
        int attempt;

        for (attempt = 0; attempt < 20 && !logged; attempt++) {
            static char *const log_argv[] = { (char *)"/bin/sloplog",
                                              (char *)"-u", (char *)"slopinit",
                                              (char *)"-n", (char *)"50", NULL };

            if (run_capture(log_argv[0], log_argv, output,
                            sizeof output) == 0 &&
                contains(output, "group list lookup failed: /etc/group:") &&
                contains(output, "keeping the running group list"))
                logged = 1;
            else
                sleep_ms(100);
        }
        check(logged, "PID 1 logs the failed group lookup reason on reload");
    }
    /* Restore the pre-malformed membership file and prove the table kept the valid
     * snapshot: restart must not fail with the error of the earlier reload. */
    (void)snprintf(group_changed, sizeof group_changed,
                   "%sextraid:x:1023:\n"
                   "extraid2:x:1024:reloaduser\n"
                   "reloadgrp:x:1020:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);
    check(run("/bin/slopctl", "restart", "reload-nogroup", output,
              sizeof output) == 0,
          "restart succeeds after the repaired group file");
    check(run("/bin/slopctl", "status", "reload-nogroup", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the restarted no-group unit runs with the kept snapshot");
    {
        int restarted = status_field_int(output, "pid=");

        check(restarted > 0 && restarted != nogroup_pid &&
                  identity_ready(restarted, "Uid:\t1010\t",
                                 "HOME=/home/reload-first") &&
                  proc_status_contains(restarted, "Groups:\t1010 1024 \n"),
              "the restarted unit still has the valid group snapshot");
    }
    check(run("/bin/slopctl", "stop", "reload-nogroup", output,
              sizeof output) == 0,
          "the temporary no-group unit stops");
    (void)unlink("/etc/slop/services/enabled/reload-nogroup.conf");
    (void)unlink("/etc/slop/services/available/reload-nogroup.conf");

    (void)snprintf(passwd_changed, sizeof passwd_changed,
                   "%s"
                   "reloaduser:x:1012:1012:Reload Second:/home/reload-second:"
                   "/bin/reload-shell\n"
                   "reloadnext:x:1011:1011:Reload Next:/home/reload-next:"
                   "/bin/slopsh\n",
                   passwd_original);
    write_text("/etc/passwd", passwd_changed);
    (void)snprintf(group_changed, sizeof group_changed,
                   "%s"
                   "reloadgrp:x:1022:\n"
                   "reloadgrpnext:x:1021:\n",
                   group_original);
    write_text("/etc/group", group_changed);
    check(run("/bin/slopctl", "reload", "reload-id", output,
              sizeof output) == 0 &&
              contains(output, "reload-id\trestarted"),
          "RELOAD restarts a unit whose resolved uid, gid, home and shell changed");
    check(run("/bin/slopctl", "status", "reload-id", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the identity reload unit is running after its account changed");
    second_pid = status_field_int(output, "pid=");
    check(second_pid > 0 && second_pid != first_pid,
          "the reloaded identity unit has a new pid");
    check(identity_ready(second_pid, "Uid:\t1012\t", "HOME=/home/reload-second") &&
              proc_status_contains(second_pid, "Gid:\t1022\t"),
          "the reloaded unit has the new resolved uid and gid");
    check(proc_environ_has(second_pid, "HOME=/home/reload-second") &&
              proc_environ_has(second_pid, "SHELL=/bin/reload-shell"),
          "the reloaded unit has the new resolved home and shell");

    write_text("/etc/slop/services/available/reload-id.conf",
               "description = Reload identity test service\n"
               "exec = /bin/slopinit-test-service\n"
               "arg = sleeper\n"
               "type = simple\n"
               "restart = no\n"
               "stop_timeout = 1\n"
               "console = no\n"
               "user = reloadnext\n"
               "group = reloadgrpnext\n");
    check(run("/bin/slopctl", "reload", "reload-id", output,
              sizeof output) == 0 &&
              contains(output, "reload-id\trestarted"),
          "RELOAD restarts a unit whose user and group names changed");
    check(run("/bin/slopctl", "status", "reload-id", output,
              sizeof output) == 0 &&
              contains(output, "state=running"),
          "the renamed identity unit is running");
    third_pid = status_field_int(output, "pid=");
    check(third_pid > 0 && third_pid != second_pid,
          "the renamed identity unit has a new pid");
    check(identity_ready(third_pid, "Uid:\t1011\t", "HOME=/home/reload-next") &&
              proc_status_contains(third_pid, "Gid:\t1021\t") &&
              proc_environ_has(third_pid, "HOME=/home/reload-next"),
          "the renamed unit has the new user and group identity");

    check(unlink("/etc/slop/services/enabled/reload-id.conf") == 0,
          "the identity reload test removes the enabled link");
    check(run("/bin/slopctl", "reload", NULL, output, sizeof output) == 0 &&
              contains(output, "reload-id\tstopped"),
          "RELOAD stops the removed identity reload unit");
    (void)unlink("/etc/slop/services/available/reload-id.conf");
    write_text("/etc/passwd", passwd_original);
    write_text("/etc/group", group_original);
}

static void test_enable_now(void)
{
    char output[4096];
    {
        char *argv[] = { (char *)"/bin/slopctl", (char *)"enable",
                         (char *)"--now", (char *)"now-unit", NULL };

        check(run_capture(argv[0], argv, output, sizeof output) == 0,
              "slopctl enable --now succeeds");
    }
    check(run("/bin/slopctl", "status", "now-unit", output, sizeof output) == 0 &&
              contains(output, "enabled=yes") && contains(output, "state=running"),
          "enable --now enables and starts the unit");
    check(run("/bin/slopctl", "disable", "now-unit", output, sizeof output) == 0,
          "slopctl disable succeeds after enable --now");
    check(run("/bin/slopctl", "stop", "now-unit", output, sizeof output) == 0,
          "the enable --now unit can be stopped");
    {
        char *argv[] = { (char *)"/bin/slopctl", (char *)"enable",
                         (char *)"now-unit", (char *)"--now", NULL };

        check(run_capture(argv[0], argv, output, sizeof output) == 0,
              "slopctl accepts --now after the name");
    }
    check(run("/bin/slopctl", "disable", "now-unit", output, sizeof output) == 0,
          "the second enable --now unit disables");
    check(run("/bin/slopctl", "stop", "now-unit", output, sizeof output) == 0,
          "the second enable --now unit stops");
    {
        char *argv[] = { (char *)"/bin/slopctl", (char *)"enable",
                         (char *)"--now", (char *)"no-such-unit", NULL };

        check(run_capture(argv[0], argv, output, sizeof output) != 0 &&
                  contains(output, "unknown service"),
              "enable --now rejects an unknown unit");
    }
}

static int read_line_fd(int fd, char *buffer, size_t cap)
{
    size_t used = 0;

    while (used + 1 < cap) {
        char c;
        ssize_t n = read(fd, &c, 1);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        if (c == '\n')
            break;
        buffer[used++] = c;
    }
    buffer[used] = '\0';
    return (int)used;
}

static int control_socket(struct sockaddr_un *addr)
{
    memset(addr, 0, sizeof *addr);
    addr->sun_family = AF_UNIX;
    (void)strcpy(addr->sun_path, "/run/slop/control.sock");
    return socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
}

/* Send exactly these bytes to PID 1, without slopctl, and read the whole answer. */
static int control_request(const char *request, char *answer, size_t cap)
{
    struct sockaddr_un addr;
    size_t length = strlen(request);
    size_t used = 0;
    int fd = control_socket(&addr);

    answer[0] = '\0';
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        send(fd, request, length, MSG_NOSIGNAL) != (ssize_t)length) {
        (void)close(fd);
        return -1;
    }
    while (used + 1 < cap) {
        ssize_t n = read(fd, answer + used, cap - used - 1);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        used += (size_t)n;
    }
    answer[used] = '\0';
    (void)close(fd);
    return 0;
}

/* Every request of control-messages.h still has its effect (D-266). */
static void test_kept_requests(void)
{
    char what[128];
    char answer[8192];
    char status[1024];
    int pid = 0;

    for (size_t i = 0; i < sizeof kept_requests / sizeof kept_requests[0]; i++) {
        const struct kept_request *kept = &kept_requests[i];
        int sent = control_request(kept->request, answer, sizeof answer);
        size_t length = strlen(answer);
        size_t end = strlen(kept->ends);
        int now;

        (void)snprintf(what, sizeof what, "slopinit answers the kept request %.*s",
                       (int)strlen(kept->request) - 1, kept->request);
        check(sent == 0 && strncmp(answer, kept->begins, strlen(kept->begins)) == 0 &&
                  contains(answer, kept->contains) && length >= end &&
                  strcmp(answer + length - end, kept->ends) == 0,
              what);
        sent = control_request("STATUS now-unit\n", status, sizeof status);
        now = status_field_int(status, "\npid=");
        (void)snprintf(what, sizeof what, "the kept request %.*s has its effect",
                       (int)strlen(kept->request) - 1, kept->request);
        check(sent == 0 && contains(status, kept->then) &&
                  (!kept->other_pid || (now > 0 && now != pid)),
              what);
        pid = now;
    }
}

/* slopctl still understands every answer of control-messages.h (D-266). PID 1's socket gets
 * another name for this time, and one of the test takes its place. */
static void test_kept_answers(void)
{
    static const char path[] = "/run/slop/control.sock";
    static const char aside[] = "/run/slop/control.aside";
    char what[128];
    char output[1024];
    struct sockaddr_un addr;
    int server = control_socket(&addr);
    int ready;

    ready = server >= 0 && rename(path, aside) == 0;
    check(ready, "PID 1's control socket is moved aside");
    if (!ready)
        return;
    ready = bind(server, (struct sockaddr *)&addr, sizeof addr) == 0 && listen(server, 1) == 0;
    check(ready, "the test listens in place of PID 1");
    for (size_t i = 0; ready && i < sizeof kept_answers / sizeof kept_answers[0]; i++) {
        const struct kept_answer *kept = &kept_answers[i];
        char *argv[6] = { (char *)"/bin/slopctl" };
        struct pollfd descriptor = { server, POLLIN, 0 };
        size_t used = 0;
        size_t length = strlen(kept->answer);
        int client = -1;
        int answered = 0;
        int status = 0;
        int fd = -1;
        pid_t pid = -1;

        for (int j = 0; j < 4 && kept->arguments[j] != NULL; j++)
            argv[j + 1] = (char *)kept->arguments[j];
        if (start_capture(argv[0], argv, &fd, &pid) != 0) {
            check(0, "slopctl starts for a kept answer");
            break;
        }
        if (poll(&descriptor, 1, 5000) == 1)
            client = accept(server, NULL, NULL);
        if (client >= 0) {
            answered = read_line_fd(client, output, sizeof output) > 0 &&
                       send(client, kept->answer, length, MSG_NOSIGNAL) == (ssize_t)length;
            /* No boot ends with slopctl reboot: this and the kept REBOOT stand for it. */
            if (strcmp(kept->arguments[0], "reboot") == 0)
                check(strcmp(output, "REBOOT") == 0, "slopctl reboot sends REBOOT");
            (void)close(client);
        } else {
            (void)kill(pid, SIGKILL);
        }
        while (used + 1 < sizeof output) {
            ssize_t n = read(fd, output + used, sizeof output - used - 1);

            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            used += (size_t)n;
        }
        output[used] = '\0';
        (void)close(fd);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
        (void)snprintf(what, sizeof what, "slopctl %s understands kept answer %d",
                       kept->arguments[0], (int)i + 1);
        check(answered && WIFEXITED(status) && WEXITSTATUS(status) == kept->status &&
                  strcmp(output, kept->output) == 0,
              what);
    }
    (void)close(server);
    (void)unlink(path);
    check(rename(aside, path) == 0 &&
              run("/bin/slopctl", "status", "now-unit", output, sizeof output) == 0,
          "PID 1's control socket is back");
}

static void test_service_lifecycle(void)
{
    char output[2048];

    check(run("/bin/slopctl", "stop", "sleeper", output, sizeof output) == 0,
          "slopctl stop sleeper succeeds");
    check(run("/bin/slopctl", "status", "sleeper", output, sizeof output) == 0 &&
              contains(output, "state=stopped"),
          "sleeper is stopped");
    check(run("/bin/slopctl", "start", "sleeper", output, sizeof output) == 0,
          "slopctl start sleeper succeeds");
    check(run("/bin/slopctl", "status", "sleeper", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "sleeper is running again");
    check(run("/bin/slopctl", "restart", "sleeper", output, sizeof output) == 0,
          "slopctl restart sleeper succeeds");
    check(run("/bin/slopctl", "status", "sleeper", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "sleeper is running after restart");

    check(run("/bin/slopctl", "stop", "dep-a", output, sizeof output) == 0,
          "stopping a required unit cancels a restarting dependent");
    check(run("/bin/slopctl", "status", "dep-b", output, sizeof output) == 0 &&
              contains(output, "state=stopped"),
          "the restarting dependent is stopped instead of restarted");

    check(run("/bin/slopctl", "stop", "stubborn", output, sizeof output) == 0,
          "a service that ignores SIGTERM is stopped");
    check(run("/bin/slopctl", "status", "stubborn", output, sizeof output) == 0 &&
              contains(output, "state=stopped"),
          "the stubborn service is stopped");

    check(run("/bin/slopctl", "enable", "spare", output, sizeof output) == 0,
          "slopctl enable creates the symlink");
    check(run("/bin/slopctl", "status", "spare", output, sizeof output) == 0 &&
              contains(output, "enabled=yes"),
          "spare is enabled");
    check(run("/bin/slopctl", "disable", "spare", output, sizeof output) == 0,
          "slopctl disable removes the symlink");
    check(run("/bin/slopctl", "status", "spare", output, sizeof output) == 0 &&
              contains(output, "enabled=no"),
          "spare is disabled");
}

static int devlog_send(const char *ident, const char *text)
{
    struct sockaddr_un addr;
    char datagram[512];
    socklen_t len;
    int fd;
    int n;

    n = snprintf(datagram, sizeof datagram, "%s\n%s", ident, text);
    if (n <= 0 || (size_t)n >= sizeof datagram)
        return -1;
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    (void)strcpy(addr.sun_path, "/dev/log");
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                      strlen(addr.sun_path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0 ||
        send(fd, datagram, (size_t)n, MSG_NOSIGNAL) != n) {
        (void)close(fd);
        return -1;
    }
    (void)close(fd);
    return 0;
}

static int status_pid(const char *output)
{
    const char *p = strstr(output, "pid=");
    int value = 0;

    if (p == NULL)
        return -1;
    p += 4;
    if (*p < '0' || *p > '9')
        return -1;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        p++;
    }
    return value;
}

/* Ask the query socket directly whether the last record of SERVICE carries UID/GID;
 * sloplog's text output does not print the identity of managed records. */
static int query_has_identity(const char *service, unsigned int uid,
                              unsigned int gid)
{
    struct sockaddr_un addr;
    char request[128];
    char line[512];
    char uid_text[16];
    char gid_text[16];
    socklen_t len;
    int fd;
    int found = 0;
    int n;

    (void)snprintf(uid_text, sizeof uid_text, "%u", uid);
    (void)snprintf(gid_text, sizeof gid_text, "%u", gid);
    n = snprintf(request, sizeof request, "QUERY service=%s tail=1\n", service);
    if (n <= 0 || (size_t)n >= sizeof request)
        return 0;
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return 0;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    (void)strcpy(addr.sun_path, "/run/slop/logq.sock");
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                      strlen(addr.sun_path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0 ||
        send(fd, request, (size_t)n, MSG_NOSIGNAL) != n) {
        (void)close(fd);
        return 0;
    }
    for (;;) {
        if (read_line_fd(fd, line, sizeof line) < 0)
            break;
        if (strncmp(line, "END ", 4) == 0)
            break;
        if (strncmp(line, "ENTRY ", 6) == 0) {
            char *save = NULL;
            char *tokens[11];
            int count = 0;
            char *token = strtok_r(line, " ", &save);

            while (token != NULL) {
                if (count < 11)
                    tokens[count] = token;
                count++;
                token = strtok_r(NULL, " ", &save);
            }
            if (count == 11 && strcmp(tokens[4], uid_text) == 0 &&
                strcmp(tokens[5], gid_text) == 0 &&
                strcmp(tokens[7], service) == 0)
                found = 1;
        }
    }
    (void)close(fd);
    return found;
}

static void test_persistent_journal(void)
{
    char output[16384];
    char outage_output[16384];
    struct stat st;
    int attempts;
    int survived = 0;
    int flushed = 0;
    int note = 0;
    int logger_pid;
    int restarted_pid;

    check(stat("/dev/log", &st) == 0 && S_ISSOCK(st.st_mode),
          "/dev/log is a Unix socket");
    check((st.st_mode & 0777) == 0666, "/dev/log is mode 0666");
    check(st.st_uid == 0 && st.st_gid == 0, "/dev/log is owned root:root");
    check(stat("/var/log/slop/journal.log", &st) == 0 && S_ISREG(st.st_mode) &&
              (st.st_mode & 0777) == 0600,
          "the journal file is a mode 0600 regular file");

    check(devlog_send("selftest-devlog", "devlog record before restart\n") == 0,
          "/dev/log accepts a datagram");
    sleep_ms(200);
    check(run("/bin/sloplog", "-i", "selftest-devlog", output,
              sizeof output) == 0 &&
              contains(output, "devlog record before restart") &&
              contains(output, "uid=0 gid=0"),
          "/dev/log records the kernel uid/gid and the ident");
    check(run("/bin/sloplog", "-u", "selftest-devlog", output,
              sizeof output) == 0 &&
              !contains(output, "devlog record before restart"),
          "a /dev/log ident is not a managed service filter");
    check(stat("/var/log/slop/untrusted/journal.log", &st) == 0 &&
              S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0600,
          "separate untrusted ring has private mode");
    {
        int pressure_ok = 1;
        int index;

        for (index = 0; index < 30; index++) {
            char text[64];

            (void)snprintf(text, sizeof text, "separate ring pressure %d\n", index);
            if (devlog_send("selftest-pressure", text) != 0)
                pressure_ok = 0;
        }
        check(pressure_ok, "/dev/log accepts isolated-ring traffic");
    }
    sleep_ms(200);
    check(run("/bin/sloplog", "-u", "hello", output, sizeof output) == 0 &&
              contains(output, "hello: service output"),
          "untrusted traffic preserves managed service records");

    check(run("/bin/slopctl", "status", "logger", output, sizeof output) == 0,
          "slopctl reports the journal daemon");
    logger_pid = status_pid(output);
    check(logger_pid > 1 && kill(logger_pid, SIGTERM) == 0,
          "the journal daemon can be terminated");
    /* Once PID 1 has reaped the daemon it waits two seconds (the logger unit's
     * restart_delay) before restarting it. Starting the outage unit now
     * (synchronously, so PID 1 stays inside the control handler and its restart
     * timer cannot run) queues a service record and exceeds the unit's 16 KiB
     * share of the 64 KiB forwarding queue while the daemon is down (#163). */
    {
        int gone = 0;

        for (attempts = 0; attempts < 500 && !gone; attempts++) {
            if (kill(logger_pid, 0) != 0 && errno == ESRCH)
                gone = 1;
            else
                sleep_ms(10);
        }
        check(gone, "PID 1 reaps the terminated journal daemon");
    }
    check(run("/bin/slopctl", "start", "outage", output, sizeof output) == 0,
          "the outage service runs while sloplogd is down");
    check(run("/bin/slopctl", "status", "outage", output, sizeof output) == 0 &&
              contains(output, "state=exited") && contains(output, "exit=0\n"),
          "the outage service completes during the gap");
    {
        char *outage_argv[] = { (char *)"/bin/sloplog", (char *)"-u",
                                (char *)"outage", NULL };
        char *note_argv[] = { (char *)"/bin/sloplog", (char *)"-u",
                              (char *)"slopinit", (char *)"-n", (char *)"20",
                              NULL };

        for (attempts = 0; attempts < 200 &&
                           (!survived || !flushed || !note); attempts++) {
            if (!survived &&
                run("/bin/sloplog", "-i", "selftest-devlog", output,
                    sizeof output) == 0 &&
                contains(output, "devlog record before restart"))
                survived = 1;
            if (!flushed &&
                run_capture(outage_argv[0], outage_argv, outage_output,
                            sizeof outage_output) == 0 &&
                contains(outage_output, "outage: queued during sloplogd outage"))
                flushed = 1;
            if (!note &&
                run_capture(note_argv[0], note_argv, output,
                            sizeof output) == 0 &&
                contains(output, "bytes dropped by forwarder:") && contains(output, "outage="))
                note = 1;
            if (!survived || !flushed || !note)
                sleep_ms(50);
        }
    }
    check(survived, "a /dev/log record survives a sloplogd restart");
    check(flushed,
          "a record written while sloplogd was down reaches the restarted journal");
    check(note, "the dropped-bytes note reaches the restarted journal");
    check(run("/bin/slopctl", "status", "logger", output, sizeof output) == 0,
          "slopctl reports the restarted journal daemon");
    restarted_pid = status_pid(output);
    check(restarted_pid > 1 && restarted_pid != logger_pid,
          "sloplogd restarted with a new pid");
    check(run("/bin/sloplog", "-u", "hello", output, sizeof output) == 0 &&
              contains(output, "hello: service output"),
          "a managed record survives a sloplogd restart");
    check(stat("/var/log/slop/journal.log", &st) == 0 &&
              (st.st_mode & 0777) == 0600,
          "the journal file keeps mode 0600 after a restart");
}

static void test_journal(void)
{
    char output[16384];
    int attempts;

    sleep_ms(2500);
    check(run("/bin/sloplog", "-u", "hello", output, sizeof output) == 0,
          "sloplog queries hello");
    check(contains(output, "hello: service output"),
          "the journal contains the oneshot output");
    {
        int status = run("/bin/sloplog", "-u", "serviceuser", output,
                         sizeof output);

        check(status == 0 &&
                  contains(output, "user: uid=1000 euid=1000 gid=1002 "
                                    "egid=1002 groups=1001,1002"),
              "the service runs with the passwd uid and override/supplementary gids");
        check(status == 0 &&
                  contains(output, " HOME=/home/sloptest USER=sloptest "
                                    "LOGNAME=sloptest SHELL=/bin/slopsh"),
              "HOME, USER, LOGNAME and SHELL come from the passwd entry");
        check(status == 0 && contains(output, "rootfile=denied"),
              "the service cannot read a root-only file");
        check(status == 0 && contains(output, " run=create-denied"),
              "the unprivileged service cannot create files in /run");
        check(status == 0 && contains(output, "root=denied group=denied"),
              "the service cannot regain root or its old group");
        check(query_has_identity("serviceuser", 1000, 1002),
              "the serviceuser journal record carries uid=1000 gid=1002");
    }
    check(run("/bin/sloplog", "-u", "badpriv", output, sizeof output) == 0 &&
              contains(output, "initgroups failed: errno 7") &&
              !contains(output, "hello: service output"),
          "a failed initgroups aborts the child before exec");
    check(run("/bin/sloplog", "-u", "oneshot", output, sizeof output) == 0 &&
              contains(output, "oneshot: done"),
          "the journal contains the second oneshot output");
    {
        char *argv[6];

        argv[0] = (char *)"/bin/sloplog";
        argv[1] = (char *)"-u";
        argv[2] = (char *)"flood";
        argv[3] = (char *)"-n";
        argv[4] = (char *)"1";
        argv[5] = NULL;
        check(run_capture(argv[0], argv, output, sizeof output) == 0 &&
                  contains(output, "flood:"),
              "the large oneshot output was drained");
    }
    {
        char *argv[6];

        argv[0] = (char *)"/bin/sloplog";
        argv[1] = (char *)"-u";
        argv[2] = (char *)"chatter";
        argv[3] = (char *)"-n";
        argv[4] = (char *)"1";
        argv[5] = NULL;
        check(run_capture(argv[0], argv, output, sizeof output) == 0 &&
                  contains(output, "chatter: done"),
              "a busy service kept draining during the oneshot wait");
    }
    check(run("/bin/sloplog", "-u", "slopinit", output, sizeof output) == 0 &&
              contains(output, "reaped orphan"),
          "PID 1 reaped the orphan");
    check(run("/bin/slopctl", "status", "hang", output, sizeof output) == 0 &&
              contains(output, "state=failed"),
          "a oneshot that exceeds start_timeout is failed");
    check(run("/bin/slopctl", "start", "hang", output, sizeof output) != 0,
          "slopctl start reports a start_timeout failure");
    check(run("/bin/sloplog", "-u", "slopinit", output, sizeof output) == 0 &&
              contains(output, "start timed out"),
          "PID 1 reports the oneshot start timeout");
    {
        char *argv[6];

        argv[0] = (char *)"/bin/sloplog";
        argv[1] = (char *)"-u";
        argv[2] = (char *)"flaky";
        argv[3] = (char *)"-n";
        argv[4] = (char *)"20";
        argv[5] = NULL;
        check(run_capture(argv[0], argv, output, sizeof output) == 0,
              "sloplog queries the flaky service");
    }
    attempts = count_occurrences(output, "flaky: attempt");
    check(attempts >= 2, "the flaky service was restarted by PID 1");
    {
        char *follow_argv[] = { (char *)"/bin/sloplog", (char *)"-f",
                                (char *)"-u", (char *)"follow", NULL };
        char follow_output[4096];
        int follow_fd = -1;
        pid_t follow_pid = -1;

        if (start_capture(follow_argv[0], follow_argv, &follow_fd,
                          &follow_pid) == 0) {
            sleep_ms(500);
            check(run("/bin/slopctl", "start", "follow", output,
                      sizeof output) == 0,
                  "slopctl starts the follow test service");
            check(read_until(follow_fd, follow_output, sizeof follow_output,
                             "follow: ready", 5000),
                  "sloplog -f follows a new service record");
            (void)kill(follow_pid, SIGTERM);
            while (waitpid(follow_pid, NULL, 0) < 0 && errno == EINTR)
                ;
            (void)close(follow_fd);
            check(run("/bin/slopctl", "stop", "follow", output,
                      sizeof output) == 0,
                  "slopctl stops the follow test service");
        } else {
            check(0, "sloplog -f starts");
        }
    }
}

/*
 * SIGTERM mode: leave PID 1 inside a start wait (a notify unit that never reports
 * readiness, ready_timeout = 3600) before SIGTERM is sent. The run-test harness then
 * requires a poweroff within its timeout, so a shutdown that waited out the unit's
 * ready_timeout would fail the test.
 */
static void start_hanging_unit(void)
{
    struct stat st;
    pid_t starter;
    int waited;

    starter = fork();
    if (starter == 0) {
        char *argv[] = { (char *)"/bin/slopctl", (char *)"start",
                         (char *)"notify-hang", NULL };

        execve(argv[0], argv, environ);
        _exit(127);
    }
    check(starter > 0, "the notify-hang start helper runs");
    if (starter < 0)
        return;
    for (waited = 0; waited < 5000; waited += 100) {
        if (stat("/run/slop/notify/notify-hang.sock", &st) == 0)
            break;
        sleep_ms(100);
    }
    check(waited < 5000, "PID 1 is waiting for notify-hang to become ready");
}

static void read_mode(char *mode, size_t cap)
{
    int fd;
    ssize_t n;

    mode[0] = '\0';
    fd = open("/etc/slop/selftest-mode", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    n = read(fd, mode, cap - 1);
    (void)close(fd);
    if (n <= 0) {
        mode[0] = '\0';
        return;
    }
    mode[n] = '\0';
    while (n > 0 && (mode[n - 1] == '\n' || mode[n - 1] == '\r'))
        mode[--n] = '\0';
}

int main(void)
{
    char output[256];
    char mode[32];

    (void)printf("slopinit-selftest: start\n");
    read_mode(mode, sizeof mode);
    if (strcmp(mode, "nolog") == 0) {
        test_nolog();
    } else {
        test_mounts_and_environment();
        test_service_users();
        test_slopbox();
        test_slopbox_tools();
        test_notify();
        test_required_failure();
        test_reload();
        test_reload_identity();
        test_enable_now();
        test_kept_requests();
        test_kept_answers();
        test_service_lifecycle();
        test_journal();
        test_persistent_journal();
    }
    test_slopsh();
    if (strcmp(mode, "sigterm") == 0)
        start_hanging_unit();
    if (failures != 0) {
        (void)printf("slopinit-selftest: FAIL (%d checks)\n", failures);
    } else {
        (void)printf("slopinit-selftest: PASS\n");
    }
    if (strcmp(mode, "reboot") == 0) {
        (void)printf("slopinit-selftest: shutting down with the kept REBOOT\n");
        (void)control_request(KEPT_REBOOT, output, sizeof output);
    } else if (strcmp(mode, "sigterm") == 0) {
        (void)printf("slopinit-selftest: sending SIGTERM to PID 1 during a start wait\n");
        (void)kill(1, SIGTERM);
    } else if (strcmp(mode, "sigint") == 0) {
        (void)printf("slopinit-selftest: sending SIGINT to PID 1\n");
        (void)kill(1, SIGINT);
    } else if (strcmp(mode, "nolog") == 0) {
        (void)printf("slopinit-selftest: shutting down with the kept POWEROFF\n");
        (void)control_request(KEPT_POWEROFF, output, sizeof output);
    } else {
        (void)printf("slopinit-selftest: shutting down with slopctl poweroff\n");
        (void)run("/bin/slopctl", "poweroff", NULL, output, sizeof output);
    }
    for (;;)
        sleep_ms(1000);
}
