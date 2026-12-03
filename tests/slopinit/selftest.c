/*
 * End-to-end slopinit test, run as the "selftest" service in QEMU. It talks to the real
 * slopctl/sloplog binaries, checks the mounts, environment, service lifecycle, journal
 * and orphan reaping, then powers the VM off.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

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
    while (used + 1 < cap) {
        ssize_t n = read(fds[0], output + used, cap - used - 1);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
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

    check(run("/bin/slopctl", "list", NULL, output, sizeof output) == 0,
          "slopctl list succeeds");
    check(contains(output, "logger") && contains(output, "sleeper") &&
              contains(output, "flaky") && contains(output, "stubborn"),
          "slopctl list shows the boot services and does not truncate at END");
    check(run("/bin/slopctl", "status", "sleeper", output, sizeof output) == 0 &&
              contains(output, "state=running"),
          "sleeper is running");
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

static void test_journal(void)
{
    char output[16384];
    int attempts;

    sleep_ms(2500);
    check(run("/bin/sloplog", "-u", "hello", output, sizeof output) == 0,
          "sloplog queries hello");
    check(contains(output, "hello: service output"),
          "the journal contains the oneshot output");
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
    test_mounts_and_environment();
    test_slopbox();
    test_service_lifecycle();
    test_journal();
    if (failures != 0) {
        (void)printf("slopinit-selftest: FAIL (%d checks)\n", failures);
    } else {
        (void)printf("slopinit-selftest: PASS\n");
    }
    read_mode(mode, sizeof mode);
    if (strcmp(mode, "reboot") == 0) {
        (void)printf("slopinit-selftest: shutting down with slopctl reboot\n");
        (void)run("/bin/slopctl", "reboot", NULL, output, sizeof output);
    } else if (strcmp(mode, "sigterm") == 0) {
        (void)printf("slopinit-selftest: sending SIGTERM to PID 1\n");
        (void)kill(1, SIGTERM);
    } else if (strcmp(mode, "sigint") == 0) {
        (void)printf("slopinit-selftest: sending SIGINT to PID 1\n");
        (void)kill(1, SIGINT);
    } else {
        (void)printf("slopinit-selftest: shutting down with slopctl poweroff\n");
        (void)run("/bin/slopctl", "poweroff", NULL, output, sizeof output);
    }
    for (;;)
        sleep_ms(1000);
}
