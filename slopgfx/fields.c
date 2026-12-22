/* Two single-line editors. Positions count displayed cells, not UTF-8 bytes. */
#include <string.h>

#include "fields.h"
#include "font.h"
#include "terminal.h"

enum { LEFT = 16, TOP = 32, STEP = 62, HEIGHT = 32, INSET = 8 };

static int printable(unsigned c)
{
    return (c >= 32 && c <= 126) || (c >= 160 && c <= 255) ||
           c == 0x104 || c == 0x105 || c == 0x106 || c == 0x107 ||
           c == 0x118 || c == 0x119 || c == 0x141 || c == 0x142 ||
           c == 0x143 || c == 0x144 || c == 0x15a || c == 0x15b ||
           (c >= 0x179 && c <= 0x17c);
}

int field_valid(const uint16_t *line)
{
    unsigned i = 0;
    while (i < TEXT_LIMIT && printable(line[i]))
        i++;
    while (i <= TEXT_LIMIT && !line[i])
        i++;
    return i == TEXT_LIMIT+1;
}

int field_decode(uint16_t *out, const char *input)
{
    const unsigned char *p = (const unsigned char *)input;
    memset(out, 0, (TEXT_LIMIT+1)*sizeof *out);
    for (unsigned i = 0; *p; i++) {
        unsigned c = *p++;
        if (c >= 128) {
            if (c < 0xc2 || c > 0xc5 || (*p & 0xc0) != 0x80)
                return -1;
            c = ((c & 31)<<6) | (*p++ & 63);
        }
        if (i == TEXT_LIMIT || !printable(c))
            return -1;
        out[i] = c;
    }
    return 0;
}

static unsigned length(const uint16_t *s)
{
    unsigned n = 0;
    while (n < TEXT_LIMIT && s[n])
        n++;
    return n;
}

/* Two seven-bit cell offsets and one row bit, bound to the committed text. */
unsigned fields_selection(const struct fields *f)
{
    unsigned r = f->active, a = f->anchor[r], b = f->cursor[r];
    return (r<<14) | ((a < b ? b : a)<<7) | (a < b ? a : b);
}

int fields_copy(const struct field_text *text, unsigned selection, uint16_t *out)
{
    unsigned row = selection>>14, hi = (selection>>7)&127, lo = selection&127;
    if (row > 1 || lo > hi || hi > length(text->line[row]))
        return -1;
    if (out && lo != hi) {
        memset(out, 0, sizeof text->line[0]);
        memcpy(out, text->line[row]+lo, (hi-lo)*sizeof *out);
    }
    return 0;
}

void fields_set(struct fields *f, unsigned row, const uint16_t *text)
{
    memcpy(f->text.line[row], text, sizeof f->text.line[row]);
    f->cursor[row] = f->anchor[row] = length(text);
}

static int replace(struct fields *f, unsigned lo, unsigned hi, const uint16_t *src)
{
    unsigned row = f->active;
    uint16_t *s = f->text.line[row];
    unsigned n = length(s), add = length(src);
    if (n-(hi-lo)+add > TEXT_LIMIT)
        return -1;
    memmove(s+lo+add, s+hi, (n-hi)*sizeof *s);
    memcpy(s+lo, src, add*sizeof *s);
    unsigned end = n-(hi-lo)+add;
    memset(s+end, 0, (TEXT_LIMIT+1-end)*sizeof *s);
    f->cursor[row] = f->anchor[row] = lo+add;
    return 0;
}

int fields_event(struct fields *f, struct message m)
{
    if (m.op == PRESS) {
        if (m.y < TOP || (m.y-TOP)%STEP >= HEIGHT || (m.y-TOP)/STEP > 1)
            return 0;
        unsigned row = f->active = (m.y-TOP)/STEP;
        unsigned pos = f->start[row];
        if (m.x > LEFT+INSET)
            pos += (m.x-LEFT-INSET+CELL_W/2)/CELL_W;
        unsigned n = length(f->text.line[row]);
        f->cursor[row] = f->anchor[row] = pos < n ? pos : n;
        return 0;
    }
    if (m.op == ACTIVATE || (m.op == FIELD_KEY && m.x == 15)) {
        f->active ^= 1;
        return 0;
    }
    if (m.op != FIELD_KEY)
        return 0;
    unsigned r = f->active, pos = f->cursor[r], a = f->anchor[r];
    unsigned lo = pos < a ? pos : a, hi = pos < a ? a : pos;
    const uint16_t *s = f->text.line[r];
    unsigned n = length(s), shift = m.y & SHIFT_MASK;
    const uint16_t empty[] = {0};
    if (m.y & CTRL_MASK) {
        if (m.x == 30) {
            f->anchor[r] = 0;
            f->cursor[r] = n;
        } else if ((m.x == 46 || m.x == 45) && hi > lo) {
            memcpy(f->clip, s+lo, (hi-lo)*sizeof *s);
            f->clip[hi-lo] = 0;
            if (m.x == 45)
                return replace(f, lo, hi, empty);
        } else if (m.x == 47 && f->clip[0])
            return replace(f, lo, hi, f->clip);
        return 0;
    }
    switch (m.x) {
    case 102: pos = 0; break;
    case 107: pos = n; break;
    case 105: pos = !shift && lo != hi ? lo : pos ? pos-1 : 0; break;
    case 106: pos = !shift && lo != hi ? hi : pos < n ? pos+1 : n; break;
    case 14: case 111:
        if (lo == hi) {
            if (m.x == 14 && lo)
                lo--;
            if (m.x == 111 && hi < n)
                hi++;
        }
        return replace(f, lo, hi, empty);
    default: {
        uint32_t bytes;
        unsigned size = term_key(m.x, m.y, &bytes);
        char input[] = {(char)bytes, (char)(bytes>>8), 0};
        uint16_t decoded[TEXT_LIMIT+1];
        if (size && size <= 2 && !field_decode(decoded, input))
            return replace(f, lo, hi, decoded);
        return 0;
    }
    }
    f->cursor[r] = pos;
    if (!shift)
        f->anchor[r] = pos;
    return 0;
}

void fields_draw(struct fields *f, struct gfx_surface *s)
{
    gfx_fill(s, 0x192640);
    unsigned width = s->width-2*LEFT, cols = (width-2*INSET)/CELL_W;
    for (unsigned r = 0; r < 2; r++) {
        unsigned y = TOP+r*STEP, pos = f->cursor[r], a = f->anchor[r];
        unsigned n = length(f->text.line[r]);
        unsigned start = f->start[r];
        if (start > pos || n < cols)
            start = n < cols ? 0 : pos;
        if (pos >= start+cols)
            start = pos-cols+1;
        f->start[r] = start;
        gfx_draw_text(s, &gfx_font_5x7, r ? "Second" : "First", LEFT, y-20, 0xffffff, 2);
        gfx_fill_rect(s, LEFT, y, width, HEIGHT, r == f->active ? 0x41e0b0 : 0x64748b);
        gfx_fill_rect(s, LEFT+2, y+2, width-4, HEIGHT-4, 0x0b162b);
        for (unsigned i = start; i < n && i-start < cols; i++) {
            unsigned x = LEFT+INSET+(i-start)*CELL_W;
            if ((i < pos) != (i < a))
                gfx_fill_rect(s, x, y+8, CELL_W, CELL_H, 0x2454a0);
            term_glyph(s, f->text.line[r][i], x, y+8, 0xffffff);
        }
        if (r == f->active)
            gfx_fill_rect(s, LEFT+INSET+(pos-start)*CELL_W, y+8, 2, CELL_H, 0x41e0b0);
    }
    gfx_draw_text(s, &gfx_font_5x7, "Tab: switch   Ctrl+A/C/X/V: select/copy/cut/paste",
                  LEFT, TOP+STEP+HEIGHT+20, 0x93c5fd, 1);
}

/* Each client runs in its own process. */
static struct fields editor;

struct fields *fields_client(void)
{
    return &editor;
}

int fields_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    (void)state;
    if (m.op != PRESS || (m.x >= LEFT && m.x < s->width-LEFT))
        fields_event(&editor, m);
    fields_draw(&editor, s);
    return 0;
}
