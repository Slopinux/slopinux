#include <stdio.h>

#include "app.h"
#include "font.h"
#include "widgets.h"

int palette_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    static const unsigned colors[] = {
        0xff8066, 0xffce65, 0x41e0b0, 0x66c7ff, 0xb69aff, 0xff88c2
    };
    enum { N = sizeof colors / sizeof colors[0], GAP = 8, PAD = 18 };
    unsigned step = (s->width - 2*PAD + GAP) / N;
    unsigned top = s->height - 62;
    if (m.op == ACTIVATE)
        *state = (*state + 1) % N;
    gfx_fill(s, 0x192640);
    for (unsigned i = 0; i < N; i++) {
        unsigned x = PAD + i*step;
        struct ui_button swatch = {.x=x, .y=top, .width=step-GAP, .height=44,
                                   .background=colors[i], .enabled=1};
        if (m.op == PRESS && ui_hit(&swatch, m.x, m.y))
            *state = i;
        ui_draw_button(s, &swatch);
    }
    gfx_fill_rect(s, PAD + *state*step, top+48, step-GAP, 3, 0xffffff);
    gfx_fill_rect(s, PAD, PAD, s->width-2*PAD, top-2*PAD, colors[*state]);
    char hex[8];
    if (snprintf(hex, sizeof hex, "#%06X", colors[*state]) != 7)
        return -1;
    gfx_draw_text(s, &gfx_font_5x7, hex, s->width/2-62, top/2-10, 0x0b162b, 3);
    return 0;
}
