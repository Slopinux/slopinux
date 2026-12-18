/* An unprivileged demo client. Only the two inherited fds are required. */
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "channel.h"
#include "font.h"

enum { LEFT = 24, TOP = 100, BOTTOM = 158 };

static int draw(struct gfx_surface *s, unsigned count)
{
    char text[24];
    int n = snprintf(text, sizeof text, "Count: %u", count);
    if (n < 0 || (size_t)n >= sizeof text)
        return -1;
    gfx_fill(s, 0x192640);
    gfx_draw_text(s, &gfx_font_5x7, text, 24, 34, 0xf3f8ff, 3);
    gfx_fill_rect(s, LEFT, TOP, s->width-2*LEFT, BOTTOM-TOP,
                  count % 2 ? 0x41e0b0 : 0x93c5fd);
    gfx_draw_text(s, &gfx_font_5x7, "+ Increment", s->width/2-98, 119, 0x0b162b, 3);
    return 0;
}

int counter_main(void)
{
    struct stat st;
    int seals = fcntl(SLOT_FD, F_GET_SEALS);
    int required = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
    if (seals < 0 || (seals & required) != required || fstat(SLOT_FD, &st) ||
        !S_ISREG(st.st_mode) || st.st_size != POOL_BYTES)
        return 1;
    unsigned char *pixels = mmap(NULL, POOL_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, SLOT_FD, 0);
    if (pixels == MAP_FAILED ||
        channel_send(CHANNEL_FD, (struct message){HELLO, 1, 2, 2}))
        return 1;
    struct gfx_surface s = {pixels, CLIENT_W, CLIENT_H, CLIENT_W*4, 32,
                            {16,8}, {8,8}, {0,8}};
    unsigned count = 0, writable = 0;
    uint32_t front = 0;
    for (uint32_t serial = 1; serial; serial++) {
        struct message m;
        if (channel_read(CHANNEL_FD, &m, 0) || m.serial != serial)
            return 1;
        if (serial == 1 || m.op == CONFIGURE) {
            if (m.op != CONFIGURE || m.x < CLIENT_W || m.x > MAX_W ||
                m.y < CLIENT_H || m.y > MAX_H)
                return 1;
            s.width = m.x;
            s.height = m.y;
            s.stride = m.x*4;
        } else if (m.op == CLOSE && !m.x && !m.y) {
            return 0;
        } else if (m.op == ACTIVATE && !m.x && !m.y) {
            count++;
        } else {
            if (m.op != PRESS || m.x >= s.width || m.y >= s.height)
                return 1;
            if (m.x >= LEFT && m.x < s.width-LEFT && m.y >= TOP && m.y < BOTTOM)
                count++;
        }
        int configure = m.op == CONFIGURE;
        s.pixels = pixels + writable*SLOT_BYTES;
        if (draw(&s, count) ||
            channel_send(CHANNEL_FD, (struct message){COMMIT, serial, writable, 0}))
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
