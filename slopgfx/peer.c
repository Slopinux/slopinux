/* The compositor creates the channel and decides the slot size. No listening
 * socket, filesystem rendezvous or client-supplied mapping lengths. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "app.h"
#include "desktop.h"
#include "terminal.h"
#include "fields.h"
#include "pad.h"

static void launch(int connection, int slot, const struct application *app, int grant)
{
    char *args[] = {"slopgfx", app->name, NULL};
    char *env[] = {NULL};
    sigset_t empty;
    if (sigemptyset(&empty) || sigprocmask(SIG_SETMASK, &empty, NULL))
        _exit(126);
    /* Move sources above the target range before overwriting any of them. */
    int a = fcntl(connection, F_DUPFD_CLOEXEC, 6);
    int b = fcntl(slot, F_DUPFD_CLOEXEC, 6);
    int c = grant < 0 ? -1 : fcntl(grant, F_DUPFD_CLOEXEC, 6);
    if (a < 0 || b < 0 || (grant >= 0 && c < 0))
        _exit(126);
    int channel = dup2(a, CHANNEL_FD);
    if (channel < 0)
        _exit(126);
    int buffer = dup2(b, SLOT_FD);
    if (buffer >= 0) {
        int permit = grant < 0 ? -1 : dup2(c, GRANT_FD);
        if ((grant < 0 || permit >= 0) && !close_range(0, 2, 0) &&
            !close_range(grant < 0 ? 5 : 6, UINT32_MAX, 0) &&
            !prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) &&
            !prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0))
            execve("/bin/slopgfx", args, env);
        if (permit >= 0)
            (void)close(permit);
        (void)close(buffer);
    }
    (void)close(channel);
    _exit(127);
}

int peer_start(struct peer *p, const struct application *app, int grant)
{
    int sock[2];
    int fd = memfd_create("display", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, POOL_BYTES) ||
        fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL))
        goto failed;
    uint32_t *pixels = mmap(NULL, POOL_BYTES, PROT_READ, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED)
        goto failed;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sock))
        goto unmap;
    pid_t pid = fork();
    if (!pid)
        launch(sock[1], fd, app, grant);
    (void)close(sock[1]);
    if (pid < 0) {
        (void)close(sock[0]);
        goto unmap;
    }
    (void)close(fd);
    *p = (struct peer){.pid = pid, .fd = sock[0], .counter = app->frame == counter_frame,
                       .terminal = app->frame == terminal_frame,
                       .fields = app->frame == fields_frame || app->frame == pad_frame,
                       .pad = app->frame == pad_frame,
                       .files = app->frame == files_frame,
                       .pixels = {pixels, pixels + MAX_W*MAX_H}};
    return 0;
unmap:
    (void)munmap(pixels, POOL_BYTES);
failed:
    (void)close(fd);
    return -1;
}

void peer_stop(struct peer *p)
{
    if (p->fd < 0)
        return;
    (void)close(p->fd);
    (void)munmap((void *)p->pixels[0], POOL_BYTES);
    /* Only unreaped children created above, including a stopped client. */
    if (p->pid > 0 && (!kill(p->pid, SIGKILL) || errno == ESRCH)) {
        while (waitpid(p->pid, NULL, 0) < 0 && errno == EINTR)
            continue;
    }
    *p = (struct peer){.fd = -1};
}

int peer_closing(const struct peer *p)
{
    return p->close_by && p->serial && !p->waiting;
}

static int next_request(struct peer *p)
{
    if (!p->serial || p->waiting)
        return 0;
    struct message m;
    if (p->queued)
        m = p->queue[0];
    else if (p->close_by)
        m = (struct message){CLOSE,0,0,0};
    else if (p->width != p->wanted_w || p->height != p->wanted_h)
        m = (struct message){CONFIGURE,0,p->wanted_w,p->wanted_h};
    else if (p->readable)
        m = (struct message){TERM_READ,0,p->notice,0};
    else
        return 0;
    m.serial = ++p->serial;
    struct field_text paste;
    if (p->fields && m.op == FIELD_KEY && (m.y & CTRL_MASK) &&
        (m.x == 45 || m.x == 46 || m.x == 47)) {
        /* Recheck focus after queued input. Never deliver a later clipboard
         * to a background client, or delete a selection on a skipped cut. */
        if (!p->owner || (m.x != 46 && desktop_focus(p->owner) != p->window)) {
            m.x = m.y = 0;
        } else if (m.x == 47) {
            paste = (struct field_text){0};
            memcpy(paste.line[0], p->owner->clipboard, sizeof paste.line[0]);
            m = (struct message){FIELD_PASTE, m.serial, 0, 0};
        } else if (fields_copy(&p->text, p->selection, p->owner->clipboard))
            return -1;
    }
    /* The final queued copy or cut is complete on the compositor. No client
     * round trip is needed to update its private clipboard before exit. */
    if (p->close_by && p->queued == 1) {
        p->queued = 0;
        m = (struct message){CLOSE,m.serial,0,0};
    }
    if (!m.serial || channel_write(p->fd, m, m.op == FIELD_PASTE ? &paste : NULL))
        return -1;
    if (m.op == CLOSE)
        return 0;
    if (m.op == TERM_READ) {
        p->readable = 0;
    } else if (m.op == CONFIGURE) {
        p->configuring = 1;
        p->width = m.x;
        p->height = m.y;
    } else {
        p->queued--;
        memmove(p->queue, p->queue+1, p->queued * sizeof m);
    }
    p->waiting = 1;
    return 0;
}

int peer_resize(struct peer *p, unsigned width, unsigned height)
{
    if (width < CLIENT_W || height < CLIENT_H || width > MAX_W || height > MAX_H)
        return -1;
    if (p->close_by)
        return 0;
    p->wanted_w = width;
    p->wanted_h = height;
    return next_request(p);
}

int peer_close(struct peer *p, int64_t now)
{
    if (p->close_by)
        return 0;
    p->close_by = now + 1000;
    /* Earlier edits can change the selection. Keep the prefix through
     * the last Ctrl+C or Ctrl+X, dropping later input as on ordinary close. */
    while (p->queued) {
        struct message m = p->queue[p->queued-1];
        if (p->fields && m.op == FIELD_KEY && (m.x == 45 || m.x == 46) &&
            (m.y & CTRL_MASK))
            break;
        p->queued--;
    }
    return next_request(p);
}

int peer_resizing(const struct peer *p)
{
    return p->configuring || p->wanted_w != p->width || p->wanted_h != p->height;
}

static int enqueue(struct peer *p, struct message m)
{
    /* Enter reaches fields as a coordinate-free ACTIVATE. */
    if (p->close_by || (peer_resizing(p) && m.op != TERM_KEY && m.op != FIELD_KEY &&
                        !(p->fields && m.op == ACTIVATE)))
        return 0;
    if (p->queued == sizeof p->queue / sizeof p->queue[0])
        return 0; /* Drop only the new input; a slow frame is not a peer error. */
    p->queue[p->queued++] = m;
    return next_request(p);
}

int peer_press(struct peer *p, unsigned x, unsigned y)
{
    /* No client coordinates before HELLO or while a resize is in flight. */
    if (!p->serial || p->configuring)
        return 0;
    if (x >= p->width || y >= p->height)
        return -1;
    return enqueue(p, (struct message){PRESS, 0, x, y});
}

int peer_activate(struct peer *p)
{
    return enqueue(p, (struct message){ACTIVATE, 0, 0, 0});
}

int peer_key(struct peer *p, unsigned code, unsigned mods)
{
    if (p->files && (code == 14 || code == 63 || (code >= 102 && code <= 109)))
        return enqueue(p, (struct message){FIELD_KEY,0,code,0});
    if (p->fields && code != 28 && (code == 15 || code == 14 ||
        (code >= 2 && code <= 57) || (code >= 102 && code <= 111)))
        return enqueue(p, (struct message){FIELD_KEY,0,code,mods});
    if (p->counter && code == 15)
        return enqueue(p, (struct message){BUTTON_TAB,0,!!(mods & SHIFT_MASK),0});
    if (p->counter && code == 57)
        return peer_activate(p);
    if (p->terminal && (mods & SHIFT_MASK) && (code == 104 || code == 109))
        return enqueue(p, (struct message){TERM_SCROLL,0,code == 104,0});
    uint32_t bytes;
    unsigned n = term_key(code, mods, &bytes);
    if (!p->terminal || !n)
        return 0;
    return enqueue(p, (struct message){TERM_KEY,0,n,bytes});
}

int peer_dispatch(struct peer *p, struct desktop *d, unsigned id)
{
    struct message m;
    struct field_text text;
    if (channel_receive(p->fd, &m, MSG_DONTWAIT, p->fields || p->files ? &text : NULL))
        return -1;
    if (!p->serial) {
        if (m.op != HELLO || m.serial != 1 || m.x != 3 || m.y != 3)
            return -1;
        p->serial = 1;
        p->owner = d;
        p->window = id;
        p->waiting = 1;
        p->width = CLIENT_W;
        p->height = CLIENT_H;
        struct window *w = desktop_window(d, id);
        if (p->terminal && w) {
            p->width = w->image.width-4;
            p->height = w->image.height-BAR-2;
        }
        if (!p->wanted_w) {
            p->wanted_w = p->width;
            p->wanted_h = p->height;
        }
        return channel_send(p->fd, (struct message){CONFIGURE, 1, p->width, p->height});
    }
    if (p->terminal && m.op == TERM_READY && p->front_serial &&
        !p->readable && m.serial == p->notice+1 && !m.x && !m.y) {
        p->notice = m.serial;
        p->readable = 1;
        return next_request(p);
    }
    unsigned commit = p->files ? FILES_COMMIT : p->fields ? FIELD_COMMIT : COMMIT;
    if (!p->waiting || m.op != commit || m.serial != p->serial || (p->pad && m.y >> 14) ||
        m.x != p->writable || (p->fields ? fields_copy(&text, m.y, NULL) :
                               p->files ? m.y > 1 : !p->counter && m.y))
        return -1;
    /* A newer drag target supersedes an unlatched configure. Release
     * the old serial without exposing an intermediate window size. */
    if (p->configuring && (p->width != p->wanted_w || p->height != p->wanted_h)) {
        if (channel_send(p->fd, (struct message){RELEASE, m.serial, m.x, 1}))
            return -1;
    } else {
        if (desktop_commit(d, id, p->pixels[m.x], p->width, p->height))
            return -1;
        p->writable ^= 1;
        if (p->front_serial &&
            channel_send(p->fd, (struct message){RELEASE, p->front_serial, p->writable, 0}))
            return -1;
        p->front_serial = m.serial;
        if (p->fields) {
            p->text = text;
            p->selection = m.y;
        } else {
            if (p->files)
                p->text = text;
            p->snapshot = m.y;
        }
    }
    p->configuring = 0;
    p->waiting = 0;
    return next_request(p);
}
