#include <stdio.h>

#include "app.h"
#include "font.h"

enum { LEFT = 24, TOP = 100, BOTTOM = 158 };

int counter_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    if (m.op == ACTIVATE || (m.op == PRESS && m.x >= LEFT && m.x < s->width-LEFT &&
                             m.y >= TOP && m.y < BOTTOM))
        (*state)++;
    char text[24];
    int n = snprintf(text, sizeof text, "Count: %u", *state);
    if (n < 0 || (size_t)n >= sizeof text)
        return -1;
    gfx_fill(s, 0x192640);
    gfx_draw_text(s, &gfx_font_5x7, text, 24, 34, 0xf3f8ff, 3);
    gfx_fill_rect(s, LEFT, TOP, s->width-2*LEFT, BOTTOM-TOP,
                  *state % 2 ? 0x41e0b0 : 0x93c5fd);
    gfx_draw_text(s, &gfx_font_5x7, "+ Increment", s->width/2-98, 119, 0x0b162b, 3);
    return 0;
}
