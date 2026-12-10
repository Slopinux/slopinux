#ifndef SLOPGFX_FONT_H
#define SLOPGFX_FONT_H

#include "gfx.h"

/*
 * An original 5x7 bitmap font for printable ASCII (32..126), rendered in 6x8
 * cells (one blank column and one blank row between glyphs). Capital letters
 * occupy rows 0..5, lowercase letters sit on a five-row x-height ending on
 * row 5 and use row 6 for one-row descenders. Each row uses the least-significant five bits, one bit per
 * pixel. No font file or third-party glyph table is used.
 */
struct gfx_font {
    unsigned int glyph_width;
    unsigned int glyph_height;
    unsigned int advance;
    unsigned int line_height;
    unsigned int first;
    unsigned int count;
    const unsigned char *rows;
};

extern const struct gfx_font gfx_font_5x7;

/* Glyph rows for a byte, or the '?' glyph for anything outside printable ASCII. */
const unsigned char *gfx_font_glyph(const struct gfx_font *font, unsigned char c);

/* Draw one glyph at (x, y); pixels outside the surface are clipped. */
void gfx_draw_glyph(struct gfx_surface *surface, const struct gfx_font *font,
                    unsigned char c, unsigned int x, unsigned int y,
                    unsigned int color, unsigned int scale);

/* Width and height in pixels of the box a string (including newlines) inks at
 * a scale: the blank column after the last glyph of a line and the blank row
 * under the last line are not counted, so the box can be centred exactly.
 * Values that do not fit an unsigned int saturate at the largest unsigned int. */
unsigned int gfx_text_width(const struct gfx_font *font, const char *text,
                            unsigned int scale);
unsigned int gfx_text_height(const struct gfx_font *font, const char *text,
                             unsigned int scale);

/* Draw text at (x, y); newlines restart at x and move down one line. */
void gfx_draw_text(struct gfx_surface *surface, const struct gfx_font *font,
                   const char *text, unsigned int x, unsigned int y,
                   unsigned int color, unsigned int scale);

#endif
