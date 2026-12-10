/* Small framebuffer drawing primitives for the display workstream (D-123). */

#include <stddef.h>

#include "gfx.h"

static unsigned int channel(unsigned int value, unsigned int length,
                            unsigned int offset)
{
    unsigned int mask;

    if (length == 0 || length > 8 || offset >= 32 || offset + length > 32)
        return 0;
    mask = (1U << length) - 1U;
    return ((value >> (8U - length)) & mask) << offset;
}

unsigned int gfx_pack(const struct gfx_surface *surface, unsigned int rgb)
{
    unsigned int red = (rgb >> 16) & 0xffU;
    unsigned int green = (rgb >> 8) & 0xffU;
    unsigned int blue = rgb & 0xffU;

    return channel(red, surface->red.length, surface->red.offset) |
           channel(green, surface->green.length, surface->green.offset) |
           channel(blue, surface->blue.length, surface->blue.offset);
}

int gfx_parse_color(const char *text, unsigned int *rgb)
{
    unsigned int value = 0;
    int i;

    if (text == NULL || rgb == NULL)
        return -1;
    for (i = 0; i < 6; i++) {
        unsigned int digit;

        if (text[i] >= '0' && text[i] <= '9')
            digit = (unsigned int)(text[i] - '0');
        else if (text[i] >= 'a' && text[i] <= 'f')
            digit = (unsigned int)(text[i] - 'a' + 10);
        else if (text[i] >= 'A' && text[i] <= 'F')
            digit = (unsigned int)(text[i] - 'A' + 10);
        else
            return -1;
        value = (value << 4) | digit;
    }
    if (text[6] != '\0')
        return -1;
    *rgb = value;
    return 0;
}

void gfx_fill_rect(struct gfx_surface *surface, unsigned int x, unsigned int y,
                   unsigned int width, unsigned int height, unsigned int color)
{
    unsigned int row;

    if (surface == NULL || surface->pixels == NULL || surface->bits_per_pixel != 32)
        return;
    if (x >= surface->width || y >= surface->height || width == 0 || height == 0)
        return;
    if (width > surface->width - x)
        width = surface->width - x;
    if (height > surface->height - y)
        height = surface->height - y;

    for (row = y; row < y + height; row++) {
        unsigned int *pixels = (unsigned int *)(surface->pixels +
                                                (size_t)row * surface->stride +
                                                (size_t)x * 4);
        unsigned int column;

        for (column = 0; column < width; column++)
            pixels[column] = color;
    }
}

void gfx_fill(struct gfx_surface *surface, unsigned int color)
{
    if (surface == NULL)
        return;
    gfx_fill_rect(surface, 0, 0, surface->width, surface->height, color);
}

static void put_pixel(struct gfx_surface *surface, int x, int y, unsigned int color)
{
    if (x < 0 || y < 0 || (unsigned int)x >= surface->width ||
        (unsigned int)y >= surface->height)
        return;
    *(unsigned int *)(surface->pixels + (size_t)y * surface->stride +
                     (size_t)x * 4) = color;
}

static int clip_code(long long x, long long y, long long width, long long height)
{
    int code = 0;

    if (y < 0)
        code |= 1;
    else if (y >= height)
        code |= 2;
    if (x < 0)
        code |= 4;
    else if (x >= width)
        code |= 8;
    return code;
}

void gfx_line(struct gfx_surface *surface, int x0, int y0, int x1, int y1,
              unsigned int color)
{
    long long ax = x0;
    long long ay = y0;
    long long bx = x1;
    long long by = y1;
    long long width;
    long long height;
    int code_a;
    int code_b;

    if (surface == NULL || surface->pixels == NULL || surface->bits_per_pixel != 32 ||
        surface->width == 0 || surface->height == 0)
        return;
    width = surface->width;
    height = surface->height;
    code_a = clip_code(ax, ay, width, height);
    code_b = clip_code(bx, by, width, height);
    while (code_a != 0 || code_b != 0) {
        int code;
        long long nx;
        long long ny;

        if ((code_a & code_b) != 0)
            return;
        code = code_a != 0 ? code_a : code_b;
        if ((code & 1) != 0) {
            ny = 0;
            nx = ax + (bx - ax) * (0 - ay) / (by - ay);
        } else if ((code & 2) != 0) {
            ny = height - 1;
            nx = ax + (bx - ax) * (height - 1 - ay) / (by - ay);
        } else if ((code & 4) != 0) {
            nx = 0;
            ny = ay + (by - ay) * (0 - ax) / (bx - ax);
        } else {
            nx = width - 1;
            ny = ay + (by - ay) * (width - 1 - ax) / (bx - ax);
        }
        if (code == code_a) {
            ax = nx;
            ay = ny;
            code_a = clip_code(ax, ay, width, height);
        } else {
            bx = nx;
            by = ny;
            code_b = clip_code(bx, by, width, height);
        }
    }

    {
        int ix0 = (int)ax;
        int iy0 = (int)ay;
        int ix1 = (int)bx;
        int iy1 = (int)by;
        int dx = ix0 < ix1 ? ix1 - ix0 : ix0 - ix1;
        int dy = iy0 < iy1 ? iy1 - iy0 : iy0 - iy1;
        int sx = ix0 < ix1 ? 1 : -1;
        int sy = iy0 < iy1 ? 1 : -1;
        long long error = (long long)dx - dy;

        for (;;) {
            long long twice;

            put_pixel(surface, ix0, iy0, color);
            if (ix0 == ix1 && iy0 == iy1)
                break;
            twice = 2 * error;
            if (twice > -dy) {
                error -= dy;
                ix0 += sx;
            }
            if (twice < dx) {
                error += dx;
                iy0 += sy;
            }
        }
    }
}
