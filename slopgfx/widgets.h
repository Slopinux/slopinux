#ifndef SLOPGFX_WIDGETS_H
#define SLOPGFX_WIDGETS_H

#include "app.h"

/* Stable semantic identity is independent of geometry and translation. */
struct ui_button {
    const char *id, *label;
    unsigned x, y, width, height;
    unsigned background, foreground, scale;
    int enabled;
};

int ui_hit(const struct ui_button *b, unsigned x, unsigned y);
void ui_draw_button(struct gfx_surface *s, const struct ui_button *b);

enum counter_action { INCREMENT, PAUSE, LANGUAGE, COUNTER_ACTIONS };
struct ui_button counter_button(unsigned action, unsigned state, unsigned width);
unsigned counter_apply(unsigned action, unsigned state);
unsigned counter_focus(unsigned current, unsigned state, int reverse);
void ui_focus_ring(struct gfx_surface *s, const struct ui_button *b);

#endif
