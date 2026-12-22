/* One attempt per process. Passwords and shadow storage never enter the
 * renderer, client IPC, clipboard or SlopUI. Only numeric IDs return. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "greeter.h"
#include "font.h"
#include "terminal.h"
#include "login-policy.h"
#include "slopcrypto.h"

struct identity { uid_t uid; gid_t gid; };

static void draw(struct gfx_surface *s, const char *name, unsigned active,
                 unsigned length, int denied)
{
    unsigned x = s->width/2-200, y = s->height/2-130;
    gfx_fill_rect(s, x, y, 400, 260, 0x192640);
    gfx_fill_rect(s, x, y, 400, 4, denied ? 0xfda4af : 0x76ebce);
    gfx_draw_text(s, &gfx_font_5x7, "Slopinux", x+24, y+20, 0xffffff, 3);
    for (unsigned row = 0; row < 2; row++) {
        unsigned top = y+76+row*72;
        gfx_draw_text(s, &gfx_font_5x7, row ? "Password" : "User", x+24, top-16, 0x93c5fd, 1);
        gfx_fill_rect(s, x+24, top, 352, 36, row == active ? 0x76ebce : 0x64748b);
        gfx_fill_rect(s, x+26, top+2, 348, 32, 0x0b162b);
        if (!row)
            gfx_draw_text(s, &gfx_font_5x7, name, x+34, top+11, 0xffffff, 2);
        else
            for (unsigned i = 0; i < length && i < 27; i++)
                gfx_fill_rect(s, x+36+i*12, top+15, 6, 6, 0xffffff);
    }
    gfx_draw_text(s, &gfx_font_5x7, denied ? "Login incorrect" : "Enter: sign in   Esc: exit",
                  x+24, y+216, denied ? 0xfda4af : 0xffffff, 2);
}

static int prompt(struct gfx_surface *s, int keyboard, int channel, int parent)
{
    char name[28] = {0}, password[AUTH_PASSWORD_MAX+1] = {0};
    unsigned active = 0, shift = 0;
    int result = LOGIN_FAILED;
    gfx_fill(s, 0x0b162b);
    draw(s, name, active, 0, 0);
    for (;;) {
        struct pollfd fds[] = {{keyboard, POLLIN, 0}, {channel, 0, 0}, {parent, POLLIN, 0}};
        struct event e;
        if (poll(fds, 3, -1) != 1 || fds[0].revents != POLLIN ||
            read(keyboard, &e, sizeof e) != sizeof e || (!e.type && e.code == 3))
            break;
        if (e.type != 1)
            continue;
        if (e.code == 42 || e.code == 54) {
            unsigned bit = e.code == 42 ? LEFT_SHIFT : RIGHT_SHIFT;
            shift = e.value ? shift|bit : shift&~bit;
            continue;
        }
        if (e.value != 1)
            continue;
        if (e.code == 1) {
            result = LOGIN_CANCELLED;
            break;
        }
        char *line = active ? password : name;
        size_t n = strlen(line);
        if (e.code == 15) {
            active ^= 1;
            slop_wipe(password, sizeof password);
        } else if (e.code == 28 || e.code == 96) {
            if (active && name[0]) {
                struct passwd account;
                /* Only console login can enforce a mandatory password change. */
                if (login_verify(name, password, &account, NULL)) {
                    if (account.pw_uid && account.pw_uid != 65534 && account.pw_gid &&
                        !strcmp(account.pw_shell, "/bin/slopsh")) {
                        struct identity id = {account.pw_uid, account.pw_gid};
                        return write(channel, &id, sizeof id) == sizeof id ? 0 : 1;
                    }
                    (void)auth_journal_failure(name, "desktop account not permitted");
                }
                draw(s, name, active, 0, 1);
                login_failure_delay();
                return LOGIN_DENIED;
            }
            active = !!name[0];
        } else if (e.code == 14) {
            if (n)
                line[n-1] = 0;
        } else {
            uint32_t c;
            if (term_key(e.code, shift, &c) != 1 || c < 32 || c > 126)
                continue;
            if (n+1 >= (active ? sizeof password : sizeof name)) {
                result = LOGIN_DENIED;
                break;
            }
            line[n] = (char)c;
        }
        draw(s, name, active, strlen(password), 0);
    }
    slop_wipe(password, sizeof password);
    return result;
}

int greeter_login(struct gfx_surface *s, int keyboard, int parent)
{
    int fd[2], status;
    if (pipe2(fd, O_CLOEXEC))
        return LOGIN_FAILED;
    pid_t pid = fork();
    if (!pid) {
        if (close(fd[0]) || prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0))
            _exit(1);
        _exit(prompt(s, keyboard, fd[1], parent));
    }
    if (close(fd[1]) || pid < 0) {
        (void)close(fd[0]);
        return LOGIN_FAILED;
    }
    if (printf("slopgfx: login renderer=%d prompt=%d\n", (int)getpid(), (int)pid) < 0 ||
        fflush(stdout)) {
        (void)close(fd[0]);
        return LOGIN_FAILED;
    }
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) {
            (void)close(fd[0]);
            return LOGIN_FAILED;
        }
    gfx_fill(s, 0x0b162b);
    struct identity id;
    ssize_t got = read(fd[0], &id, sizeof id);
    if (close(fd[0]) || !WIFEXITED(status))
        return LOGIN_FAILED;
    int result = WEXITSTATUS(status);
    if (!got && (result == LOGIN_DENIED || result == LOGIN_CANCELLED))
        return result;
    if (result || got != sizeof id || !id.uid || !id.gid || id.uid == 65534 ||
        auth_drop_privileges(id.uid, id.gid) || chdir("/"))
        return LOGIN_FAILED;
    return 0;
}
