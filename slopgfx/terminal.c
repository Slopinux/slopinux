/* Bounded ASCII grid. Escape state survives arbitrary PTY read boundaries. */
#include <string.h>

#include "terminal.h"
#include "font.h"

enum { TEXT, ESC, CSI, SKIP, STRING, STRING_ESC };
static const uint32_t colors[] = {
    0x101827, 0xf87171, 0x4ade80, 0xfacc15, 0x60a5fa, 0xc084fc, 0x22d3ee, 0xdbeafe,
    0x8294aa, 0xff9999, 0x86efac, 0xfde68a, 0x93c5fd, 0xe9d5ff, 0xa5f3fc, 0xffffff
};

static unsigned min(unsigned a, unsigned b) { return a < b ? a : b; }

static void clear(struct terminal *t, unsigned y, unsigned begin, unsigned end)
{
    for (unsigned i = begin; i < end; i++)
        t->grid[y][i] = (struct cell){' ', 7, t->bg};
}

void term_resize(struct terminal *t, unsigned width, unsigned height)
{
    unsigned w = width > 2*PAD ? (width-2*PAD)/CELL_W : 0;
    unsigned h = height > 2*PAD ? (height-2*PAD)/CELL_H : 0;
    w = w ? min(w, COLS) : 1;
    h = h ? min(h, ROWS) : 1;
    if (!t->cols)
        t->fg = 7;
    if (t->y >= h) {
        unsigned drop = t->y-h+1;
        memmove(t->grid, t->grid+drop, h*sizeof t->grid[0]);
        t->y -= drop;
    }
    for (unsigned i = 0; i < h; i++)
        clear(t, i, i < t->rows ? t->cols : 0, w);
    t->cols = w;
    t->rows = h;
    t->x = min(t->x, w-1);
}

static void down(struct terminal *t)
{
    if (t->y+1 < t->rows)
        t->y++;
    else {
        struct cell *line = t->history[t->head];
        memcpy(line, t->grid[0], t->cols*sizeof *line);
        memset(line+t->cols, 0, (COLS-t->cols)*sizeof *line);
        t->head = (t->head+1)%HISTORY;
        t->retained = min(t->retained+1, HISTORY);
        if (t->offset)
            t->offset = min(t->offset+1, t->retained);
        memmove(t->grid, t->grid+1, (t->rows-1)*sizeof t->grid[0]);
        clear(t, t->y, 0, t->cols);
    }
}

void term_scroll(struct terminal *t, int up)
{
    unsigned step = t->rows > 1 ? t->rows-1 : 1;
    if (up)
        t->offset = min(t->offset+step, t->retained);
    else
        t->offset -= min(t->offset, step);
}

static void style(struct terminal *t, unsigned a)
{
    if (!a) {
        t->fg = 7;
        t->bg = t->bold = 0;
    } else if (a == 1) t->bold = 1;
    else if (a == 2) { t->fg = 8; t->bold = 0; }
    else if (a == 22) t->bold = 0;
    else if (a == 39) t->fg = 7;
    else if (a == 49) t->bg = 0;
    else if (a >= 30 && a <= 37) t->fg = a-30;
    else if (a >= 40 && a <= 47) t->bg = a-40;
    else if (a >= 90 && a <= 97) t->fg = a-90+8;
    else if (a >= 100 && a <= 107) t->bg = a-100+8;
}

static void control(struct terminal *t, unsigned char c)
{
    unsigned a = t->arg[0], n = a ? a : 1, x = min(t->x, t->cols-1);
    if (t->private) {
        if (a == 25 && (c == 'h' || c == 'l'))
            t->hidden = c == 'l';
        return;
    }
    switch (c) {
    case 'm':
        for (unsigned i = 0; i <= t->index; i++)
            style(t, t->arg[i]);
        break;
    case 'A': t->y -= min(n, t->y); break;
    case 'B': t->y = min(t->rows-1, t->y+n); break;
    case 'C': t->x = min(t->cols-1, x+n); break;
    case 'D': t->x = x-min(x,n); break;
    case 'G': t->x = min(t->cols,n)-1; break;
    case 'H': case 'f':
        t->y = min(t->rows,n)-1;
        t->x = t->arg[1] ? min(t->cols,t->arg[1])-1 : 0;
        break;
    case 'J': case 'K':
        if (a <= 2) {
            clear(t, t->y, a == 0 ? x : 0, a == 1 ? x+1 : t->cols);
            if (c == 'J')
                for (unsigned i = 0; i < t->rows; i++)
                    if ((i < t->y && a != 0) || (i > t->y && a != 1))
                        clear(t, i, 0, t->cols);
        }
        break;
    }
}

void term_feed(struct terminal *t, const unsigned char *data, size_t size)
{
    if (!t->cols)
        return;
    for (size_t i = 0; i < size; i++) {
        unsigned char c = data[i];
        if (t->mode == STRING || t->mode == STRING_ESC) {
            if (c == 7 || (t->mode == STRING_ESC && c == '\\'))
                t->mode = TEXT;
            else
                t->mode = c == 27 ? STRING_ESC : STRING;
        } else if (c == 27) {
            t->mode = ESC;
        } else if (t->mode == ESC) {
            t->mode = c == '[' ? CSI : (c == ']' || c == 'P') ? STRING : TEXT;
            memset(t->arg, 0, sizeof t->arg);
            t->index = t->private = 0;
        } else if (t->mode == CSI || t->mode == SKIP) {
            if (c >= 64 && c <= 126) {
                if (t->mode == CSI)
                    control(t, c);
                t->mode = TEXT;
            } else if (t->mode != SKIP) {
                if (c >= '0' && c <= '9')
                    t->arg[t->index] = min(9999, t->arg[t->index]*10+c-'0');
                else if (c == ';' && t->index+1 < sizeof t->arg/sizeof t->arg[0])
                    t->index++;
                else if (c == '?')
                    t->private = 1;
                else
                    t->mode = SKIP;
            }
        } else if (c == '\r') t->x = 0;
        else if (c == '\n') { t->x = min(t->x,t->cols-1); down(t); }
        else if (c == '\b') t->x -= t->x != 0;
        else if (c == '\t') t->x = min(t->cols-1, (t->x/8+1)*8);
        else if (c >= 32 && c != 127) {
            if (t->x == t->cols) {
                t->x = 0;
                down(t);
            }
            t->grid[t->y][t->x++] = (struct cell){c < 127 ? c : '?',
                t->fg | (t->bold ? 8 : 0), t->bg};
        }
    }
}

void term_draw(const struct terminal *t, struct gfx_surface *s)
{
    gfx_fill(s, colors[0]);
    for (unsigned y = 0; y < t->rows; y++)
        for (unsigned x = 0; x < t->cols; x++) {
            struct cell cell = y < t->offset ?
                t->history[(t->head+HISTORY-t->offset+y)%HISTORY][x] :
                t->grid[y-t->offset][x];
            unsigned px = PAD+x*CELL_W, py = PAD+y*CELL_H;
            if (cell.bg)
                gfx_fill_rect(s, px, py, CELL_W, CELL_H, colors[cell.bg]);
            if (cell.ch && cell.ch != ' ')
                gfx_draw_glyph(s, &gfx_font_5x7, cell.ch, px, py, colors[cell.fg], 2);
        }
    if (!t->hidden && !t->offset && t->cols)
        gfx_fill_rect(s, PAD+min(t->x,t->cols-1)*CELL_W, PAD+t->y*CELL_H+14,
                      CELL_W, 2, 0x5eead4);
}
