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
