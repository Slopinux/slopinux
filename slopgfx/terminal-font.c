/* Original terminal bitmaps. Each row is five bits, high bit on the left. */
#include "terminal.h"
#include "font.h"

static const unsigned char latin[][7] = {
    /* Latin-1 supplement. Show soft hyphen as a hyphen in a fixed cell. */
    [0xa1]={4,0,4,4,4,4},         [u'¢']={4,14,20,20,14,4},
    [u'£']={6,9,8,28,8,31},       [u'¤']={0,17,14,10,14,17},
    [u'¥']={17,10,31,4,31,4},     [u'¦']={4,4,4,0,4,4,4},
    [u'§']={14,16,12,18,12,2,28}, [u'¨']={10},
    [u'©']={14,17,21,25,21,17,14},[u'ª']={6,2,6,6,0,14},
    [u'«']={0,5,10,20,10,5},      [u'¬']={0,0,31,1,1},
    [0xad]={0,0,0,14},            [u'®']={14,17,29,25,21,17,14},
    [u'¯']={31},                  [u'°']={6,9,6},
    [u'±']={0,4,31,4,0,31},       [u'²']={12,2,4,14},
    [u'³']={14,6,2,14},           [u'´']={2,4},
    [u'µ']={0,17,17,17,19,29,16}, [u'¶']={15,29,29,13,5,5,5},
    [u'·']={0,0,0,4},             [u'¸']={0,0,0,0,0,4,8},
    [u'¹']={4,12,4,14},           [u'º']={4,10,4,0,14},
    [u'»']={0,20,10,5,10,20},     [u'¼']={16,17,18,5,11,23,1},
    [u'½']={16,17,18,6,9,18,7},   [u'¾']={24,9,26,5,11,23,1},
    [u'¿']={4,0,4,8,17,14},

    [u'À']={8,4,14,17,31,17,17},  [u'Á']={2,4,14,17,31,17,17},
    [u'Â']={4,10,14,17,31,17,17}, [u'Ã']={10,20,14,17,31,17,17},
    [u'Ä']={10,0,14,17,31,17,17}, [u'Å']={4,10,4,14,17,31,17},
    [u'Æ']={15,20,20,31,20,23},   [u'Ç']={15,16,16,16,15,4,8},
    [u'È']={8,4,31,16,30,16,31},  [u'É']={2,4,31,16,30,16,31},
    [u'Ê']={4,10,31,16,30,16,31}, [u'Ë']={10,0,31,16,30,16,31},
    [u'Ì']={8,4,14,4,4,4,14},     [u'Í']={2,4,14,4,4,4,14},
    [u'Î']={4,10,14,4,4,4,14},    [u'Ï']={10,0,14,4,4,4,14},
    [u'Ð']={28,18,27,17,18,28},   [u'Ñ']={10,20,17,25,21,19,17},
    [u'Ò']={8,4,14,17,17,14,0},   [u'Ó']={2,4,14,17,17,14,0},
    [u'Ô']={4,10,14,17,17,14},    [u'Õ']={10,20,14,17,17,14},
    [u'Ö']={10,0,14,17,17,14},    [u'×']={0,17,10,4,10,17},
    [u'Ø']={15,19,21,21,25,30},   [u'Ù']={8,4,17,17,17,17,14},
    [u'Ú']={2,4,17,17,17,17,14},  [u'Û']={4,10,17,17,17,17,14},
    [u'Ü']={10,0,17,17,17,17,14}, [u'Ý']={2,4,17,10,4,4,4},
    [u'Þ']={16,30,17,17,30,16},   [u'ß']={12,18,20,18,17,22,16},

    [u'à']={8,4,0,14,2,14,15},    [u'á']={2,4,0,14,2,14,15},
    [u'â']={4,10,0,14,2,14,15},   [u'ã']={10,20,0,14,2,14,15},
    [u'ä']={10,0,14,1,15,17,15},  [u'å']={4,10,4,14,2,14,15},
    [u'æ']={0,26,5,15,20,15},     [u'ç']={0,14,16,16,14,4,8},
    [u'è']={8,4,0,14,31,16,14},   [u'é']={2,4,0,14,31,16,14},
    [u'ê']={4,10,0,14,31,16,14},  [u'ë']={10,0,14,17,31,16,14},
    [u'ì']={8,4,0,12,4,14},       [u'í']={2,4,0,12,4,14},
    [u'î']={4,10,0,12,4,14},      [u'ï']={10,0,12,4,4,14},
    [u'ð']={10,4,10,1,15,17,14},  [u'ñ']={10,20,0,30,17,17},
    [u'ò']={8,4,0,14,17,14},      [u'ó']={2,4,0,14,17,14},
    [u'ô']={4,10,0,14,17,14},     [u'õ']={10,20,0,14,17,14},
    [u'ö']={10,0,0,14,17,14},     [u'÷']={0,4,0,31,0,4},
    [u'ø']={0,15,19,21,25,30},    [u'ù']={8,4,0,17,17,15},
    [u'ú']={2,4,0,17,17,15},      [u'û']={4,10,0,17,17,15},
    [u'ü']={10,0,0,17,17,15},     [u'ý']={2,4,0,17,15,1,14},
    [u'þ']={16,16,30,17,17,30,16},[u'ÿ']={10,0,0,17,15,1,14},

    [u'Ą']={14,17,17,31,17,17,3}, [u'ą']={0,14,1,15,17,15,3},
    [u'Ć']={2,4,15,16,16,15,0},   [u'ć']={2,4,0,14,16,14,0},
    [u'Ę']={31,16,30,16,16,31,6}, [u'ę']={0,14,17,31,16,14,6},
    [u'Ł']={16,18,28,24,16,31,0}, [u'ł']={12,4,6,12,4,14,0},
    [u'Ń']={2,4,17,25,21,19,17},  [u'ń']={2,4,0,30,17,17,0},
    [u'Ś']={2,4,15,16,14,1,30},   [u'ś']={2,4,0,7,12,3,14},
    [u'Ź']={2,4,31,2,4,8,31},     [u'ź']={2,4,0,15,2,4,15},
    [u'Ż']={4,0,31,2,4,8,31},     [u'ż']={4,0,0,15,2,4,15},
};

static const unsigned char arrows[][7] = {
    {0,4,8,31,8,4}, {4,14,21,4,4,4}, {0,4,2,31,2,4}, {4,4,4,21,14,4},
    {0,0,10,31,10}, {4,14,21,4,21,14,4}
};

/* Extend strokes through the gutters between bitmap characters. For a
 * double corner, stop the inner rails early and extend the outer pair. */
enum { L = 1, R = 2, U = 4, D = 8 };
static int box(struct gfx_surface *s, uint16_t ch, unsigned x, unsigned y, uint32_t color)
{
    static const struct { uint16_t light, heavy, pair; unsigned arms; } shapes[] = {
        {u'─',u'━',u'═',L|R}, {u'│',u'┃',u'║',U|D},
        {u'┌',u'┏',u'╔',D|R}, {u'┐',u'┓',u'╗',D|L},
        {u'└',u'┗',u'╚',U|R}, {u'┘',u'┛',u'╝',U|L},
        {u'├',u'┣',u'╠',U|D|R}, {u'┤',u'┫',u'╣',U|D|L},
        {u'┬',u'┳',u'╦',L|R|D}, {u'┴',u'┻',u'╩',L|R|U},
        {u'┼',u'╋',u'╬',L|R|U|D}
    };
    for (unsigned i = 0; i < sizeof shapes/sizeof shapes[0]; i++) {
        unsigned a = shapes[i].arms;
        if (ch == shapes[i].pair) {
            for (unsigned j = 0; j < 2; j++) {
                unsigned h = (a & (j ? D : U)) ? 5 : 9;
                unsigned v = (a & (j ? R : L)) ? 7 : 11;
                if (a & L) gfx_fill_rect(s, x, y+5+4*j, h, 2, color);
                if (a & R) gfx_fill_rect(s, x+CELL_W-h, y+5+4*j, h, 2, color);
                if (a & U) gfx_fill_rect(s, x+3+4*j, y, 2, v, color);
                if (a & D) gfx_fill_rect(s, x+3+4*j, y+CELL_H-v, 2, v, color);
            }
            return 1;
        }
        if (ch != shapes[i].light && ch != shapes[i].heavy)
            continue;
        unsigned r = ch == shapes[i].heavy ? 2 : 1;
        if (a & L) gfx_fill_rect(s, x, y+8-r, 6+r, 2*r, color);
        if (a & R) gfx_fill_rect(s, x+6-r, y+8-r, 6+r, 2*r, color);
        if (a & U) gfx_fill_rect(s, x+6-r, y, 2*r, 8+r, color);
        if (a & D) gfx_fill_rect(s, x+6-r, y+8-r, 2*r, 8+r, color);
        return 1;
    }
    return 0;
}

static void block(struct gfx_surface *s, uint16_t ch, unsigned x, unsigned y, uint32_t color)
{
    unsigned w = CELL_W, h = CELL_H;
    if (ch == 0x2580 || ch == 0x2594)
        h = ch == 0x2580 ? CELL_H/2 : CELL_H/8;
    else if (ch <= 0x2588) {
        h = (ch-0x2580)*CELL_H/8;
        y += CELL_H-h;
    } else if (ch <= 0x258f)
        w = ((0x2590-ch)*CELL_W+4)/8;
    else if (ch == 0x2590 || ch == 0x2595) {
        w = ch == 0x2590 ? CELL_W/2 : (CELL_W+4)/8;
        x += CELL_W-w;
    } else if (ch <= 0x2593) {
        static const unsigned density[2][2] = {{0,2},{3,1}};
        for (unsigned j = 0; j < h; j++)
            for (unsigned i = 0; i < w; i++)
                if (density[j%2][i%2] < ch-0x2590u)
                    gfx_fill_rect(s, x+i, y+j, 1, 1, color);
        return;
    } else {
        /* Bits in reading order: upper left, upper right, lower left, lower right. */
        static const unsigned quadrants[] = {4,8,1,13,9,7,11,2,6,14};
        for (unsigned i = 0; i < 4; i++)
            if (quadrants[ch-0x2596] & (1u << i))
                gfx_fill_rect(s, x+i%2*w/2, y+i/2*h/2, w/2, h/2, color);
        return;
    }
    gfx_fill_rect(s, x, y, w, h, color);
}

void term_glyph(struct gfx_surface *s, uint16_t ch, unsigned x, unsigned y, uint32_t color)
{
    const unsigned char *rows = NULL;
    if (!s || x >= s->width || y >= s->height || ch == 0xa0)
        return;
    if (ch >= 0x2500 && ch <= 0x257f && box(s, ch, x, y, color))
        return;
    if (ch >= 0x2580 && ch <= 0x259f) {
        block(s, ch, x, y, color);
        return;
    }
    if (ch >= 0xa1 && ch < sizeof latin/sizeof latin[0])
        for (unsigned i = 0; i < sizeof latin[0]; i++)
            if (latin[ch][i]) {
                rows = latin[ch];
                break;
            }
    if (ch >= 0x2190 && ch <= 0x2195)
        rows = arrows[ch-0x2190];
    if (!rows) {
        gfx_draw_glyph(s, &gfx_font_5x7, ch > 126 ? '?' : ch, x, y, color, 2);
        return;
    }
    struct gfx_font font = gfx_font_5x7;
    font.first = 0;
    font.count = 1;
    font.rows = rows;
    gfx_draw_glyph(s, &font, 0, x, y, color, 2);
}
