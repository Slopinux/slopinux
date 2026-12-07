/*
 * sandbox-probe: a test helper run INSIDE SPAM's build sandbox by the sandbox suites
 * (D-112). Each subcommand tries one thing a build script must not be able to do (or
 * checks one property of the sandbox) and reports through its exit status:
 * 0 = the operation succeeded / the property holds, otherwise the errno of the failure
 * (or 1 when a property does not hold), so the suites can check the exact reason.
 * It prints one line describing the result. It never runs outside a sandbox or QEMU.
 */

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/capability.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

/* A decimal number with an optional '-' (sloplibc has no atoi); 0 if malformed. */
static long number(const char *s)
{
    long sign = 1;
    long value = 0;

    if (*s == '-') {
        sign = -1;
        s++;
    }
    for (; *s >= '0' && *s <= '9'; s++) {
        if (value > 100000000L)
            return 0;
        value = value * 10 + (*s - '0');
    }
    return *s == '\0' ? sign * value : 0;
}

static int report(const char *what, int ok)
{
    int e = errno;

    if (ok) {
        printf("sandbox-probe: %s: ok\n", what);
        return 0;
    }
    printf("sandbox-probe: %s: errno %d\n", what, e);
    return e > 0 && e < 256 ? e : 1;
}

static int property(const char *what, int holds)
{
    printf("sandbox-probe: %s: %s\n", what, holds ? "holds" : "VIOLATED");
    return holds ? 0 : 1;
}

static int write_file(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

    if (fd < 0)
        return report(path, 0);
    if (write(fd, "x\n", 2) != 2) {
        (void)close(fd);
        return report(path, 0);
    }
    return report(path, close(fd) == 0);
}

static int read_file(const char *path)
{
    char buf[64];
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return report(path, 0);
    if (read(fd, buf, sizeof buf) < 0) {
        (void)close(fd);
        return report(path, 0);
    }
    return report(path, close(fd) == 0);
}

/* No capability in any set, an empty bounding set, no_new_privs. */
static int caps(void)
{
    struct slop_cap_header h = {SLOP_CAPABILITY_VERSION_3, 0};
    struct slop_cap_data d[SLOP_CAPABILITY_U32S];
    int cap;
    int i;

    if (capget(&h, d) != 0)
        return report("capget", 0);
    for (i = 0; i < SLOP_CAPABILITY_U32S; i++) {
        if (d[i].effective || d[i].permitted || d[i].inheritable)
            return property("no capabilities", 0);
    }
    for (cap = 0; cap < 64; cap++) {
        int r = prctl(PR_CAPBSET_READ, (unsigned long)cap, 0, 0, 0);

        if (r < 0)
            break;
        if (r != 0)
            return property("empty bounding set", 0);
    }
    if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, CAP_CHOWN, 0, 0) != 0)
        return property("no ambient capabilities", 0);
    return property("no capabilities, empty bounding set, no_new_privs",
                    prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1);
}

/* Only "lo" exists, and it is down. */
static int interfaces(void)
{
    char buf[4096];
    struct ifreq req;
    int fd = open("/proc/net/dev", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    int lines = 0;
    int i;
    int s;

    if (fd < 0)
        return report("/proc/net/dev", 0);
    n = read(fd, buf, sizeof buf - 1);
    (void)close(fd);
    if (n < 0)
        return report("/proc/net/dev", 0);
    buf[n] = '\0';
    for (i = 0; i < n; i++) {
        if (buf[i] == '\n')
            lines++;
    }
    /* Two header lines and one per interface. */
    if (lines != 3 || strstr(buf, " lo:") == NULL)
        return property("only the loopback interface exists", 0);
    s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return report("socket", 0);
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, "lo", 3);
    if (ioctl(s, SIOCGIFFLAGS, &req) != 0) {
        (void)close(s);
        return report("SIOCGIFFLAGS lo", 0);
    }
    (void)close(s);
    return property("only the loopback interface exists, and it is down",
                    (req.ifr_flags & IFF_UP) == 0);
}

/* Outside the sandbox only (the suite's PID 1, root): bring "lo" up, so a sandbox
 * that shared the host's network namespace would see an up loopback. */
static int loopback_up(void)
{
    struct ifreq req;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int r;

    if (s < 0)
        return report("socket", 0);
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, "lo", 3);
    r = ioctl(s, SIOCGIFFLAGS, &req);
    if (r == 0) {
        req.ifr_flags = (short)(req.ifr_flags | IFF_UP);
        r = ioctl(s, SIOCSIFFLAGS, &req);
    }
    (void)close(s);
    return report("bring lo up", r == 0);
}

static int tcp_connect(const char *address, const char *port)
{
    struct sockaddr_in sa;
    int s;
    int r;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)number(port));
    if (inet_pton(AF_INET, address, &sa.sin_addr) != 1)
        return 1;
    s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return report("socket", 0);
    r = connect(s, (const struct sockaddr *)&sa, sizeof sa);
    r = report("connect", r == 0);
    (void)close(s);
    return r;
}

/* Only descriptors 0, 1 and 2 are open (besides the one reading the list), and 0 is
 * the sandbox's /dev/null. */
static int descriptors(void)
{
    char target[64];
    DIR *dir = opendir("/proc/self/fd");
    struct dirent *e;
    int count = 0;
    ssize_t n;

    if (dir == NULL)
        return report("/proc/self/fd", 0);
    while ((e = readdir(dir)) != NULL) {
        if (e->d_name[0] != '.')
            count++;
    }
    (void)closedir(dir);
    n = readlink("/proc/self/fd/0", target, sizeof target - 1);
    if (n < 0)
        return report("readlink fd 0", 0);
    target[n] = '\0';
    printf("sandbox-probe: %d descriptors, fd 0 is %s\n", count, target);
    return property("only 0, 1 and 2 are open and 0 is /dev/null",
                    count == 4 && strcmp(target, "/dev/null") == 0);
}

static int processes(void)
{
    DIR *dir = opendir("/proc");
    struct dirent *e;
    int count = 0;

    if (dir == NULL)
        return report("/proc", 0);
    while ((e = readdir(dir)) != NULL) {
        if (e->d_name[0] >= '0' && e->d_name[0] <= '9')
            count++;
    }
    (void)closedir(dir);
    printf("sandbox-probe: %d processes visible\n", count);
    return count;
}

static void ignore(int signal)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_IGN;
    (void)sigaction(signal, &sa, NULL);
}

static void forever(void)
{
    struct timespec t = {1000, 0};

    for (;;)
        (void)nanosleep(&t, NULL);
}

static int big_write(const char *path, long size)
{
    static char block[4096];
    int fd;
    long done = 0;

    ignore(SIGXFSZ);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return report(path, 0);
    while (done < size) {
        ssize_t n = write(fd, block, sizeof block);

        if (n <= 0) {
            (void)close(fd);
            return report("big write", 0);
        }
        done += n;
    }
    (void)close(fd);
    return report("big write", 1);
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "";
    struct utsname u;
    pid_t pid;

    if (strcmp(cmd, "write") == 0 && argc == 3)
        return write_file(argv[2]);
    if (strcmp(cmd, "read") == 0 && argc == 3)
        return read_file(argv[2]);
    if (strcmp(cmd, "mkdir") == 0 && argc == 3)
        return report("mkdir", mkdir(argv[2], 0755) == 0);
    if (strcmp(cmd, "unlink") == 0 && argc == 3)
        return report("unlink", unlink(argv[2]) == 0);
    if (strcmp(cmd, "chmod") == 0 && argc == 3)
        return report("chmod", chmod(argv[2], 0777) == 0);
    if (strcmp(cmd, "symlink") == 0 && argc == 4)
        return report("symlink", symlink(argv[2], argv[3]) == 0);
    if (strcmp(cmd, "link") == 0 && argc == 4)
        return report("link", link(argv[2], argv[3]) == 0);
    if (strcmp(cmd, "ids") == 0)
        return property("real and effective IDs are equal and not 0",
                        getuid() == geteuid() && getgid() == getegid() && geteuid() != 0 &&
                            getegid() != 0);
    if (strcmp(cmd, "caps") == 0)
        return caps();
    if (strcmp(cmd, "mount") == 0)
        return report("mount tmpfs", mount("tmpfs", "/", "tmpfs", 0, NULL) == 0);
    if (strcmp(cmd, "remount") == 0 && argc == 3)
        return report("remount read-write",
                      mount(NULL, argv[2], NULL, MS_REMOUNT | MS_BIND, NULL) == 0);
    if (strcmp(cmd, "umount") == 0 && argc == 3)
        return report("umount", umount2(argv[2], MNT_DETACH) == 0);
    if (strcmp(cmd, "mknod") == 0 && argc == 3)
        return report("mknod", mknod(argv[2], S_IFCHR | 0666, makedev(1, 3)) == 0);
    if (strcmp(cmd, "chroot") == 0)
        return report("chroot", chroot(".") == 0);
    if (strcmp(cmd, "setuid") == 0)
        return report("setuid 0", setuid(0) == 0);
    if (strcmp(cmd, "setgid") == 0)
        return report("setgid 0", setgid(0) == 0);
    if (strcmp(cmd, "userns") == 0)
        return report("unshare user namespace", unshare(CLONE_NEWUSER) == 0);
    if (strcmp(cmd, "netns") == 0)
        return report("unshare network namespace", unshare(CLONE_NEWNET) == 0);
    if (strcmp(cmd, "sethostname") == 0)
        return report("sethostname", sethostname("x", 1) == 0);
    if (strcmp(cmd, "hostname") == 0 && argc == 3)
        return property("host name", uname(&u) == 0 && strcmp(u.nodename, argv[2]) == 0);
    if (strcmp(cmd, "ifaces") == 0)
        return interfaces();
    if (strcmp(cmd, "lo-up") == 0)
        return loopback_up();
    if (strcmp(cmd, "connect") == 0 && argc == 4)
        return tcp_connect(argv[2], argv[3]);
    if (strcmp(cmd, "fds") == 0)
        return descriptors();
    if (strcmp(cmd, "pids") == 0)
        return processes();
    if (strcmp(cmd, "kill") == 0 && argc == 4)
        return report("kill", kill((pid_t)number(argv[2]), (int)number(argv[3])) == 0);
    if (strcmp(cmd, "big") == 0 && argc == 4)
        return big_write(argv[2], number(argv[3]));
    if (strcmp(cmd, "spin") == 0) {
        /* Ignores every signal it can and never ends. */
        int s;

        for (s = 1; s < 32; s++) {
            if (s != SIGKILL && s != SIGSTOP)
                ignore(s);
        }
        printf("sandbox-probe: spinning\n");
        (void)fflush(stdout);
        forever();
    }
    if (strcmp(cmd, "daemon") == 0) {
        /* Double fork: a grandchild in its own session outlives this process. */
        pid = fork();
        if (pid < 0)
            return report("fork", 0);
        if (pid == 0) {
            (void)setsid();
            pid = fork();
            if (pid == 0) {
                ignore(SIGTERM);
                ignore(SIGHUP);
                forever();
            }
            _exit(pid > 0 ? 0 : 1);
        }
        return 0;
    }
    fprintf(stderr, "usage: sandbox-probe COMMAND [ARG...]\n");
    return 2;
}
