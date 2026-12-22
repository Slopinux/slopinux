/* Escape and UTF-8 state survive arbitrary PTY read boundaries. */
#include <string.h>

#include "terminal.h"

enum { TEXT, ESC, CSI, SKIP, STRING, STRING_ESC };
static const uint32_t colors[] = {
    0x101827, 0xf87171, 0x4ade80, 0xfacc15, 0x60a5fa, 0xc084fc, 0x22d3ee, 0xdbeafe,
    0x8294aa, 0xff9999, 0x86efac, 0xfde68a, 0x93c5fd, 0xe9d5ff, 0xa5f3fc, 0xffffff
};

static unsigned min(unsigned a, unsigned b) { return a < b ? a : b; }

static void clear(struct terminal *t, unsigned y, unsigned begin, unsigned end)
{
    if (end == t->cols) {
        t->live[y].wrapped = 0;
        t->live[y].used = t->bg ? end : min(begin, t->live[y].used);
    } else if (t->bg && t->live[y].used < end) {
        t->live[y].used = end;
    }
    for (unsigned i = begin; i < end; i++)
        t->grid[y][i] = (struct cell){' ', 7, t->bg};
}

/* Map old rows into a flat stream of new cells first. Only materialise the
 * retained range: a one-column resize can produce over 100,000 rows. */
static void reflow(struct terminal *t, unsigned w, unsigned h)
{
    struct span {
        const struct cell *cells;
        unsigned start, length, continues;
    } spans[HISTORY+ROWS];
    unsigned end = 0, top = 0, cursor = 0, x = 0;
    unsigned count = t->retained + t->rows;
    for (unsigned i = 0; i < count; i++) {
        unsigned k = (t->head+HISTORY-t->retained+i)%HISTORY;
        int past = i < t->retained;
        struct line_info info = past ? t->past[k] : t->live[i-t->retained];
        unsigned n = info.wrapped ? t->cols : info.used;
        if (i == t->retained)
            top = end/w;
        if (i == t->retained+t->y) {
            unsigned pos = end+t->x;
            if (n < t->x)
                n = t->x;
            /* A cursor just past the last printed cell may wait at the
             * right margin until the next printable character arrives. */
            int pending = t->x && pos%w == 0 && t->x == n && !info.wrapped;
            cursor = pos/w - pending;
            x = pending ? w : pos%w;
        }
        spans[i] = (struct span){past ? t->history[k] : t->grid[i-t->retained],
                                 end, n, info.wrapped};
        end += n;
        if (!info.wrapped) {
            /* Even an erased continuation can own the cursor at column
             * zero. Reserve that row before starting the next hard line. */
            if (!n && end%w == 0)
                end += w;
            else
                end = (end+w-1)/w*w;
        }
    }
    if (cursor >= top+h)
        top = cursor-h+1;
    unsigned keep = min(top,HISTORY), base = top-keep;
    /* One terminal per client process; keep the scratch grid off its stack. */
    static struct cell output[HISTORY+ROWS][COLS];
    struct line_info lines[HISTORY+ROWS] = {0};
    for (unsigned i = 0; i < keep+h; i++)
        for (unsigned j = 0; j < w; j++)
            output[i][j] = (struct cell){' ', 7, 0};
    for (unsigned i = 0; i < count; i++) {
        struct span s = spans[i];
        for (unsigned j = 0; j < s.length; j++) {
            unsigned pos = s.start+j, row = pos/w, col = pos%w;
            if (row < base || row >= top+h)
                continue;
            output[row-base][col] = s.cells[j];
            lines[row-base].used = col+1;
            lines[row-base].wrapped = col+1 == w && row+1 < top+h &&
                                       (j+1 < s.length || s.continues);
        }
    }
    unsigned view = spans[t->retained-t->offset].start/w;
    t->offset = t->offset && view < top ? min(top-view,keep) : 0;
    t->retained = keep;
    t->head = keep%HISTORY;
    memcpy(t->history, output, keep*sizeof output[0]);
    memcpy(t->past, lines, keep*sizeof lines[0]);
    memcpy(t->grid, output+keep, h*sizeof output[0]);
    memcpy(t->live, lines+keep, h*sizeof lines[0]);
    t->y = cursor-top;
    t->x = x;
}

void term_resize(struct terminal *t, unsigned width, unsigned height)
{
    unsigned w = width > 2*PAD ? (width-2*PAD)/CELL_W : 0;
    unsigned h = height > 2*PAD ? (height-2*PAD)/CELL_H : 0;
    w = w ? min(w, COLS) : 1;
    h = h ? min(h, ROWS) : 1;
    if (!t->cols) {
        t->fg = 7;
        for (unsigned i = 0; i < h; i++)
            clear(t, i, 0, w);
    } else if (t->cols != w || t->rows != h)
        reflow(t, w, h);
    t->cols = w;
    t->rows = h;
}

static void down(struct terminal *t)
{
    if (t->y+1 < t->rows)
        t->y++;
    else {
        struct cell *line = t->history[t->head];
        t->past[t->head] = t->live[0];
        memcpy(line, t->grid[0], t->cols*sizeof *line);
        memset(line+t->cols, 0, (COLS-t->cols)*sizeof *line);
        t->head = (t->head+1)%HISTORY;
        t->retained = min(t->retained+1, HISTORY);
        if (t->offset)
            t->offset = min(t->offset+1, t->retained);
        memmove(t->grid, t->grid+1, (t->rows-1)*sizeof t->grid[0]);
        memmove(t->live, t->live+1, (t->rows-1)*sizeof t->live[0]);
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

/* Only pairs with a single glyph in terminal-font.c. Keep the existing
 * cell, including its colours, and leave the cursor and wrap state alone. */
static int combine(struct terminal *t, unsigned mark)
{
    static const struct {
        uint16_t mark;
        char bases[21];
        uint16_t letters[21];
    } pairs[] = {
        {0x0300, "AEIOUaeiou", u"ÀÈÌÒÙàèìòù"},
        {0x0301, "ACEINOSUYZaceinosuyz", u"ÁĆÉÍŃÓŚÚÝŹáćéíńóśúýź"},
        {0x0302, "AEIOUaeiou", u"ÂÊÎÔÛâêîôû"},
        {0x0303, "ANOano", u"ÃÑÕãñõ"},
        {0x0307, "Zz", u"Żż"},
        {0x0308, "AEIOUaeiouy", u"ÄËÏÖÜäëïöüÿ"},
        {0x030a, "Aa", u"Åå"},
        {0x0327, "Cc", u"Çç"},
        {0x0328, "AEae", u"ĄĘąę"},
    };
    /* Reflow can move the cursor just past the base to column zero of
     * the following row, even across the live grid/history boundary. */
    struct cell *base;
    if (t->x)
        base = &t->grid[t->y][t->x-1];
    else if (t->y && t->live[t->y-1].wrapped)
        base = &t->grid[t->y-1][t->cols-1];
    else {
        unsigned last = (t->head+HISTORY-1)%HISTORY;
        if (t->y || !t->retained || !t->past[last].wrapped)
            return 0;
        base = &t->history[last][t->cols-1];
    }
    for (unsigned i = 0; i < sizeof pairs/sizeof pairs[0]; i++)
        if (pairs[i].mark == mark)
            for (unsigned j = 0; j < sizeof pairs[i].bases && pairs[i].bases[j]; j++)
                if (pairs[i].bases[j] == base->ch) {
                    base->ch = pairs[i].letters[j];
                    return 1;
                }
    return 0;
}

static void put(struct terminal *t, unsigned ch)
{
    if (ch >= 0x300 && ch <= 0x36f) {
        if (t->can_combine && combine(t, ch)) {
            t->can_combine = 0;
            return;
        }
        ch = '?';
    }
    t->can_combine = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
    if (t->x == t->cols) {
        t->live[t->y].wrapped = 1;
        t->x = 0;
        down(t);
    }
    t->grid[t->y][t->x++] = (struct cell){ch <= 0xffff ? ch : '?',
        t->fg | (t->bold ? 8 : 0), t->bg};
    if (t->live[t->y].used < t->x)
        t->live[t->y].used = t->x;
}

void term_feed(struct terminal *t, const unsigned char *data, size_t size)
{
    if (!t->cols)
        return;
    for (size_t i = 0; i < size; i++) {
        unsigned char c = data[i];
        if (t->remaining) {
            if ((c & 0xc0) == 0x80) {
                t->scalar = (t->scalar << 6) | (c & 63);
                if (!--t->remaining) {
                    unsigned u = t->scalar;
                    put(t, u < t->minimum || (u >= 0xd800 && u <= 0xdfff) ||
                           u > 0x10ffff ? '?' : u);
                }
                continue;
            }
            /* Process the interrupting byte normally, especially ESC and CR. */
            t->remaining = 0;
            put(t, '?');
        }
        if (c < 32 || c == 127)
            t->can_combine = 0;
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
        else if (c == '\n') {
            t->live[t->y].wrapped = 0;
            t->x = min(t->x,t->cols-1);
            down(t);
        } else if (c == '\b') t->x -= t->x != 0;
        else if (c == '\t') t->x = min(t->cols-1, (t->x/8+1)*8);
        else if (c >= 0xc2 && c <= 0xf4) {
            t->remaining = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            t->minimum = c < 0xe0 ? 128 : c < 0xf0 ? 2048 : 65536;
            t->scalar = c & (63u >> t->remaining);
        } else if (c >= 32 && c != 127)
            put(t, c < 127 ? c : '?');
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
                term_glyph(s, cell.ch, px, py, colors[cell.fg]);
        }
    if (!t->hidden && !t->offset && t->cols)
        gfx_fill_rect(s, PAD+min(t->x,t->cols-1)*CELL_W, PAD+t->y*CELL_H+14,
                      CELL_W, 2, 0x5eead4);
}
