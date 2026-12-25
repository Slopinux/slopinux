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
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

/* Any system call, also one that sloplibc has no function for; an error is returned as
 * the negative errno. The registers are those of the kernel's x86_64 convention. */
static long raw_syscall(long number, long a1, long a2, long a3, long a4, long a5, long a6)
{
    long result;

    /* The last three from memory: slopcc has neither register variables nor so many
     * free registers. */
    __asm__ volatile("movq %5, %%r10\n\t"
                     "movq %6, %%r8\n\t"
                     "movq %7, %%r9\n\t"
                     "syscall"
                     : "=a"(result)
                     : "a"(number), "D"(a1), "S"(a2), "d"(a3), "m"(a4), "m"(a5), "m"(a6)
                     : "rcx", "r8", "r9", "r10", "r11", "memory");
    return result;
}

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

/* A background process for a script that ends before it: a child that ignores every
 * signal it can and either writes 4,096-byte blocks of 'y' lines to stdout for ever,
 * as fast as the pipe takes them (`writes`), or only holds stdout open. This process
 * waits until the child runs (has written its first block) and exits with `status`. */
static int background(int writes, long status)
{
    static char block[4096];
    int ready[2];
    char byte;
    pid_t child;
    int i;

    if (pipe(ready) != 0)
        return report("pipe", 0);
    child = fork();
    if (child < 0) {
        (void)close(ready[0]);
        (void)close(ready[1]);
        return report("fork", 0);
    }
    if (child == 0) {
        (void)close(ready[0]);
        for (i = 1; i < 32; i++) {
            if (i != SIGKILL && i != SIGSTOP)
                ignore(i);
        }
        for (i = 0; i < (int)sizeof block; i++)
            block[i] = (i % 64 == 63) ? '\n' : 'y';
        if (writes && write(1, block, sizeof block) != (ssize_t)sizeof block) {
            (void)close(ready[1]);
            _exit(1);
        }
        (void)close(ready[1]); /* end of file for the parent: running */
        for (;;) {
            if (!writes || (write(1, block, sizeof block) < 0 && errno != EINTR))
                forever();
        }
    }
    (void)close(ready[1]);
    while (read(ready[0], &byte, 1) < 0) {
        if (errno != EINTR) {
            (void)close(ready[0]);
            return report("read", 0);
        }
    }
    (void)close(ready[0]);
    return (int)status;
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


/* A Unix stream socket: "@name" is the abstract namespace. With `listen`, bind it
 * (mode 0666), listen, and leave a child holding it for ever (outside a sandbox). */
static int unix_socket(const char *name, int listen_mode)
{
    struct sockaddr_un a;
    size_t len = strlen(name);
    socklen_t size;
    int s;

    if (len == 0 || len >= sizeof a.sun_path)
        return 1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, name, len);
    if (name[0] == '@')
        a.sun_path[0] = '\0';
    size = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len + (name[0] == '@' ? 0 : 1));
    s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return report("socket", 0);
    if (listen_mode) {
        pid_t pid;

        int ok = bind(s, (const struct sockaddr *)&a, size) == 0 && listen(s, 16) == 0 &&
                 (name[0] == '@' || chmod(name, 0666) == 0);

        if (!ok) {
            int r = report("bind/listen", 0);

            (void)close(s);
            return r;
        }
        pid = fork();
        if (pid == 0)
            forever(); /* holds the listening socket for ever */
        (void)close(s);
        return report("listening", pid > 0);
    }
    {
        int r = report("unix connect", connect(s, (const struct sockaddr *)&a, size) == 0);

        (void)close(s);
        return r;
    }
}

/* The mount at PATH is nosuid and nodev, and read-only exactly when WANT is "ro". */
static int mount_flags(const char *path, const char *want)
{
    struct statfs st;
    int ro;

    if (statfs(path, &st) != 0)
        return report(path, 0);
    ro = (st.f_flags & 1) != 0;
    printf("sandbox-probe: %s flags 0x%lx\n", path, (unsigned long)st.f_flags);
    return property("mount flags (nosuid, nodev, read-only as asked)",
                    (st.f_flags & 2) && (st.f_flags & 4) && ro == (strcmp(want, "ro") == 0));
}

/* Prints the namespace link (for example "ipc:[4026531839]"). */
static int namespace_link(const char *kind)
{
    char path[64];
    char target[128];
    ssize_t n;

    (void)snprintf(path, sizeof path, "/proc/self/ns/%s", kind);
    n = readlink(path, target, sizeof target - 1);
    if (n < 0)
        return report(path, 0);
    target[n] = '\0';
    printf("%s\n", target);
    return 0;
}

/* Fields 6 (session) and 7 (tty_nr) of /proc/self/stat; no controlling terminal. */
static int session(void)
{
    char buf[512];
    int fd = open("/proc/self/stat", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    char *p;
    long field[8];
    int i;

    if (fd < 0)
        return report("/proc/self/stat", 0);
    n = read(fd, buf, sizeof buf - 1);
    (void)close(fd);
    if (n <= 0)
        return report("/proc/self/stat", 0);
    buf[n] = '\0';
    p = strrchr(buf, ')');
    if (p == NULL)
        return 1;
    p += 2; /* field 3, the state; each round skips one field and reads the next */
    for (i = 4; i <= 7; i++) {
        while (*p != ' ' && *p != '\0')
            p++;
        while (*p == ' ')
            p++;
        field[i] = 0;
        {
            int neg = *p == '-';

            if (neg)
                p++;
            while (*p >= '0' && *p <= '9')
                field[i] = field[i] * 10 + (*p++ - '0');
            if (neg)
                field[i] = -field[i];
        }
    }
    printf("sandbox-probe: session %ld tty %ld\n", field[6], field[7]);
    return property("no controlling terminal", field[7] == 0);
}

/* SigBlk and SigIgn in /proc/self/status are all zero. */
static int signal_state(void)
{
    char buf[4096];
    int fd = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    const char *blk;
    const char *ign;

    if (fd < 0)
        return report("/proc/self/status", 0);
    n = read(fd, buf, sizeof buf - 1);
    (void)close(fd);
    if (n <= 0)
        return report("/proc/self/status", 0);
    buf[n] = '\0';
    blk = strstr(buf, "SigBlk:\t");
    ign = strstr(buf, "SigIgn:\t");
    if (blk == NULL || ign == NULL)
        return 1;
    printf("sandbox-probe: %.24s %.24s\n", blk, ign);
    return property("no blocked and no ignored signals",
                    strncmp(blk + 8, "0000000000000000", 16) == 0 &&
                        strncmp(ign + 8, "0000000000000000", 16) == 0);
}

static void print_limit(const char *name, int resource)
{
    struct rlimit r;

    if (getrlimit(resource, &r) == 0)
        printf("%s %lu %lu\n", name, r.rlim_cur, r.rlim_max);
    else
        printf("%s error %d\n", name, errno);
}

/* Opens descriptors until it fails; the exit status is how many it opened. */
static int open_until_limit(void)
{
    int count = 0;

    /* F_DUPFD takes the lowest free descriptor and fails with EMFILE at the limit;
     * the descriptors stay open until the process ends. */
    while (count < 250 && fcntl(0, F_DUPFD, 0) >= 0)
        count++;
    printf("sandbox-probe: opened %d, then errno %d\n", count, errno);
    return count;
}

/* Forks sleeping children until fork fails; the exit status is how many it made. */
static int fork_until_limit(void)
{
    int count = 0;

    while (count < 250) {
        pid_t pid = fork();

        if (pid == 0)
            forever();
        if (pid < 0)
            break;
        count++;
    }
    printf("sandbox-probe: forked %d, then errno %d\n", count, errno);
    return count;
}

/* What the script can do with its stdout: it must be the sandbox's pipe, so the
 * caller's output file cannot be read back, truncated or changed through it. */
static int output_kind(void)
{
    struct stat st;
    char buf[256];
    int fd;
    ssize_t n;
    int leaked = 0;

    if (fstat(1, &st) != 0 || fstat(2, &st) != 0)
        return report("fstat stdout", 0);
    fd = open("/proc/self/fd/1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        n = read(fd, buf, sizeof buf - 1);
        if (n > 0) {
            buf[n] = '\0';
            leaked = strstr(buf, "PREVIOUS") != NULL;
        }
        (void)close(fd);
    }
    (void)ftruncate(1, 0);
    (void)chmod("/proc/self/fd/1", 04777);
    (void)fstat(1, &st);
    printf("sandbox-probe: stdout mode 0%o\n", st.st_mode);
    return property("stdout is a pipe and the caller's earlier output is not readable",
                    S_ISFIFO(st.st_mode) && !leaked);
}

/* Writes `size` bytes ('x', newline every 64) to stdout. */
static int stdout_bytes(long size)
{
    static char block[4096];
    long done = 0;
    int i;

    for (i = 0; i < (int)sizeof block; i++)
        block[i] = (i % 64 == 63) ? '\n' : 'x';
    while (done < size) {
        long want = size - done < (long)sizeof block ? size - done : (long)sizeof block;
        ssize_t n = write(1, block, (size_t)want);

        if (n <= 0)
            return report("stdout write", 0);
        done += n;
    }
    return 0;
}

/* `count` times, 50 ms apart: a child forks a grandchild that exits at once, then
 * exits itself, so the grandchild is left to the namespace's init to reap. The exit
 * status is how many forks failed. */
static int orphans(long count)
{
    struct timespec pause = {0, 50000000};
    long failed = 0;
    long i;

    for (i = 0; i < count; i++) {
        pid_t child = fork();

        if (child == 0) {
            pid_t grandchild = fork();

            if (grandchild == 0)
                _exit(0);
            _exit(grandchild > 0 ? 0 : 1);
        }
        if (child < 0) {
            failed++;
        } else {
            int status = 0;

            if (waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
                WEXITSTATUS(status) != 0)
                failed++;
        }
        (void)nanosleep(&pause, NULL);
    }
    printf("sandbox-probe: %ld of %ld orphan forks failed\n", failed, count);
    return failed > 255 ? 255 : (int)failed;
}

/* Real, effective and saved user and group IDs are exactly uid and gid. */
static int ids_are(long uid, long gid)
{
    uid_t r, e, s;
    gid_t gr, ge, gs;

    if (getresuid(&r, &e, &s) != 0 || getresgid(&gr, &ge, &gs) != 0)
        return report("getresuid/getresgid", 0);
    printf("sandbox-probe: ids %u %u %u / %u %u %u\n", (unsigned)r, (unsigned)e, (unsigned)s,
           (unsigned)gr, (unsigned)ge, (unsigned)gs);
    return property("all six IDs are the given ones",
                    (long)r == uid && (long)e == uid && (long)s == uid && (long)gr == gid &&
                        (long)ge == gid && (long)gs == gid);
}

/* `path` (not followed if a symlink) is owned by uid:gid as seen here. */
static int owner_is(const char *path, long uid, long gid)
{
    struct stat st;

    if (lstat(path, &st) != 0)
        return report("lstat", 0);
    printf("sandbox-probe: %s is owned by %u:%u\n", path, (unsigned)st.st_uid, (unsigned)st.st_gid);
    return property("owner", (long)st.st_uid == uid && (long)st.st_gid == gid);
}

/* The Uid: and Gid: lines of /proc/PID/status show only `id` (all four fields). */
static int status_ids(const char *path, long id)
{
    static char text[8192];
    char want_uid[64];
    char want_gid[64];
    ssize_t n;
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return report("open status", 0);
    n = read(fd, text, sizeof text - 1);
    (void)close(fd);
    if (n <= 0)
        return report("read status", 0);
    text[n] = '\0';
    (void)snprintf(want_uid, sizeof want_uid, "\nUid:\t%ld\t%ld\t%ld\t%ld\n", id, id, id, id);
    (void)snprintf(want_gid, sizeof want_gid, "\nGid:\t%ld\t%ld\t%ld\t%ld\n", id, id, id, id);
    return property("status shows only the build ID",
                    strstr(text, want_uid) != NULL && strstr(text, want_gid) != NULL);
}

/* The sandbox's init is not dumpable: its descriptors cannot be listed or opened. */
static int init_descriptors(void)
{
    char path[32];
    DIR *dir = opendir("/proc/1/fd");
    int n;

    if (dir != NULL) {
        (void)closedir(dir);
        return property("/proc/1/fd cannot be listed", 0);
    }
    if (errno != EACCES)
        return report("/proc/1/fd", 0);
    for (n = 0; n < 32; n++) {
        int fd;

        (void)snprintf(path, sizeof path, "/proc/1/fd/%d", n);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            (void)close(fd);
            return property("no descriptor of the init can be opened", 0);
        }
        if (errno != EACCES && errno != ENOENT)
            return report(path, 0);
    }
    return property("the init's descriptors cannot be listed or opened", 1);
}

static int namespace_limit(void)
{
    char buf[8];
    int fd = open("/proc/sys/user/max_user_namespaces", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return report("open namespace limit", 0);
    ssize_t n = read(fd, buf, sizeof buf);
    if (close(fd) != 0)
        return report("close namespace limit", 0);
    return property("namespace limit zero", n == 2 && memcmp(buf, "0\n", 2) == 0);
}

static int seccomp_probe(void)
{
    static const long blocked[] = {
        101, 155, 161, 165, 166, 248, 249, 250, 272, 298, 308, 310, 311, 321, 323,
        425, 426, 427, 428, 429, 430, 431, 432, 433, 438, 442, 467, 472
    };
    if (prctl(21, 0, 0, 0, 0) != 2 || unshare(0) != -1 || errno != EPERM)
        return property("seccomp filter", 0);
    if (raw_syscall(435, 0, 0, 0, 0, 0, 0) != -ENOSYS)
        return property("clone3 fallback", 0);
    long result = raw_syscall(56, CLONE_NEWUSER | SIGCHLD, 0, 0, 0, 0, 0);
    if (result == 0)
        _exit(1);
    if (result != -EPERM)
        return property("namespace clone denied", 0);
    if (raw_syscall(0x40000000L | 39, 0, 0, 0, 0, 0, 0) != -EPERM)
        return property("x32 getpid denied", 0);
    for (size_t i = 0; i < sizeof blocked / sizeof blocked[0]; i++) {
        long r = raw_syscall(blocked[i], -1, -1, -1, -1, -1, -1);
        if (r != -EPERM) {
            printf("sandbox-probe: syscall %ld returned %ld\n", blocked[i], r);
            return 1;
        }
    }
    pid_t child = fork();
    if (child < 0)
        return report("fork", 0);
    if (child == 0) {
        char *args[] = {"/bin/sandbox-probe", "seccomp-child", NULL};
        char *env[] = {NULL};
        execve(args[0], args, env);
        _exit(127);
    }
    int status;
    return property("seccomp after exec", waitpid(child, &status, 0) == child &&
                    WIFEXITED(status) && WEXITSTATUS(status) == 0);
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
    if (strcmp(cmd, "seccomp") == 0)
        return seccomp_probe();
    if (strcmp(cmd, "seccomp-child") == 0)
        return property("inherited filter", prctl(21, 0, 0, 0, 0) == 2 &&
                        unshare(0) == -1 && errno == EPERM);
    if (strcmp(cmd, "seccomp-compat") == 0) {
        /* QEMU guest with i386 syscall support: getpid is number 20. */
        int result;
        __asm__ volatile ("int $0x80" : "=a"(result) : "0"(20) : "memory", "cc");
        return property("i386 getpid denied", result == -EPERM);
    }
    if (strcmp(cmd, "namespace-limit") == 0)
        return namespace_limit();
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
    if (strcmp(cmd, "ulisten") == 0 && argc == 3)
        return unix_socket(argv[2], 1);
    if (strcmp(cmd, "uconnect") == 0 && argc == 3)
        return unix_socket(argv[2], 0);
    if (strcmp(cmd, "mountflags") == 0 && argc == 4)
        return mount_flags(argv[2], argv[3]);
    if (strcmp(cmd, "ns") == 0 && argc == 3)
        return namespace_link(argv[2]);
    if (strcmp(cmd, "session") == 0)
        return session();
    if (strcmp(cmd, "sigstate") == 0)
        return signal_state();
    if (strcmp(cmd, "securebits") == 0) {
        int bits = prctl(PR_GET_SECUREBITS, 0, 0, 0, 0);

        printf("sandbox-probe: securebits 0x%x\n", bits);
        return property("all securebits set and locked except KEEP_CAPS", bits == 0xef);
    }
    if (strcmp(cmd, "rlimits") == 0) {
        print_limit("core", RLIMIT_CORE);
        print_limit("cpu", RLIMIT_CPU);
        print_limit("fsize", RLIMIT_FSIZE);
        print_limit("nproc", RLIMIT_NPROC);
        print_limit("nofile", RLIMIT_NOFILE);
        print_limit("as", RLIMIT_AS);
        return 0;
    }
    if (strcmp(cmd, "busy") == 0) {
        static volatile unsigned long spins;

        for (;;)
            spins = spins + 1;
    }
    if (strcmp(cmd, "fdlimit") == 0)
        return open_until_limit();
    if (strcmp(cmd, "forks") == 0)
        return fork_until_limit();
    if (strcmp(cmd, "alloc") == 0 && argc == 3) {
        void *p = malloc((size_t)number(argv[2]));

        return report("malloc", p != NULL);
    }
    if (strcmp(cmd, "outkind") == 0)
        return output_kind();
    if (strcmp(cmd, "stdout") == 0 && argc == 3)
        return stdout_bytes(number(argv[2]));
    if (strcmp(cmd, "orphans") == 0 && argc == 3)
        return orphans(number(argv[2]));
    if (strcmp(cmd, "procfd") == 0)
        return init_descriptors();
    if (strcmp(cmd, "idis") == 0 && argc == 4)
        return ids_are(number(argv[2]), number(argv[3]));
    if (strcmp(cmd, "owner") == 0 && argc == 5)
        return owner_is(argv[2], number(argv[3]), number(argv[4]));
    if (strcmp(cmd, "status") == 0 && argc == 4)
        return status_ids(argv[2], number(argv[3]));
    if (strcmp(cmd, "setuid-to") == 0 && argc == 3)
        return report("setuid", setuid((uid_t)number(argv[2])) == 0);
    if (strcmp(cmd, "setgid-to") == 0 && argc == 3)
        return report("setgid", setgid((gid_t)number(argv[2])) == 0);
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
    if (strcmp(cmd, "flood") == 0 && argc == 3)
        return background(1, number(argv[2]));
    if (strcmp(cmd, "hold") == 0 && argc == 3)
        return background(0, number(argv[2]));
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
