/* G4b, dedicated QEMU graphics image. The parent owns the VT, never the
 * evdev grabs. During login the prompt shares the renderer's grabs. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <unistd.h>

#include "desktop.h"
#include "channel.h"
#include "fb.h"
#include "ui.h"
#include "terminal.h"
#include "viewer.h"
#include "greeter.h"

/* Linux x86_64 evdev and vt_ioctl(4), D-006. */
struct vt_mode {
    unsigned char mode, wait;
    short release, acquire, force;
};
struct vt_state { unsigned short active, signal, state; };
_Static_assert(sizeof(struct event) == 24 && sizeof(struct vt_mode) == 8, "seat ABI");
enum {
    VT_GETMODE = 0x5601, VT_SETMODE = 0x5602, VT_GETSTATE = 0x5603,
    VT_RELDISP = 0x5605, VT_ACTIVATE = 0x5606, VT_WAITACTIVE = 0x5607,
    EVIOCGRAB = 0x40044590, SWITCH = 2
};

static int device(int mouse)
{
    for (int i = 0; i < 32; i++) {
        char path[32];
        unsigned char keys[64] = {0}, axes[4] = {0};
        if (snprintf(path, sizeof path, "/dev/input/event%d", i) < 0)
            return -1;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) {
            if (errno == ENOENT)
                continue;
            return -1;
        }
        /* EVIOCGBIT(EV_KEY,64), EVIOCGBIT(EV_REL,4). */
        if (ioctl(fd, 0x80404521UL, keys) >= 0 &&
            (mouse ? (keys[272/8] & 1) && ioctl(fd, 0x80044522UL, axes) >= 0 &&
                     (axes[0] & 3) == 3 : (keys[0] & 2) && (keys[60/8] & 16))) {
            if (ioctl_int(fd, EVIOCGRAB, 1) == 0)
                return fd;
            (void)close(fd);
            return -1;
        }
        if (close(fd) < 0)
            return -1;
    }
    errno = ENODEV;
    return -1;
}

/* USB enumeration and module probes can finish after the Live shell starts.
 * Both devices share one wait budget. Stop if the supervisor goes away. */
static int input_device(int mouse, int parent, int *retries)
{
    struct pollfd supervisor = {parent, POLLIN, 0};
    for (;;) {
        int fd = device(mouse);
        if (fd >= 0 || errno != ENODEV)
            return fd;
        if (!*retries) {
            (void)fprintf(stderr, "slopgfx: no compatible %s found\n",
                          mouse ? "relative mouse" : "keyboard");
            errno = ENODEV;
            return -1;
        }
        (*retries)--;
        int ready = poll(&supervisor, 1, 100);
        if (ready > 0)
            errno = EPIPE;
        if (ready != 0)
            return -1;
    }
}

static void disconnect(struct desktop *d, struct peer *peers, unsigned id)
{
    desktop_disconnect(d, id);
    peer_stop(&peers[id-1]);
}

static void request_close(struct desktop *d, struct peer *peers, unsigned id)
{
    int64_t now = milliseconds();
    if (now < 0 || peer_close(&peers[id-1], now))
        disconnect(d, peers, id);
}

static void toggle_window(struct desktop *d, struct peer *peers, unsigned id)
{
    struct peer *p = &peers[id-1];
    if (peer_resizing(p) || p->close_by)
        return;
    desktop_toggle(d);
    if (d->resize_id && peer_resize(p, d->resize_w, d->resize_h))
        disconnect(d, peers, id);
}

/* After CLOSE, wait for exit rather than treating socket hangup as a
 * reason to kill a child that may still be cleaning up. */
static int close_timeout(struct desktop *d, struct peer *peers)
{
    int timeout = -1;
    for (unsigned i = 0; i < WINDOWS; i++) {
        struct peer *p = &peers[i];
        if (!p->close_by)
            continue;
        if (peer_closing(p)) {
            int status;
            pid_t pid;
            do {
                pid = waitpid(p->pid, &status, WNOHANG);
            } while (pid < 0 && errno == EINTR);
            if (pid == p->pid || (pid < 0 && errno == ECHILD)) {
                p->pid = 0;
                disconnect(d, peers, i+1);
                continue;
            }
        }
        int64_t now = milliseconds();
        if (now < 0 || now >= p->close_by)
            disconnect(d, peers, i+1);
        else if (timeout < 0 || p->close_by - now < timeout)
            timeout = (int)(p->close_by - now);
    }
    return timeout;
}

static void start_app(struct desktop *d, struct peer *peers, struct automation *ui,
                      const struct application *app)
{
    for (unsigned i = 0; i < WINDOWS; i++) {
        if (peers[i].fd >= 0)
            continue;
        /* A disconnect and a launch may share a poll turn. Never carry a
         * script's authority over to a replacement in the same slot. */
        if (ui->target == &peers[i])
            ui_revoke(ui);
        if (!peer_start(&peers[i], app, -1)) {
            if (!desktop_open(d, i+1, app, CASCADE))
                return;
            peer_stop(&peers[i]);
        }
        d->launch_failed = 1;
        break;
    }
    d->menu = 1;
    panel_draw(d);
    (void)fputs("slopgfx: cannot open window\n", stderr);
}

static int interact(struct desktop *d, int parent, int keyboard, int mouse,
                    struct peer peers[WINDOWS], struct automation *ui, const struct session *session)
{
    sigset_t mask;
    if (sigemptyset(&mask) || sigaddset(&mask, SIGCHLD))
        return 1;
    int children = signalfd(-1, &mask, SFD_CLOEXEC);
    if (children < 0)
        return 1;
    enum { CHILDREN = 3, SCRIPT, FLIP, CLIENTS };
    struct pollfd fds[CLIENTS+WINDOWS] = {
        {parent,POLLIN,0}, {keyboard,POLLIN,0}, {mouse,POLLIN,0},
        {children,POLLIN,0}, {-1,POLLIN,0}, {-1,POLLIN,0}};
    int dropped = 0, alt = 0;
    unsigned mods = 0;
    int showing = 0;
    if (printf("slopgfx: desktop ready renderer=%d\nslopgfx: clients=%d",
               (int)getpid(), (int)peers[0].pid) < 0 ||
        (peers[1].fd >= 0 && printf(",%d", (int)peers[1].pid) < 0) ||
        putchar('\n') < 0 || fflush(stdout) != 0 || ui_start(ui, session, peers))
        return 1;
    for (;;) {
        int timeout = close_timeout(d, peers);
        int next = ui_step(ui, fds[SCRIPT].revents, milliseconds());
        if (showing != (ui->fd >= 0)) {
            showing = ui->fd >= 0;
            desktop_grant(d, showing ? session->target : 0, session->invoke);
        }
        fds[SCRIPT].revents = 0;
        if (next >= 0 && (timeout < 0 || next < timeout))
            timeout = next;
        fds[SCRIPT].fd = ui->fd;
        fds[SCRIPT].events = ui->request.op ? 0 : POLLIN;
        struct kms *k = d->kms;
        if (k && !k->pending &&
            (d->scene.pending || d->old_x != d->x || d->old_y != d->y)) {
            unsigned n = d->scene.pending;
            desktop_compose(d);
            desktop_scanout(d, n, k->next, k->buffers[k->next]);
            if (kms_submit(k)) {
                if (k->serial || kms_close(k))
                    return 1;
                if (puts("slopgfx: flip unavailable; fallback fbdev (unsynchronised)") < 0 ||
                    fflush(stdout))
                    return 1;
                d->kms = k = NULL;
                scene_damage(&d->scene, (struct region){0,0,d->display.width,d->display.height});
            }
        }
        if (!k)
            desktop_present(d);
        fds[FLIP].fd = k && k->pending ? k->fd : -1;
        if (fds[FLIP].fd >= 0) {
            int64_t now = milliseconds();
            if (now < 0 || now >= k->deadline)
                return 1;
            if (timeout < 0 || k->deadline-now < timeout)
                timeout = (int)(k->deadline-now);
        }
        for (unsigned i = 0; i < WINDOWS; i++)
            fds[CLIENTS+i] = (struct pollfd){peer_closing(&peers[i]) ? -1 : peers[i].fd, POLLIN, 0};
        if (poll(fds, CLIENTS+WINDOWS, timeout) < 0) {
            if (errno == EINTR) {
                fds[SCRIPT].revents = 0;
                continue;
            }
            return 1;
        }
        if (fds[0].revents)
            return 1;
        if (fds[FLIP].revents) {
            if (!k || fds[FLIP].revents != POLLIN || kms_complete(k))
                return 1;
            if (k->serial == 1 &&
                (puts("slopgfx: KMS flip event received") < 0 || fflush(stdout)))
                return 1;
        }
        if (fds[CHILDREN].revents) {
            struct signalfd_siginfo info;
            if (fds[CHILDREN].revents != POLLIN || read(children, &info, sizeof info) != sizeof info)
                return 1;
        }
        /* At most one packet per client per turn, even under a flood. */
        for (unsigned i = 0; i < WINDOWS; i++) {
            short events = fds[CLIENTS+i].revents;
            if (events && (events != POLLIN || peer_dispatch(&peers[i], d, i+1)))
                disconnect(d, peers, i+1);
        }
        for (int i = 1; i <= 2; i++) {
            if (!fds[i].revents)
                continue;
            if (fds[i].revents != POLLIN)
                return 1;
            struct event batch[64];
            ssize_t n = read(fds[i].fd, batch, sizeof batch);
            if (n < 0 && (errno == EINTR || errno == EAGAIN))
                continue;
            if (n <= 0 || (size_t)n % sizeof batch[0])
                return 1;
            for (size_t j = 0; j < (size_t)n / sizeof batch[0]; j++) {
                struct event e = batch[j];
                if (i == 2) {
                    desktop_mouse(d, e.type, e.code, e.value);
                    if (d->resize_id &&
                        peer_resize(&peers[d->resize_id-1], d->resize_w, d->resize_h))
                        disconnect(d, peers, d->resize_id);
                    if (d->toggle_id)
                        toggle_window(d, peers, d->toggle_id);
                    if (d->close_id)
                        request_close(d, peers, d->close_id);
                    if (d->pressed &&
                        peer_press(&peers[d->pressed-1], d->local_x, d->local_y))
                        disconnect(d, peers, d->pressed);
                } else if (!e.type && (e.code == 3 || !e.code)) {
                    dropped = e.code == 3;
                    if (dropped) {
                        alt = 0;
                        mods = 0;
                    }
                } else if (!dropped && e.type == 1 && e.code == 56) {
                    alt = e.value != 0;
                } else if (!dropped && e.type == 1 &&
                           (e.code == 42 || e.code == 54 || e.code == 29 ||
                            e.code == 97 || e.code == 100)) {
                    unsigned bit = e.code == 42 ? LEFT_SHIFT : e.code == 54 ? RIGHT_SHIFT :
                                   e.code == 29 ? LEFT_CTRL : e.code == 97 ? RIGHT_CTRL : ALTGR;
                    mods = e.value ? mods | bit : mods & ~bit;
                } else if (!dropped && e.type == 1 && (e.value == 1 || e.value == 2)) {
                    if (e.value == 1 && e.code == 60)
                        return session->live ? 0 : SWITCH;
                    if (e.value == 1 && e.code == 66)
                        ui_revoke(ui);
                    if (e.value == 2 && d->menu)
                        continue;
                    if (e.value == 1 && panel_key(d, e.code))
                        goto action;
                    unsigned focus = desktop_focus(d);
                    if (e.value == 2 && focus && peers[focus-1].pad &&
                        e.code == 31 && (mods & CTRL_MASK))
                        continue;
                    if (!alt && focus && (peers[focus-1].terminal || peers[focus-1].fields ||
                        peers[focus-1].files ||
                        (peers[focus-1].counter && e.value == 1 && !(mods & (CTRL_MASK|ALTGR)))) &&
                        peer_key(&peers[focus-1], e.code, mods))
                        disconnect(d, peers, focus);
                    if (e.value == 2)
                        continue;
                    if (e.code == 1)
                        return 0;
                    if (alt && e.code == 20 && !d->grab)
                        start_app(d, peers, ui, app_find("terminal"));
                    if (alt && e.code == 67)
                        desktop_minimise(d);
                    if (alt && e.code >= 2 && e.code < 2+WINDOWS)
                        desktop_task(d, e.code-1);
                    if (alt && e.code == 15)
                        desktop_cycle(d);
                    unsigned id = desktop_focus(d);
                    if (alt && e.code == 62 && id)
                        request_close(d, peers, id);
                    if (alt && e.code == 68 && id)
                        toggle_window(d, peers, id);
                    if (!alt && e.code == 28 && id && !peers[id-1].terminal &&
                        peer_activate(&peers[id-1]))
                        disconnect(d, peers, id);
                }
action:
                if (d->action) {
                    unsigned row = d->action;
                    d->action = 0;
                    if (row == MENU_EXIT)
                        return 0;
                    if (row == MENU_VT)
                        return session->live ? 0 : SWITCH;
                    if (row <= APP_COUNT)
                        start_app(d, peers, ui, &catalogue[row-1]);
                }
            }
        }
    }
}

/* Only called in the child. _exit closes the mapped framebuffer and grabs. */
/* Poll even on a late frame so loss of the supervisor cannot go unnoticed. */
int bench_cancelled(int parent, int keyboard, int ms)
{
    struct pollfd fds[] = {{parent, POLLIN, 0}, {keyboard, POLLIN, 0}};
    if (poll(fds, 2, ms) < 0 || fds[0].revents)
        return 1;
    if (!fds[1].revents)
        return 0;
    struct event batch[64];
    ssize_t n = read(keyboard, batch, sizeof batch);
    if (n <= 0 || (size_t)n % sizeof batch[0])
        return 1;
    for (size_t i = 0; i < (size_t)n / sizeof batch[0]; i++)
        if (batch[i].type == 1 && batch[i].value == 1 &&
            (batch[i].code == 1 || batch[i].code == 60))
            return 1;
    return 0;
}

static int view_image(int parent, int keyboard, struct gfx_surface *s,
                      const struct gfx_image *image)
{
    struct viewer v;
    if (viewer_init(&v, s, image) || viewer_draw(&v))
        return 1;
    (void)printf("slopgfx: viewer ready %ux%u renderer=%d\n",
                 image->width, image->height, getpid());
    (void)fflush(stdout);
    enum viewer_action action = VIEW_IGNORE;
    for (;;) {
        struct pollfd fds[] = {{parent, POLLIN, 0}, {keyboard, POLLIN, 0}};
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        if (fds[0].revents || fds[1].revents != POLLIN)
            return 1;
        struct event batch[64];
        ssize_t n = read(keyboard, batch, sizeof batch);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (n <= 0 || (size_t)n % sizeof batch[0])
            return 1;
        int redraw = 0;
        for (size_t i = 0; i < (size_t)n / sizeof batch[0]; i++) {
            struct event e = batch[i];
            action = viewer_event(action, e.type, e.code, e.value);
            if (action == VIEW_EXIT)
                return 0;
            if (action == VIEW_SWITCH)
                return SWITCH;
            if (action == VIEW_KEY)
                redraw |= viewer_key(&v, e.code);
        }
        if (redraw && viewer_draw(&v))
            return 1;
    }
}

/* Nonblocking evdev. Fail closed if continuous input prevents a clean boundary. */
static int drain_input(int fd)
{
    struct event batch[64];
    for (unsigned i = 0; i < 128; i++) {
        ssize_t n = read(fd, batch, sizeof batch);
        if (n < 0 && errno == EAGAIN)
            return 0;
        if (n <= 0 || (size_t)n % sizeof batch[0])
            return -1;
    }
    return -1;
}

static int renderer(int parent, int lifetime, const struct session *session)
{
    struct fbdev fb;
    struct desktop d;
    /* Only the supervisor stays in the launching shell's terminal session. */
    if (setsid() < 0)
        return 1;
    int retries = session->live ? 40 : 0;
    int keyboard = input_device(0, parent, &retries);
    if (keyboard < 0)
        return 1;
    int mouse = session->viewer ? -1 : input_device(1, parent, &retries);
    if ((!session->viewer && mouse < 0) || fbdev_open(&fb, "/dev/fb0") < 0)
        return 1;
    struct gfx_surface s = fb.surface;
    if (s.red.offset != 16 || s.green.offset != 8 || s.blue.offset || s.stride % 4 ||
        s.width < 640 || s.height < 480 || s.width > 4096 || s.height > 2160) {
        errno = EOPNOTSUPP;
        return 1;
    }
    struct plane p = {fb.map, fb.map_length/4, s.width, s.height, s.stride/4};
    struct kms kms = {.fd = -1};
    if (session->kms && kms_open(&kms, p.width, p.height)) {
        int error = errno;
        if (kms_close(&kms))
            return 1;
        (void)printf("slopgfx: KMS unavailable errno=%d; fallback fbdev (unsynchronised)\n", error);
    }
    if (session->login) {
        int result = greeter_login(&s, keyboard, parent);
        if (result)
            return result;
        if (close(lifetime) || drain_input(mouse) || drain_input(keyboard))
            return LOGIN_FAILED;
    } else if (setgroups(0, NULL) || setgid(65534) || setuid(65534))
        return 1;
    if (session->viewer)
        return view_image(parent, keyboard, &s, session->viewer);
    if (desktop_init(&d, p, session) < 0)
        return 1;
    d.kms = kms.fd >= 0 ? &kms : NULL;
    struct peer peers[WINDOWS] = {0};
    for (unsigned i = 0; i < WINDOWS; i++)
        peers[i].fd = -1;
    int grant[2] = {-1,-1};
    if (session->invoke && pipe2(grant, O_CLOEXEC))
        return 1;
    struct automation ui = {.fd = -1, .writer = grant[1]};
    int result = 1;
    if (!peer_start(&peers[0], session->apps[0], session->target == 1 ? grant[0] : -1) &&
        (!session->apps[1] || !peer_start(&peers[1], session->apps[1],
                                         session->target == 2 ? grant[0] : -1)))
        result = session->benchmark ? desktop_bench(&d, peers, parent, keyboard) :
                 interact(&d, parent, keyboard, mouse, peers, &ui, session);
    ui_stop(&ui);
    if (grant[0] >= 0)
        (void)close(grant[0]);
    for (unsigned i = 0; i < WINDOWS; i++)
        peer_stop(&peers[i]);
    if (kms_close(&kms))
        result = 1;
    desktop_destroy(&d);
    return result;
}

static int supervise(int tty, int signals, int *release, const struct session *session)
{
    int pipefd[2], status;
    if (pipe2(pipefd, O_CLOEXEC) < 0)
        return 1;
    /* Only the renderer and prompt inherit this writer. Even if the renderer
     * dies between fork and PR_SET_PDEATHSIG, wait for the prompt's EOF. */
    int lifetime[2] = {-1, -1};
    const int login = session->login;
    if (login && pipe2(lifetime, O_CLOEXEC)) {
        (void)close(pipefd[0]);
        (void)close(pipefd[1]);
        return 1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (login) {
            (void)close(lifetime[0]);
            (void)close(lifetime[1]);
        }
        (void)close(pipefd[0]);
        (void)close(pipefd[1]);
        return 1;
    }
    if (!pid) {
        if (close(tty) || close(signals) || close(pipefd[1]) ||
            (login && close(lifetime[0])))
            _exit(1);
        int result = renderer(pipefd[0], lifetime[1], session);
        if (result == 1 && !session->benchmark)
            (void)fprintf(stderr, "slopgfx: renderer: %s\n", strerror(errno));
        _exit(result);
    }
    (void)close(pipefd[0]);
    if (login)
        (void)close(lifetime[1]);
    struct signalfd_siginfo info;
    ssize_t n;
    do {
        n = read(signals, &info, sizeof info);
    } while (n < 0 && errno == EINTR);
    (void)close(pipefd[1]);
    int sig = n == sizeof info ? (int)info.ssi_signo : 0;
    *release = sig == SIGUSR1;
    int failed = 0;
    if ((sig != SIGCHLD || info.ssi_code == 5 /* CLD_STOPPED */) &&
        kill(pid, SIGKILL) < 0 && errno != ESRCH)
        failed = 1;
    while (!failed && waitpid(pid, &status, 0) < 0)
        failed = errno != EINTR;
    if (login) {
        char unused;
        do {
            n = read(lifetime[0], &unused, 1);
        } while (n < 0 && errno == EINTR);
        if (close(lifetime[0]) || n != 0)
            return 1;
    }
    if (failed)
        return 1;
    if (sig != SIGCHLD)
        return *release ? session->benchmark : sig ? 128 + sig : 1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

int desktop_session(const struct session *session)
{
    sigset_t mask;
    int tty = open("/dev/tty1", O_RDWR | O_CLOEXEC | O_NOCTTY);
    struct vt_mode saved, managed = {1, 0, SIGUSR1, SIGUSR2, 0};
    struct vt_state state;
    int mode, release = 0, result = 1;
    if (tty < 0 || ioctl(tty, VT_GETSTATE, &state) || state.active != 1 ||
        ioctl(tty, VT_GETMODE, &saved) || saved.mode ||
        ioctl(tty, KDGETMODE, &mode) || mode != KD_TEXT ||
        sigemptyset(&mask) || sigaddset(&mask, SIGCHLD) ||
        sigaddset(&mask, SIGUSR1) || sigaddset(&mask, SIGUSR2) ||
        sigaddset(&mask, SIGINT) || sigaddset(&mask, SIGTERM) ||
        sigaddset(&mask, SIGTSTP) ||
        sigaddset(&mask, SIGHUP) || sigaddset(&mask, SIGQUIT) ||
        sigprocmask(SIG_BLOCK, &mask, NULL))
        goto failed;
    int signals = signalfd(-1, &mask, SFD_CLOEXEC);
    if (signals < 0 || ioctl(tty, VT_SETMODE, &managed))
        goto failed;
    if (!ioctl(tty, VT_GETSTATE, &state) && state.active == 1 &&
        !ioctl_int(tty, KDSETMODE, KD_GRAPHICS))
        result = supervise(tty, signals, &release, session);
    if (ioctl_int(tty, KDSETMODE, KD_TEXT))
        result = 1;
    if (release && ioctl_int(tty, VT_RELDISP, 1))
        result = 1;
    if (ioctl(tty, VT_SETMODE, &saved))
        result = 1;
    if (session->login && result == LOGIN_CANCELLED)
        return 0;
    if (session->login && (result == LOGIN_DENIED || result == LOGIN_FAILED)) {
        (void)fputs(result == LOGIN_DENIED ? "slopgfx: Login incorrect\n" :
                    "slopgfx: login failed\n", stderr);
        return 1;
    }
    if (result == SWITCH) {
        if (ioctl_int(tty, VT_ACTIVATE, 2) || ioctl_int(tty, VT_WAITACTIVE, 2))
            goto failed;
        (void)puts("slopgfx: switched to tty2");
        return 0;
    }
    if (result != 1)
        return result;
failed:
    if (session->viewer) {
        (void)fputs("slopgfx: viewer requires free active tty1, keyboard and XRGB fb0 (640x480 to 4096x2160)\n",
                    stderr);
        return 1;
    }
    (void)fputs("slopgfx: desktop requires free active tty1, keyboard, mouse and XRGB fb0 (640x480 to 4096x2160)\n",
                stderr);
    return 1;
}
