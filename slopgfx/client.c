/* Shared unprivileged client loop. Only the two inherited fds are required. */
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "app.h"
#include "terminal.h"
#include "widgets.h"
#include "fields.h"
#include "pad.h"

static int client_loop(const struct application *app)
{
    struct stat st;
    int seals = fcntl(SLOT_FD, F_GET_SEALS);
    int required = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    if (seals < 0 || (seals & required) != required || fstat(SLOT_FD, &st) ||
        !S_ISREG(st.st_mode) || st.st_size != POOL_BYTES)
        return 1;
    unsigned char *pixels = mmap(NULL, POOL_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, SLOT_FD, 0);
    if (pixels == MAP_FAILED ||
        channel_send(CHANNEL_FD, (struct message){HELLO, 1, 3, 3}))
        return 1;
    struct gfx_surface s = {pixels, CLIENT_W, CLIENT_H, CLIENT_W*4, 32,
                            {16,8}, {8,8}, {0,8}};
    unsigned state = 0, writable = 0;
    unsigned focus = COUNTER_ACTIONS;
    struct fields *editor = app->frame == fields_frame || app->frame == pad_frame ?
                            fields_client() : NULL;
    int files = app->frame == files_frame;
    uint32_t front = 0;
    for (uint32_t serial = 1; serial; serial++) {
        struct message m;
        if (app->frame == terminal_frame) {
            int result = terminal_next();
            if (result)
                return result < 0;
        }
        struct field_text input;
        unsigned applied = 0;
        if (channel_receive(CHANNEL_FD, &m, 0, editor || files ? &input : NULL) || m.serial != serial)
            return 1;
        if (serial == 1 || m.op == CONFIGURE) {
            if (m.op != CONFIGURE || m.x < CLIENT_W || m.x > MAX_W ||
                m.y < CLIENT_H || m.y > MAX_H)
                return 1;
            s.width = m.x;
            s.height = m.y;
            s.stride = m.x*4;
        } else if (editor && m.op == FIELD_PASTE && !m.x && !m.y) {
            memcpy(editor->clip, input.line[0], sizeof editor->clip);
            m = (struct message){FIELD_KEY, serial, 47, LEFT_CTRL};
        } else if (m.op == BUTTON_TAB && app->frame == counter_frame && m.x <= 1 && !m.y) {
            focus = counter_focus(focus, state, m.x);
        } else if ((m.op >= INVOKE && m.op <= INVOKE_LANGUAGE && app->frame == counter_frame) ||
                   (files && (m.op == FILES_PATH || m.op == FILES_SELECT ||
                              m.op == FILES_UP || m.op == FILES_REFRESH)) ||
                   (editor && (m.op == FIELD_SET_FIRST || m.op == FIELD_SET_LAST))) {
            /* The renderer grants only the selected client an open pipe.
             * A stopped client can wake after revocation or the deadline. */
            struct pollfd grant = {GRANT_FD, POLLIN, 0};
            int64_t now = milliseconds();
            uint32_t remaining = m.y - (uint32_t)now;
            unsigned action = m.op-INVOKE;
            if (m.x == front && now >= 0 && remaining && remaining <= 10000 &&
                !poll(&grant, 1, 0)) {
                if (files && (m.op == FILES_UP || m.op == FILES_REFRESH)) {
                    applied = !files_action(m.op);
                } else if (files) {
                    unsigned row = m.op-FILES_PATH;
                    applied = !files_set(row, input.line[row]);
                } else if (editor) {
                    unsigned row = m.op-FIELD_SET_FIRST;
                    fields_set(editor, row, input.line[row]);
                } else if (counter_button(action, state, s.width).enabled)
                    m = (struct message){ACTIVATE, serial, action, 0};
            }
            /* Otherwise draw the unchanged state for this serial. */
        } else if (m.op == ACTIVATE && !m.x && !m.y && focus < COUNTER_ACTIONS) {
            m.x = focus;
        } else if (m.op == CLOSE && !m.x && !m.y) {
            return 0;
        } else if (!((editor || files) && m.op == FIELD_KEY &&
                     m.x <= 111 && !(m.y & ~(SHIFT_MASK|CTRL_MASK|ALTGR))) &&
                   !(app->frame == terminal_frame &&
                     (m.op == TERM_KEY || m.op == TERM_READ || m.op == TERM_SCROLL)) &&
                   !(m.op == ACTIVATE && !m.x && !m.y) &&
                   !(m.op == PRESS && m.x < s.width && m.y < s.height))
            return 1;
        int configure = m.op == CONFIGURE;
        s.pixels = pixels + writable*SLOT_BYTES;
        if (app->frame(&s, m, &state))
            return 1;
        if (focus < COUNTER_ACTIONS) {
            struct ui_button b = counter_button(focus, state, s.width);
            if (m.op == PRESS || !b.enabled)
                focus = COUNTER_ACTIONS;
            else
                ui_focus_ring(&s, &b);
        }
        struct message commit = {editor ? FIELD_COMMIT : COMMIT, serial, writable,
                                 editor ? fields_selection(editor) :
                                 app->frame == counter_frame ? state : 0};
        if (files)
            commit = (struct message){FILES_COMMIT, serial, writable, applied};
        if (channel_write(CHANNEL_FD, commit, files ? files_snapshot() : editor ? &editor->text : NULL))
            return 1;
        if (front) {
            if (channel_read(CHANNEL_FD, &m, 0) || m.op != RELEASE)
                return 1;
            if (configure && m.serial == serial && m.x == writable && m.y == 1)
                continue; /* Discarded resize: draw again into this same slot. */
            if (m.serial != front || m.x != (writable ^ 1U) || m.y)
                return 1;
        }
        front = serial;
        writable ^= 1;
    }
    return 0;
}

int client_main(const struct application *app)
{
    int result = client_loop(app);
    if (app->frame == terminal_frame)
        terminal_stop();
    return result;
}
