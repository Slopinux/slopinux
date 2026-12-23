/* One terminal per unprivileged display client. The shell owns the slave;
 * the client keeps only the nonblocking master, never a real console. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "terminal.h"

static struct terminal screen;
static int master = -1, child_events = -1, notified;
static pid_t shell;
static uint32_t notice;

/* The login PATH of D-093 decision 11, as at a console login. */
int terminal_path(const char *home, uid_t uid, char *out, size_t size)
{
    char dir[4096];
    struct stat st;
    size_t n = strlen(home);
    int own = home[0] == '/' && n < sizeof dir;
    for (size_t i = 0; own && i <= n; i++) {
        unsigned char c = (unsigned char)home[i];
        own = i == n || (c != ':' && c >= ' ' && c != 127);
        dir[i] = home[i];
    }
    if (own) {
        /* A trailing slash would make lstat follow a link; "/" is nobody's home. */
        while (n && dir[n-1] == '/')
            dir[--n] = 0;
        own = n && !lstat(dir, &st) && S_ISDIR(st.st_mode) && st.st_uid == uid;
    }
    int len = snprintf(out, size, "%s%s/var/lib/spam/profiles/default/current/tree/bin:/bin",
                       own ? dir : "", own ? "/.local/bin:" : "");
    return len < 0 || (size_t)len >= size ? -1 : 0;
}

static void run_shell(int slave)
{
    char *args[] = {"slopsh", NULL};
    char *env[8] = {"PATH=/bin", "TERM=slopterm", "HOME=/", "USER=nobody"};
    char home[4102], user[264], logname[264], pwd[4102], path[4200] = "PATH=";
    if (getuid() != 65534) {
        struct passwd *pw = getpwuid(getuid());
        if (!pw || pw->pw_dir[0] != '/')
            _exit(126);
        int h = snprintf(home, sizeof home, "HOME=%s", pw->pw_dir);
        int u = snprintf(user, sizeof user, "USER=%s", pw->pw_name);
        int l = snprintf(logname, sizeof logname, "LOGNAME=%s", pw->pw_name);
        int p = snprintf(pwd, sizeof pwd, "PWD=%s", pw->pw_dir);
        if (h < 0 || (size_t)h >= sizeof home || u < 0 || (size_t)u >= sizeof user ||
            l < 0 || (size_t)l >= sizeof logname || p < 0 || (size_t)p >= sizeof pwd ||
            terminal_path(pw->pw_dir, getuid(), path+5, sizeof path-5))
            _exit(126);
        env[0] = path;
        env[2] = home;
        env[3] = user;
        env[4] = logname;
        env[5] = "SHELL=/bin/slopsh";
        env[6] = pwd;
    }
    sigset_t empty;
    if (prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0) || setsid() < 0 ||
        ioctl_int(slave, TIOCSCTTY, 0) || sigemptyset(&empty) ||
        sigprocmask(SIG_SETMASK, &empty, NULL) || chdir(env[2]+5))
        _exit(126);
    /* The master was opened first so the slave can never be fd 0.
     * Duplicate stdin for stdout/stderr to clear O_CLOEXEC even on fd 1. */
    int in = dup2(slave, 0);
    if (in < 0)
        _exit(126);
    int out = dup2(in, 1);
    if (out >= 0) {
        int err = dup2(in, 2);
        if (err >= 0) {
            if (!close_range(3, UINT32_MAX, 0))
                execve("/bin/slopsh", args, env);
            (void)close(err);
        }
        (void)close(out);
    }
    (void)close(in);
    _exit(127);
}

static int start_shell(struct winsize *size)
{
    int unlock = 0;
    unsigned number;
    char path[40];
    sigset_t mask;
    if (sigemptyset(&mask) || sigaddset(&mask, SIGCHLD) ||
        sigprocmask(SIG_BLOCK, &mask, NULL))
        return -1;
    master = open("/dev/pts/ptmx", O_RDWR|O_CLOEXEC|O_NOCTTY|O_NONBLOCK|O_NOFOLLOW);
    if (master < 0 || ioctl(master, TIOCSPTLCK, &unlock) ||
        ioctl(master, TIOCGPTN, &number) || ioctl(master, TIOCSWINSZ, size))
        return -1;
    int n = snprintf(path, sizeof path, "/dev/pts/%u", number);
    if (n < 0 || (size_t)n >= sizeof path)
        return -1;
    child_events = signalfd(-1, &mask, SFD_CLOEXEC);
    if (child_events < 0)
        return -1;
    int slave = open(path, O_RDWR|O_NOCTTY|O_CLOEXEC|O_NOFOLLOW);
    if (slave < 0)
        return -1;
    /* Canonical erase must remove a complete AltGr character. */
    struct termios modes;
    if (tcgetattr(slave, &modes))
        goto fail;
    modes.c_iflag |= IUTF8;
    if (tcsetattr(slave, TCSANOW, &modes))
        goto fail;
    shell = fork();
    if (!shell)
        run_shell(slave);
    return close(slave) || shell < 0 ? -1 : 0;
fail:
    (void)close(slave);
    return -1;
}

void terminal_stop(void)
{
    if (master >= 0)
        (void)close(master);
    if (child_events >= 0)
        (void)close(child_events);
    if (shell > 0 && (!kill(shell, SIGKILL) || errno == ESRCH))
        while (waitpid(shell, NULL, 0) < 0 && errno == EINTR)
            continue;
}

/* Notify once, then wait for a serial-bound read request. Other commands
 * can already be in flight, including a configure or close. */
int terminal_next(void)
{
    if (master < 0)
        return 0;
    for (;;) {
        struct pollfd fds[] = {{CHANNEL_FD,POLLIN,0}, {notified ? -1 : master,POLLIN,0},
                               {child_events,POLLIN,0}};
        if (poll(fds, 3, -1) < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (fds[2].revents) {
            struct signalfd_siginfo info;
            if (read(child_events, &info, sizeof info) != sizeof info)
                return -1;
            pid_t pid = waitpid(shell, NULL, WNOHANG);
            if (pid < 0)
                return -1;
            if (pid == shell) {
                shell = 0;
                return 1;
            }
        }
        if (fds[0].revents)
            return 0;
        if (fds[1].revents) {
            if (!(fds[1].revents & POLLIN) || !++notice ||
                channel_send(CHANNEL_FD, (struct message){TERM_READY,notice,0,0}))
                return -1;
            notified = 1;
        }
    }
}

int terminal_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    (void)state;
    if (m.op == CONFIGURE) {
        term_resize(&screen, s->width, s->height);
        struct winsize size = {screen.rows, screen.cols, s->width, s->height};
        if (master < 0 ? start_shell(&size) : ioctl(master, TIOCSWINSZ, &size))
            return -1;
    } else if (m.op == TERM_READ && notified && m.x == notice && !m.y) {
        unsigned char buf[8192];
        ssize_t n = read(master, buf, sizeof buf);
        if (n <= 0)
            return -1;
        term_feed(&screen, buf, (size_t)n);
        notified = 0;
    } else if (m.op == TERM_SCROLL && m.x <= 1 && !m.y) {
        term_scroll(&screen, m.x);
    } else if (m.op == TERM_KEY && m.x && m.x <= 4) {
        screen.offset = 0;
        if (write(master, &m.y, m.x) != (ssize_t)m.x)
            return -1;
    } else if (m.op != PRESS)
        return -1;
    term_draw(&screen, s);
    return 0;
}
