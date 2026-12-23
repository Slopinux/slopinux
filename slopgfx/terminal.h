#ifndef SLOPGFX_TERMINAL_H
#define SLOPGFX_TERMINAL_H

#include <sys/types.h>
#include "app.h"

enum { CELL_W = 12, CELL_H = 16, PAD = 4, HISTORY = 256,
       COLS = MAX_W/CELL_W, ROWS = MAX_H/CELL_H };
struct cell { uint16_t ch; unsigned char fg, bg; };
struct line_info { unsigned used, wrapped; };
struct terminal {
    struct cell grid[ROWS][COLS];
    struct cell history[HISTORY][COLS];
    struct line_info live[ROWS], past[HISTORY];
    unsigned head, retained, offset;
    unsigned cols, rows, x, y, fg, bg, bold, hidden;
    unsigned mode, arg[12], index, private;
    unsigned scalar, remaining, minimum, can_combine;
};

void term_resize(struct terminal *t, unsigned width, unsigned height);
void term_feed(struct terminal *t, const unsigned char *data, size_t size);
void term_draw(const struct terminal *t, struct gfx_surface *s);
void term_glyph(struct gfx_surface *s, uint16_t ch, unsigned x, unsigned y, uint32_t color);
void term_scroll(struct terminal *t, int up);
enum { LEFT_SHIFT = 1, RIGHT_SHIFT = 2, LEFT_CTRL = 4, RIGHT_CTRL = 8, ALTGR = 16,
       SHIFT_MASK = LEFT_SHIFT | RIGHT_SHIFT, CTRL_MASK = LEFT_CTRL | RIGHT_CTRL };
unsigned term_key(unsigned code, unsigned mods, uint32_t *bytes);
int terminal_frame(struct gfx_surface *s, struct message m, unsigned *state);
int terminal_next(void);
void terminal_stop(void);
int terminal_path(const char *home, uid_t uid, char *out, size_t size);

#endif
