#include <stdio.h>

#include "app.h"
#include "font.h"
#include "widgets.h"

enum { LEFT = 24, TOP = 100, BOTTOM = 158, TOOLS = 58, TOOL_H = 30 };

const char *counter_label(unsigned state)
{
    return state & COUNTER_PL ? "+ Dodaj" : "+ Increment";
}

struct ui_button counter_button(unsigned action, unsigned state, unsigned width)
{
    int pl = (state & COUNTER_PL) != 0, paused = (state & COUNTER_PAUSED) != 0;
    if (action == INCREMENT)
        return (struct ui_button){"counter/main/increment", counter_label(state),
            LEFT, TOP, width-2*LEFT, BOTTOM-TOP,
            state & 1 ? 0x41e0b0 : 0x93c5fd, 0x0b162b, 3, !paused};
    if (action == PAUSE)
        return (struct ui_button){"counter/main/pause",
            paused ? (pl ? "Wznow" : "Resume") : (pl ? "Pauza" : "Pause"),
            LEFT, TOOLS, width/2-6-LEFT, TOOL_H, 0x344968, 0xffffff, 2, 1};
    if (action == LANGUAGE)
        return (struct ui_button){"counter/main/language", pl ? "English" : "Polski",
            width/2+6, TOOLS, width-width/2-6-LEFT, TOOL_H, 0x344968, 0xffffff, 2, 1};
    return (struct ui_button){0};
}

unsigned counter_apply(unsigned action, unsigned state)
{
    if (action == PAUSE)
        return state ^ COUNTER_PAUSED;
    if (action == LANGUAGE)
        return state ^ COUNTER_PL;
    if (action == INCREMENT && !(state & COUNTER_PAUSED))
        return (state & ~COUNTER_VALUE) | ((state+1U) & COUNTER_VALUE);
    return state;
}

unsigned counter_focus(unsigned current, unsigned state, int reverse)
{
    /* Visual order: Pause, Language, Increment. */
    if (current >= COUNTER_ACTIONS)
        current = reverse ? PAUSE : INCREMENT;
    for (unsigned i = 0; i < COUNTER_ACTIONS; i++) {
        current = (current + (reverse ? COUNTER_ACTIONS-1 : 1)) % COUNTER_ACTIONS;
        if (counter_button(current, state, CLIENT_W).enabled)
            return current;
    }
    return COUNTER_ACTIONS;
}

int counter_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    if (m.op == ACTIVATE) {
        *state = counter_apply(m.x, *state);
    } else if (m.op == PRESS) {
        for (unsigned i = 0; i < COUNTER_ACTIONS; i++) {
            struct ui_button b = counter_button(i, *state, s->width);
            if (ui_hit(&b, m.x, m.y)) {
                *state = counter_apply(i, *state);
                break;
            }
        }
    }
    unsigned count = *state & COUNTER_VALUE;
    int pl = (*state & COUNTER_PL) != 0;
    char text[24];
    int n = snprintf(text, sizeof text, "%s: %u", pl ? "Licznik" : "Count", count);
    if (n < 0 || (size_t)n >= sizeof text)
        return -1;
    gfx_fill(s, 0x192640);
    gfx_draw_text(s, &gfx_font_5x7, text, LEFT, 18, 0xf3f8ff, n > 17 ? 2 : 3);
    for (unsigned i = 0; i < COUNTER_ACTIONS; i++) {
        struct ui_button b = counter_button(i, *state, s->width);
        ui_draw_button(s, &b);
    }
    return 0;
}
