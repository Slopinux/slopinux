/* A note is a sequence of bounded lines. The active line uses the shared
 * editor and clipboard; only that line and its number cross the client IPC. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "pad.h"
#include "font.h"
#include "terminal.h"
#include "widgets.h"

enum { LEFT = 34, TOP = 36, STEP = 18 };

static unsigned cells(const uint16_t *s)
{
    unsigned n = 0;
    while (n < TEXT_LIMIT && s[n])
        n++;
    return n;
}

static void move_to(struct pad *p, struct fields *f, unsigned row, unsigned col)
{
    p->row = row;
    fields_set(f, 0, p->lines[row]);
    if (col < f->cursor[0])
        f->anchor[0] = f->cursor[0] = col;
}

static void changed(struct pad *p)
{
    p->dirty = 1;
    p->status[0] = 0;
}

static void split(struct pad *p, struct fields *f)
{
    if (p->count == PAD_LINES) {
        memcpy(p->status, "Line limit", sizeof "Line limit");
        return;
    }
    unsigned a = f->anchor[0], b = f->cursor[0];
    unsigned lo = a < b ? a : b, hi = a < b ? b : a;
    unsigned i = p->row;
    size_t size = sizeof p->lines[0];
    memmove(p->lines+i+2, p->lines+i+1, (p->count-i-1)*size);
    memset(p->lines[i+1], 0, size);
    memmove(p->lines[i+1], p->lines[i]+hi, size-hi*sizeof(uint16_t));
    memset(p->lines[i]+lo, 0, size-lo*sizeof(uint16_t));
    p->count++;
    move_to(p, f, i+1, 0);
    changed(p);
}

static void join(struct pad *p, struct fields *f, unsigned i)
{
    unsigned n = cells(p->lines[i]), add = cells(p->lines[i+1]);
    if (n+add > TEXT_LIMIT) {
        memcpy(p->status, "Line too long", sizeof "Line too long");
        return;
    }
    memcpy(p->lines[i]+n, p->lines[i+1], add*sizeof(uint16_t));
    memmove(p->lines+i+1, p->lines+i+2, (p->count-i-2)*sizeof p->lines[0]);
    p->count--;
    move_to(p, f, i, n);
    changed(p);
}

void pad_event(struct pad *p, struct fields *f, struct message m)
{
    if (!p->count)
        p->count = 1;
    uint16_t *line = p->lines[p->row];
    if (memcmp(line, f->text.line[0], sizeof p->lines[0])) {
        memcpy(line, f->text.line[0], sizeof p->lines[0]);
        changed(p);
    }
    unsigned pos = f->cursor[0];
    if (m.op == ACTIVATE) {
        split(p, f);
    } else if (m.op == PRESS && m.y >= TOP) {
        unsigned row = p->top+(m.y-TOP)/STEP;
        if (row < p->count)
            move_to(p, f, row, p->left+(m.x > LEFT ? (m.x-LEFT+CELL_W/2)/CELL_W : 0));
    } else if (m.op == FIELD_KEY && m.x != 15) {
        if (m.x == 103 || m.x == 108) {
            if (m.x == 103 && p->row)
                move_to(p, f, p->row-1, pos);
            if (m.x == 108 && p->row+1 < p->count)
                move_to(p, f, p->row+1, pos);
        } else if (pos == f->anchor[0] && m.x == 14 && !pos && p->row) {
            join(p, f, p->row-1);
        } else if (pos == f->anchor[0] && m.x == 111 &&
                   pos == cells(line) && p->row+1 < p->count) {
            join(p, f, p->row);
        } else {
            if (fields_event(f, m))
                memcpy(p->status, "Line too long", sizeof "Line too long");
            if (memcmp(line, f->text.line[0], sizeof p->lines[0])) {
                memcpy(line, f->text.line[0], sizeof p->lines[0]);
                changed(p);
            }
        }
    }
    char number[8];
    if (snprintf(number, sizeof number, "%u", p->row+1) > 0)
        field_decode(f->text.line[1], number);
}

void pad_save(struct pad *p, const char *dir)
{
    if (p->saved_count && p->count == p->saved_count &&
        !memcmp(p->saved, p->lines, p->count*sizeof p->lines[0])) {
        p->dirty = 0;
        memcpy(p->status, "No changes", sizeof "No changes");
        return;
    }
    memcpy(p->status, "Save failed", sizeof "Save failed");
    char name[48];
    int fd = -1;
    for (unsigned i = 1; i <= 100; i++) {
        int n = snprintf(name, sizeof name, "%s/pad-%d-%u.txt", dir, (int)getpid(), i);
        if (n < 0 || (size_t)n >= sizeof name)
            return;
        fd = open(name, O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0600);
        if (fd >= 0)
            break;
        if (errno != EEXIST)
            return;
    }
    if (fd < 0) {
        memcpy(p->status, "No free save names", sizeof "No free save names");
        return;
    }
    int failed = 0;
    for (unsigned r = 0; r < p->count && !failed; r++) {
        unsigned char bytes[2*TEXT_LIMIT+1];
        size_t n = 0;
        for (unsigned i = 0; i < TEXT_LIMIT && p->lines[r][i]; i++) {
            unsigned c = p->lines[r][i];
            if (c >= 128)
                bytes[n++] = 0xc0 | (c>>6);
            bytes[n++] = c < 128 ? c : 0x80 | (c&63);
        }
        bytes[n++] = '\n';
        for (size_t at = 0; at < n;) {
            ssize_t wrote = write(fd, bytes+at, n-at);
            if (wrote < 0 && errno == EINTR)
                continue;
            if (wrote <= 0) {
                failed = 1;
                break;
            }
            at += (size_t)wrote;
        }
    }
    if (close(fd) || failed) {
        if (unlink(name))
            memcpy(p->status, "Partial copy left", sizeof "Partial copy left");
        return;
    }
    p->dirty = 0;
    p->saved_count = p->count;
    memcpy(p->saved, p->lines, p->count*sizeof p->lines[0]);
    memcpy(p->status, "Saved ", 6);
    memcpy(p->status+6, name, strlen(name)+1);
}

int pad_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    (void)state;
    static struct pad p;
    struct fields *f = fields_client();
    unsigned rows = (s->height-TOP-22)/STEP, cols = (s->width-LEFT-6)/CELL_W;
    struct ui_button save = {NULL, "Save copy", 6, 4, 124, 26, 0x087f85, 0xffffff, 2, 1};
    if ((m.op == PRESS && ui_hit(&save, m.x, m.y)) ||
        (m.op == FIELD_KEY && m.x == 31 && (m.y & CTRL_MASK))) {
        pad_save(&p, "/tmp");
    } else if (m.op != PRESS || m.y < TOP+rows*STEP)
        pad_event(&p, f, m);
    unsigned pos = f->cursor[0], a = f->anchor[0];
    if (p.row < p.top)
        p.top = p.row;
    if (p.row >= p.top+rows)
        p.top = p.row-rows+1;
    p.left = pos >= cols ? pos-cols+1 : 0;
    gfx_fill(s, 0x192640);
    ui_draw_button(s, &save);
    gfx_draw_text(s, &gfx_font_5x7, p.dirty ? "Unsaved" : "SlopPad", 144, 10, 0xffffff, 2);
    gfx_fill_rect(s, LEFT-4, TOP, s->width-LEFT, rows*STEP, 0x0b162b);
    for (unsigned i = p.top; i < p.count && i-p.top < rows; i++) {
        unsigned y = TOP+(i-p.top)*STEP;
        char number[8];
        if (snprintf(number, sizeof number, "%u", i+1) < 0)
            return -1;
        gfx_draw_text(s, &gfx_font_5x7, number, 6, y+5, 0x93c5fd, 1);
        for (unsigned j = p.left; j < p.left+cols && j < TEXT_LIMIT && p.lines[i][j]; j++) {
            unsigned x = LEFT+(j-p.left)*CELL_W;
            if (i == p.row && ((j < pos) != (j < a)))
                gfx_fill_rect(s, x, y, CELL_W, CELL_H, 0x2454a0);
            term_glyph(s, p.lines[i][j], x, y, 0xffffff);
        }
    }
    gfx_fill_rect(s, LEFT+(pos-p.left)*CELL_W, TOP+(p.row-p.top)*STEP, 2, CELL_H, 0x41e0b0);
    gfx_draw_text(s, &gfx_font_5x7, p.status[0] ? p.status : "Ctrl+S: save new copy in /tmp",
                  6, s->height-15, 0xffffff, 1);
    return 0;
}
