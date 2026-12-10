#ifndef SLOPGFX_GFX_H
#define SLOPGFX_GFX_H

#include <stddef.h>

/* A packed truecolour surface. Pixels are `stride` bytes apart per row. */
struct gfx_surface {
    unsigned char *pixels;
    unsigned int width;
    unsigned int height;
    unsigned int stride;
    unsigned int bits_per_pixel;
    struct {
        unsigned int offset;
        unsigned int length;
    } red, green, blue;
};

/* Pack an 0xRRGGBB colour into the surface's native pixel format. Invalid or
 * out-of-range driver bitfields pack as zero; fbdev_open rejects them before use. */
unsigned int gfx_pack(const struct gfx_surface *surface, unsigned int rgb);

/* Parse exactly six hexadecimal digits (no prefix). Returns 0 or -1. */
int gfx_parse_color(const char *text, unsigned int *rgb);

/* Fill the whole surface or a clipped rectangle with a packed colour. */
void gfx_fill(struct gfx_surface *surface, unsigned int color);
void gfx_fill_rect(struct gfx_surface *surface, unsigned int x, unsigned int y,
                   unsigned int width, unsigned int height, unsigned int color);

/* Bresenham line from (x0,y0) to (x1,y1), clipped at the surface edges. */
void gfx_line(struct gfx_surface *surface, int x0, int y0, int x1, int y1,
              unsigned int color);

#endif
