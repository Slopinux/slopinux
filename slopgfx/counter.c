#include <stdio.h>

#include "app.h"
#include "font.h"

enum { LEFT = 24, TOP = 100, BOTTOM = 158, TOOLS = 58, TOOL_H = 30 };

const char *counter_label(unsigned state)
{
    return state & COUNTER_PL ? "+ Dodaj" : "+ Increment";
}

static void press(unsigned *state)
{
    if (!(*state & COUNTER_PAUSED))
        *state = (*state & ~COUNTER_VALUE) | ((*state + 1U) & COUNTER_VALUE);
}

int counter_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    unsigned right = s->width-LEFT;
    if (m.op == ACTIVATE || (m.op == PRESS && m.x >= LEFT && m.x < right &&
                             m.y >= TOP && m.y < BOTTOM)) {
        press(state);
    } else if (m.op == PRESS && m.y >= TOOLS && m.y < TOOLS+TOOL_H) {
        if (m.x >= LEFT && m.x < s->width/2-6)
            *state ^= COUNTER_PAUSED;
        if (m.x >= s->width/2+6 && m.x < right)
            *state ^= COUNTER_PL;
    }
    unsigned count = *state & COUNTER_VALUE;
    int pl = (*state & COUNTER_PL) != 0, paused = (*state & COUNTER_PAUSED) != 0;
    char text[24];
    int n = snprintf(text, sizeof text, "%s: %u", pl ? "Licznik" : "Count", count);
    if (n < 0 || (size_t)n >= sizeof text)
        return -1;
    gfx_fill(s, 0x192640);
    gfx_draw_text(s, &gfx_font_5x7, text, LEFT, 18, 0xf3f8ff, n > 17 ? 2 : 3);
    gfx_fill_rect(s, LEFT, TOOLS, s->width/2-6-LEFT, TOOL_H, 0x344968);
    gfx_fill_rect(s, s->width/2+6, TOOLS, right-s->width/2-6, TOOL_H, 0x344968);
    gfx_draw_text(s, &gfx_font_5x7, paused ? (pl ? "Wznow" : "Resume") :
                  (pl ? "Pauza" : "Pause"), LEFT+12, TOOLS+8, 0xffffff, 2);
    gfx_draw_text(s, &gfx_font_5x7, pl ? "English" : "Polski", s->width/2+18,
                  TOOLS+8, 0xffffff, 2);
    gfx_fill_rect(s, LEFT, TOP, right-LEFT, BOTTOM-TOP,
                  paused ? 0x64748b : count % 2 ? 0x41e0b0 : 0x93c5fd);
    gfx_draw_text(s, &gfx_font_5x7, counter_label(*state), s->width/2-(pl ? 62 : 98),
                  119, 0x0b162b, 3);
    return 0;
}
