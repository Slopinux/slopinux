/* A single script and one selected Counter, with no public endpoint. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ui.h"
#include "widgets.h"

_Static_assert(UI_PRESS_LANGUAGE-UI_PRESS+1 == COUNTER_ACTIONS &&
               INVOKE_LANGUAGE-INVOKE+1 == COUNTER_ACTIONS, "button operation ranges");

static void script(int fd, char *source)
{
    char *args[] = {"slopsh", "-c", source, NULL};
    char *env[] = {"PATH=/bin", NULL};
    sigset_t empty;
    int input = open("/dev/null", O_RDONLY | O_CLOEXEC);
    int copy = fcntl(fd, F_DUPFD_CLOEXEC, UI_FD+1);
    if (input < 0 || copy < 0)
        _exit(126);
    int in = dup2(input, 0);
    if (in < 0)
        _exit(126);
    int channel = dup2(copy, UI_FD);
    int status = 126;
    if (channel >= 0) {
        if (!close_range(3, UI_FD-1, 0) && !close_range(UI_FD+1, UINT32_MAX, 0) &&
            !sigemptyset(&empty) && !sigprocmask(SIG_SETMASK, &empty, NULL) &&
            !prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) &&
            !prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0)) {
            execve("/bin/slopsh", args, env);
            status = 127;
        }
        (void)close(channel);
    }
    (void)close(in);
    _exit(status);
}

int ui_start(struct automation *ui, const struct session *session, struct peer peers[2])
{
    if (!session->script)
        return 0;
    int pair[2];
    int64_t now = milliseconds();
    if (now < 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair))
        return -1;
    ui->fd = pair[0];
    ui->expires = now + 30000;
    ui->target = &peers[session->target-1];
    ui->pid = fork();
    if (!ui->pid)
        script(pair[1], session->script);
    (void)close(pair[1]);
    return ui->pid < 0 ? -1 : 0;
}

void ui_revoke(struct automation *ui)
{
    if (ui->writer >= 0)
        (void)close(ui->writer);
    if (ui->fd >= 0)
        (void)close(ui->fd);
    ui->writer = ui->fd = -1;
}

void ui_stop(struct automation *ui)
{
    ui_revoke(ui);
    if (ui->pid > 0 && (!kill(ui->pid, SIGKILL) || errno == ESRCH)) {
        while (waitpid(ui->pid, NULL, 0) < 0 && errno == EINTR)
            continue;
    }
}

static void reply(struct automation *ui, unsigned op)
{
    struct peer *p = ui->target;
    struct message response = {op, ui->request.serial, p->front_serial, p->snapshot};
    ui->request.op = ui->sent = 0;
    if (channel_write(ui->fd, response,
                      op == UI_PAD || op == UI_PAD_READ || op == UI_FIELDS || op == UI_FIELDS_READ ||
                      op == UI_FILES || op == UI_FILES_READ ? &p->text : NULL))
        ui_revoke(ui);
}

static void progress(struct automation *ui, int64_t now)
{
    struct message m = ui->request;
    struct peer *p = ui->target;
    if (now >= ui->deadline) {
        reply(ui, ui->sent ? UI_UNKNOWN : UI_TIMEOUT);
        return;
    }
    if (!p->front_serial)
        return;
    int setting = m.op == UI_SET_FIRST || m.op == UI_SET_LAST || m.op == UI_PAD_SET;
    int browsing = m.op == UI_PATH || m.op == UI_SELECT;
    int toolbar = m.op == UI_UP || m.op == UI_REFRESH;
    if (p->files && m.op == UI_INSPECT) {
        reply(ui, ui->writer < 0 ? UI_FILES_READ : UI_FILES);
        return;
    }
    if (p->pad && m.op == UI_INSPECT) {
        reply(ui, ui->writer < 0 ? UI_PAD_READ : UI_PAD);
        return;
    }
    if (p->fields && m.op == UI_INSPECT) {
        reply(ui, ui->writer < 0 ? UI_FIELDS_READ : UI_FIELDS);
        return;
    }
    if (setting != p->fields || (m.op == UI_PAD_SET) != p->pad ||
        (browsing || toolbar) != p->files) {
        reply(ui, UI_DENIED);
        return;
    }
    if (m.op == UI_INSPECT ||
        (m.op == UI_ENABLED && !(p->snapshot & COUNTER_PAUSED)) ||
        (m.op == UI_PAUSED && (p->snapshot & COUNTER_PAUSED)) ||
        (m.op == UI_EQUALS && (p->snapshot & COUNTER_VALUE) == m.x)) {
        reply(ui, m.op == UI_INSPECT && ui->writer < 0 ? UI_READ_ONLY : UI_DONE);
        return;
    }
    if (m.op < UI_PRESS)
        return;
    unsigned action = p->pad ? 0 : browsing ? m.op-UI_PATH :
                      setting ? m.op-UI_SET_FIRST : m.op-UI_PRESS;
    if (ui->sent) {
        if (p->front_serial == ui->sent) {
            if (toolbar || browsing) {
                if (!p->snapshot) {
                    reply(ui, UI_DENIED);
                    return;
                }
                if (toolbar) {
                    reply(ui, UI_DONE);
                    return;
                }
            }
            int match = browsing ? !memcmp(p->text.line[action], ui->text.line[action],
                                            sizeof p->text.line[0]) :
                        setting ? !memcmp(&p->text, &ui->text, sizeof p->text) :
                        p->snapshot == counter_apply(action, ui->before);
            reply(ui, match ? UI_DONE : UI_UNKNOWN);
        }
        return;
    }
    if (ui->writer < 0)
        reply(ui, UI_DENIED);
    else if (p->front_serial != m.x)
        reply(ui, UI_STALE);
    else if (m.op == UI_UP && !p->text.line[0][1])
        reply(ui, UI_DISABLED);
    else if (!setting && !p->files && !counter_button(action, p->snapshot, CLIENT_W).enabled)
        reply(ui, UI_DISABLED);
    else if (!p->waiting && !p->queued && !peer_resizing(p)) {
        /* Never queue an action behind physical input. The client checks
         * the frame generation, deadline and grant again before invoking. */
        struct message invoke = {INVOKE+action, p->serial+1, m.x, (uint32_t)ui->deadline};
        if (toolbar)
            invoke.op = m.op == UI_UP ? FILES_UP : FILES_REFRESH;
        if (browsing)
            invoke.op = FILES_PATH+action;
        if (setting) {
            invoke.op = FIELD_SET_FIRST+action;
            memcpy(ui->text.line[1-action], p->text.line[1-action], sizeof ui->text.line[0]);
        }
        if (!invoke.serial || channel_write(p->fd, invoke, setting || browsing ? &ui->text : NULL)) {
            reply(ui, UI_DENIED);
            return;
        }
        ui->before = p->snapshot;
        ui->sent = p->serial = invoke.serial;
        p->waiting = 1;
    }
}

/* Run once per poll turn. No polling timer: wake on commits or deadlines. */
int ui_step(struct automation *ui, short events, int64_t now)
{
    if (ui->pid > 0 && waitpid(ui->pid, NULL, WNOHANG) == ui->pid) {
        ui->pid = 0;
        ui_revoke(ui);
    }
    if (ui->fd < 0)
        return -1;
    if (now < 0 || now >= ui->expires || ui->target->fd < 0 ||
        ui->target->close_by || (events && events != POLLIN)) {
        ui_revoke(ui);
        return -1;
    }
    if (events == POLLIN) {
        struct message m;
        if (ui->request.op || channel_receive(ui->fd, &m, MSG_DONTWAIT, &ui->text) ||
            ((m.op < UI_INSPECT || m.op > UI_PRESS_LANGUAGE) &&
             m.op != UI_SET_FIRST && m.op != UI_SET_LAST && m.op != UI_PAD_SET &&
             m.op != UI_PATH && m.op != UI_SELECT &&
             m.op != UI_UP && m.op != UI_REFRESH) || !m.y || m.y > 10000 ||
            (m.op == UI_EQUALS && m.x > COUNTER_VALUE) ||
            (m.op >= UI_PRESS && !m.x) ||
            ((m.op == UI_INSPECT || m.op == UI_ENABLED || m.op == UI_PAUSED) && m.x)) {
            ui_revoke(ui);
            return -1;
        }
        ui->request = m;
        ui->deadline = now + m.y;
        if (ui->deadline > ui->expires)
            ui->deadline = ui->expires;
    }
    if (ui->request.op)
        progress(ui, now);
    return ui->fd < 0 ? -1 : (int)((ui->request.op ? ui->deadline : ui->expires) - now);
}
