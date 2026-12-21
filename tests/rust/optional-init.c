/* Only the QEMU fixture wraps main. Run the normal Rust entry in a child
 * so that it can return and exercise the real sloplibc exit/TLS path. */
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "slop_syscall.h"

int __real_main(int argc, char **argv);
void *__tls_get_addr(const size_t index[2]);
static _Thread_local int tls_probe = 42;
/* Keep DTPOFF in data; ld relaxes an immediate in code to TPOFF. */
__asm__(".pushsection .rodata\n.balign 8\ntls_index: .quad 1, tls_probe@dtpoff\n.popsection");
extern const size_t tls_index[2];

/* Test helpers for the optional Rust std guest (issue #242). */
static int dirent_fail_mode;
static int dirent_closed_calls;
static int blackhole_fds[2] = {-1, -1};
static volatile int signal_running;
static pthread_t signal_thread;
static struct sigaction old_sigusr1;
static int signal_thread_started;
static long signal_main_tid;
static int fail_read;
static int spawns;

void slop_test_fail_read(void)
{
    __atomic_store_n(&fail_read, 1, __ATOMIC_RELEASE);
}

ssize_t __real_read(int fd, void *buf, size_t count);
ssize_t __wrap_read(int fd, void *buf, size_t count)
{
    /* Leave the four-byte exec status pipe alone. */
    if (count > 4 && __atomic_exchange_n(&fail_read, 0, __ATOMIC_ACQ_REL)) {
        errno = EIO;
        return -1;
    }
    return __real_read(fd, buf, count);
}

int slop_test_no_children(void)
{
    int status;
    return waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD;
}

int __real_slop_std_spawn(pthread_t *, size_t, void *(*)(void *), void *);
int __wrap_slop_std_spawn(pthread_t *id, size_t stack, void *(*run)(void *), void *data)
{
    __atomic_add_fetch(&spawns, 1, __ATOMIC_RELAXED);
    return __real_slop_std_spawn(id, stack, run, data);
}

int slop_test_spawns(void)
{
    return __atomic_load_n(&spawns, __ATOMIC_RELAXED);
}

int __real_slop_std_next_dirent(void *handle, char *name, size_t cap,
                                unsigned char *type, unsigned long long *ino);
int __wrap_slop_std_next_dirent(void *handle, char *name, size_t cap,
                                unsigned char *type, unsigned long long *ino)
{
    if (__atomic_load_n(&dirent_fail_mode, __ATOMIC_ACQUIRE)) {
        errno = EIO;
        return -1;
    }
    return __real_slop_std_next_dirent(handle, name, cap, type, ino);
}

void __real_slop_std_closedir(void *handle);
void __wrap_slop_std_closedir(void *handle)
{
    __atomic_add_fetch(&dirent_closed_calls, 1, __ATOMIC_RELAXED);
    __real_slop_std_closedir(handle);
}

void slop_test_dirent_fail(int mode)
{
    __atomic_store_n(&dirent_fail_mode, mode, __ATOMIC_RELEASE);
}

int slop_test_dirent_closed(void)
{
    return __atomic_load_n(&dirent_closed_calls, __ATOMIC_ACQUIRE);
}

int slop_test_blackhole_start(int *port)
{
    struct sockaddr_in sin;
    socklen_t len = sizeof sin;
    int listener = -1;
    int client = -1;

    memset(&sin, 0, sizeof sin);
    sin.sin_family = AF_INET;
    sin.sin_port = 0;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0 || bind(listener, (const struct sockaddr *)&sin, sizeof sin) != 0 ||
        getsockname(listener, (struct sockaddr *)&sin, &len) != 0 ||
        listen(listener, 0) != 0)
        goto fail;
    client = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (client < 0 || connect(client, (const struct sockaddr *)&sin, sizeof sin) != 0)
        goto fail;
    blackhole_fds[0] = listener;
    blackhole_fds[1] = client;
    *port = ntohs(sin.sin_port);
    return 0;
fail:
    if (listener >= 0)
        (void)close(listener);
    if (client >= 0)
        (void)close(client);
    return -1;
}

void slop_test_blackhole_stop(void)
{
    for (int i = 0; i < 2; i++) {
        if (blackhole_fds[i] >= 0)
            (void)close(blackhole_fds[i]);
        blackhole_fds[i] = -1;
    }
}

static void signal_handler(int signum)
{
    (void)signum;
}

static void *signal_loop(void *arg)
{
    const struct timespec tick = {0, 1000000};

    while (__atomic_load_n(&signal_running, __ATOMIC_ACQUIRE)) {
        (void)nanosleep(&tick, NULL);
        if (__atomic_load_n(&signal_running, __ATOMIC_ACQUIRE))
            (void)slop_syscall3(SLOP_SYS_tgkill, getpid(), signal_main_tid, SIGUSR1);
    }
    return arg;
}

int slop_test_signal_storm_start(void)
{
    struct sigaction action;

    if (signal_thread_started)
        return -1;
    memset(&action, 0, sizeof action);
    action.sa_handler = signal_handler;
    if (sigaction(SIGUSR1, &action, &old_sigusr1) != 0)
        return -1;
    signal_main_tid = slop_syscall0(SLOP_SYS_gettid);
    __atomic_store_n(&signal_running, 1, __ATOMIC_RELEASE);
    if (pthread_create(&signal_thread, NULL, signal_loop, NULL) != 0) {
        __atomic_store_n(&signal_running, 0, __ATOMIC_RELEASE);
        (void)sigaction(SIGUSR1, &old_sigusr1, NULL);
        return -1;
    }
    signal_thread_started = 1;
    return 0;
}

int slop_test_signal_storm_stop(void)
{
    if (!signal_thread_started)
        return 0;
    __atomic_store_n(&signal_running, 0, __ATOMIC_RELEASE);
    if (pthread_join(signal_thread, NULL) != 0)
        return -1;
    signal_thread_started = 0;
    return sigaction(SIGUSR1, &old_sigusr1, NULL);
}

int slop_test_std_fds_open(void)
{
    int open_fds = 0;

    for (int fd = 0; fd < 3; fd++)
        if (fcntl(fd, F_GETFD, 0) >= 0)
            open_fds++;
    return open_fds;
}

static int check_static_tls(void)
{
    return __tls_get_addr(tls_index) == &tls_probe && tls_probe == 42;
}

static void prepare_root(void)
{
    if (mkdir("/dev", 0755) != 0 && errno != EEXIST)
        return;
    if (mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3)) != 0 && errno != EEXIST)
        return;
    struct ifreq req;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, "lo", 3);
    if (ioctl(fd, SIOCGIFFLAGS, &req) == 0 && (req.ifr_flags & IFF_LOOPBACK) != 0) {
        req.ifr_flags = (short)(req.ifr_flags | IFF_UP);
        (void)ioctl(fd, SIOCSIFFLAGS, &req);
    }
    (void)close(fd);
}

/* Start a fresh process with descriptors 0 to 2 closed; the Rust runtime must
 * reserve /dev/null on them before main. */
static int run_closed_fds_child(void)
{
    pid_t pid = fork();
    int status = 0;

    if (pid < 0)
        return -1;
    if (pid == 0) {
        (void)close(0);
        (void)close(1);
        (void)close(2);
        char *argv[] = {"init", "closed-fds", NULL};
        execvp("/init", argv);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

/* The forked child keeps fd 1 and 2 redirected until its process exits.
 * GCC's analyzer cannot see that sloplibc exits after main returns, so it
 * reports those standard descriptors as leaked. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-fd-leak"
int __wrap_main(int argc, char **argv)
{
    if (getpid() == 1) {
        prepare_root();
    } else if (argc > 1 && strcmp(argv[1], "streams") == 0) {
        struct sigaction action;
        return sigaction(SIGPIPE, NULL, &action) != 0 || action.sa_handler != SIG_DFL ||
               write(1, "out", 3) != 3 || write(2, "err", 3) != 3;
    } else if (argc > 1 && strcmp(argv[1], "slow") == 0) {
        static const char message[] = "slow\n";
        const struct timespec pause = {0, 50000000};
        return write(1, message, sizeof message - 1) == (ssize_t)(sizeof message - 1) &&
               nanosleep(&pause, NULL) == 0 ? 0 : 1;
    } else if (argc > 1 && strcmp(argv[1], "helper") == 0) {
        const char *value = getenv("STD_CHILD");
        static const char prefix[] = "helper:";
        static const char newline[] = "\n";
        (void)write(1, prefix, sizeof prefix - 1);
        if (value != NULL)
            (void)write(1, value, strlen(value));
        else
            (void)write(1, "missing", 7);
        (void)write(1, newline, 1);
        return 37;
    }
    if (getpid() != 1)
        return __real_main(argc, argv);
    int channel[2];
    if (pipe(channel) != 0)
        return 1;
    pid_t pid = fork();
    if (pid < 0) {
        (void)close(channel[0]);
        (void)close(channel[1]);
        return 1;
    }
    if (pid == 0) {
        if (!check_static_tls())
            _exit(1);
        if (close(channel[0]) || dup2(channel[1], 1) != 1 ||
            dup2(channel[1], 2) != 2 || close(channel[1]))
            _exit(1);
        return __real_main(argc, argv);
    }
    if (close(channel[1]) != 0) {
        (void)close(channel[0]);
        return 1;
    }
    static const char expected[] =
        "Hello from Slopinux!\n"
        "std: threads joined\n"
        "std: fs ok\n"
        "std: process ok\n"
        "std: network ok\n"
        "std: tls dropped\n";
    /* Leave enough space to print assertion failures from the guest. */
    char buf[2048];
    size_t count = 0;
    while (count < sizeof buf) {
        ssize_t n = read(channel[0], buf + count, sizeof buf - count);
        if (n < 0 && errno == EINTR)
            continue;
        if (!n)
            break;
        if (n < 0)
            return 1;
        count += n;
    }
    if (close(channel[0]) != 0)
        return 1;
    int status;
    pid_t done;
    do {
        done = waitpid(pid, &status, 0);
    } while (done < 0 && errno == EINTR);
    size_t sent = 0;
    while (sent < count) {
        ssize_t n = write(1, buf + sent, count - sent);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return 1;
        sent += (size_t)n;
    }
    static const char pass[] = "rust-std: PASS\n";
    if (done != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
        count != sizeof expected - 1 || memcmp(buf, expected, count) != 0 ||
        run_closed_fds_child() != 0 ||
        write(1, pass, sizeof pass - 1) != (ssize_t)(sizeof pass - 1))
        return 1;
    return slop_reboot(SLOP_REBOOT_POWER_OFF);
}
#pragma GCC diagnostic pop
