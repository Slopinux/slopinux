#ifndef SLOPGFX_TERMINAL_H
#define SLOPGFX_TERMINAL_H

#include "app.h"

enum { CELL_W = 12, CELL_H = 16, PAD = 4, HISTORY = 256,
       COLS = MAX_W/CELL_W, ROWS = MAX_H/CELL_H };
struct cell { unsigned char ch, fg, bg; };
struct terminal {
    struct cell grid[ROWS][COLS];
    struct cell history[HISTORY][COLS];
    unsigned head, retained, offset;
    unsigned cols, rows, x, y, fg, bg, bold, hidden;
    unsigned mode, arg[12], index, private;
};

void term_resize(struct terminal *t, unsigned width, unsigned height);
void term_feed(struct terminal *t, const unsigned char *data, size_t size);
void term_draw(const struct terminal *t, struct gfx_surface *s);
void term_scroll(struct terminal *t, int up);
unsigned term_key(unsigned code, int shift, int ctrl, uint32_t *bytes);
int terminal_frame(struct gfx_surface *s, struct message m, unsigned *state);
int terminal_next(void);
void terminal_stop(void);

#endif
