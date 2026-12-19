/* Only the QEMU fixture wraps main. Run the normal Rust entry in a child
 * so that it can return and exercise the real sloplibc exit/TLS path. */
#include <errno.h>
#include <net/if.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int __real_main(int argc, char **argv);
void *__tls_get_addr(const size_t index[2]);
static _Thread_local int tls_probe = 42;
/* Keep DTPOFF in data; ld relaxes an immediate in code to TPOFF. */
__asm__(".pushsection .rodata\n.balign 8\ntls_index: .quad 1, tls_probe@dtpoff\n.popsection");
extern const size_t tls_index[2];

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
    char buf[sizeof expected];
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
    if (done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
        count == sizeof expected - 1 && memcmp(buf, expected, count) == 0 &&
        write(1, pass, sizeof pass - 1) != (ssize_t)(sizeof pass - 1))
        return 1;
    return slop_reboot(SLOP_REBOOT_POWER_OFF);
}
#pragma GCC diagnostic pop
