/* Windows BMP: BITMAPINFOHEADER, BITMAPV4HEADER and BITMAPV5HEADER.
 * Read little-endian fields explicitly; the DIB starts at byte 14. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "image.h"

static unsigned le16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static uint32_t le32(const unsigned char *p)
{
    return le16(p) | (uint32_t)le16(p+2) << 16;
}

static int reject(char *error, size_t size, const char *why)
{
    if (error && size)
        (void)snprintf(error, size, "BMP: %s", why);
    return -1;
}

static unsigned blend(unsigned fg, unsigned bg, unsigned alpha)
{
    return (fg * alpha + (bg & 255) * (255-alpha) + 127) / 255;
}

int gfx_image_parse_bmp(const unsigned char *data, size_t length, unsigned background,
                        struct gfx_image *image, char *error, size_t error_size)
{
    if (!image)
        return reject(error, error_size, "missing output");
    *image = (struct gfx_image){0};
    if (!data || length < 54 || length > GFX_IMAGE_MAX_BYTES ||
        data[0] != 'B' || data[1] != 'M' || le32(data+2) != length || le32(data+6))
        return reject(error, error_size, "invalid file header or size");

    unsigned offset = le32(data+10), dib = le32(data+14);
    if ((dib != 40 && dib != 108 && dib != 124) ||
        offset < 14+dib || offset > length || le16(data+26) != 1 || le32(data+46))
        return reject(error, error_size, "unsupported DIB, palette or pixel offset");
    if (dib == 124 && (le32(data+126) || le32(data+130)))
        return reject(error, error_size, "colour profiles are unsupported");

    unsigned width = le32(data+18), height = le32(data+22);
    int top_down = (height >> 31) != 0;
    if (top_down)
        height = 0u-height;
    if (!width || !height || width > GFX_IMAGE_MAX_PIXELS/height)
        return reject(error, error_size, "dimensions out of range");

    unsigned bits = le16(data+28), compression = le32(data+30);
    int alpha = 0;
    if (compression == 3 && bits == 32) { /* BI_BITFIELDS */
        /* INFO has three masks after the header. V4/V5 include all four. */
        if (offset < 66 || le32(data+54) != 0xff0000 || le32(data+58) != 0xff00 ||
            le32(data+62) != 0xff)
            return reject(error, error_size, "unsupported RGB masks");
        if (dib >= 108 && le32(data+66)) {
            if (le32(data+66) != 0xff000000u)
                return reject(error, error_size, "unsupported alpha mask");
            alpha = 1;
        }
    } else if (compression || (bits != 24 && bits != 32)) {
        return reject(error, error_size, "expected 24/32-bit RGB or 32-bit bitfields");
    }

    /* The pixel cap bounds the products below, including four-byte row padding. */
    unsigned step = bits/8;
    size_t stride = ((size_t)width*step + 3) & ~(size_t)3;
    size_t bytes = stride*height;
    unsigned declared = le32(data+34);
    if (bytes != length-offset || (declared && declared != bytes))
        return reject(error, error_size, "invalid pixel data size");
    size_t size = (size_t)width*height*3;
    unsigned char *rgb = malloc(size);
    if (!rgb)
        return reject(error, error_size, "out of memory");
    for (unsigned y = 0; y < height; y++) {
        const unsigned char *p = data + offset + (top_down ? y : height-1-y)*stride;
        unsigned char *out = rgb + (size_t)y*width*3;
        for (unsigned x = 0; x < width; x++, p += step, out += 3) {
            /* BI_RGB's fourth byte is reserved, often zero in opaque images. */
            if (alpha) {
                out[0] = blend(p[2], background >> 16, p[3]);
                out[1] = blend(p[1], background >> 8, p[3]);
                out[2] = blend(p[0], background, p[3]);
            } else {
                out[0] = p[2];
                out[1] = p[1];
                out[2] = p[0];
            }
        }
    }
    *image = (struct gfx_image){width, height, rgb, size, background};
    return 0;
}
