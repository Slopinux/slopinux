/* Non-interlaced, 8-bit PNG. The complete file is already bounded in image.c. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "image.h"
#include "inflate.h"

struct png {
    unsigned w, h, type, channels, entries, transparent;
    unsigned char palette[256][3], opacity[256], key[3];
    size_t compressed;
};

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (unsigned)p[2]<<8 | p[3];
}

static uint32_t checksum(const unsigned char *p, size_t n)
{
    uint32_t crc = ~0u;
    while (n--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; i++)
            crc = (crc>>1) ^ ((crc&1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

static int parse(struct png *p, unsigned char *data, size_t length)
{
    if (!data || length < 8 || length > GFX_IMAGE_MAX_BYTES ||
        memcmp(data, "\211PNG\r\n\032\n", 8))
        return -1;
    int idat = 0, ended = 0;
    size_t at = 8;
    memset(p->opacity, 255, sizeof p->opacity);
    while (length-at >= 12) {
        size_t n = be32(data+at);
        const unsigned char *tag = data+at+4, *body = tag+4;
        if (n > length-at-12 || checksum(tag, n+4) != be32(body+n))
            return -1;
        for (unsigned i = 0; i < 4; i++)
            if ((tag[i]|32) < 'a' || (tag[i]|32) > 'z')
                return -1;
        /* PNG 3: a lowercase third letter follows unknown chunk rules. */
        at += n+12;
        if (!p->w) {
            if (memcmp(tag, "IHDR", 4) || n != 13 || body[8] != 8 ||
                body[10] || body[11] || body[12])
                return -1;
            p->w = be32(body);
            p->h = be32(body+4);
            p->type = body[9];
            static const unsigned channels[] = {1,0,3,1,2,0,4};
            if (!p->h || !p->w || p->w > GFX_IMAGE_MAX_PIXELS/p->h ||
                p->type > 6 || !channels[p->type])
                return -1;
            p->channels = channels[p->type];
        } else if (!memcmp(tag, "IDAT", 4)) {
            if (ended || (p->type == 3 && !p->entries))
                return -1;
            idat = 1;
            /* The destination always ends before the next chunk header. */
            memmove(data+p->compressed, body, n);
            p->compressed += n;
        } else if (!memcmp(tag, "IEND", 4)) {
            return idat && !n && at == length ? 0 : -1;
        } else if (!memcmp(tag, "PLTE", 4)) {
            if (idat || p->entries || p->transparent || p->type == 0 || p->type == 4 ||
                !n || n%3 || n > sizeof p->palette)
                return -1;
            p->entries = n/3;
            memcpy(p->palette, body, n);
        } else if (!memcmp(tag, "tRNS", 4)) {
            if (idat || p->transparent || p->type > 3 || !n)
                return -1;
            p->transparent = 1;
            if (p->type == 3) {
                if (n > p->entries)
                    return -1;
                memcpy(p->opacity, body, n);
            } else {
                if (n != 2*p->channels)
                    return -1;
                /* Only the low byte is significant for 8-bit samples. */
                for (unsigned i = 0; i < p->channels; i++)
                    p->key[i] = body[2*i+1];
            }
        } else {
            if (!(tag[0]&32))
                return -1;
            ended = idat;
        }
    }
    return -1;
}

static int paeth(int a, int b, int c)
{
    int estimate = a+b-c;
    int da = abs(estimate-a), db = abs(estimate-b), dc = abs(estimate-c);
    return da <= db && da <= dc ? a : db <= dc ? b : c;
}

static int pixels(const struct png *p, unsigned char *raw, unsigned char *rgb, unsigned bg)
{
    size_t bytes = p->w*p->channels;
    for (unsigned y = 0; y < p->h; y++) {
        unsigned filter = *raw++;
        if (filter > 4)
            return -1;
        const unsigned char *prev = y ? raw-bytes-1 : NULL;
        for (size_t i = 0; i < bytes; i++) {
            int a = i >= p->channels ? raw[i-p->channels] : 0;
            int b = prev ? prev[i] : 0;
            int c = prev && i >= p->channels ? prev[i-p->channels] : 0;
            raw[i] += filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a+b)/2 :
                      filter == 4 ? paeth(a,b,c) : 0;
        }
        for (unsigned x = 0; x < p->w; x++, raw += p->channels, rgb += 3) {
            const unsigned char *src = raw;
            unsigned alpha = 255;
            if (p->type == 3) {
                if (*raw >= p->entries)
                    return -1;
                src = p->palette[*raw];
                alpha = p->opacity[*raw];
            } else if (p->type == 4 || p->type == 6) {
                alpha = raw[p->channels-1];
            } else if (p->transparent && !memcmp(src, p->key, p->channels)) {
                alpha = 0;
            }
            for (unsigned i = 0; i < 3; i++) {
                unsigned fg = src[p->type == 0 || p->type == 4 ? 0 : i];
                unsigned back = (bg >> (16-8*i)) & 255;
                rgb[i] = (fg*alpha + back*(255-alpha) + 127)/255;
            }
        }
    }
    return 0;
}

int gfx_image_parse_png(unsigned char *data, size_t length, unsigned background,
                        struct gfx_image *image, char *error, size_t error_size)
{
    if (!image)
        return -1;
    *image = (struct gfx_image){0};
    struct png p = {0};
    const char *why = "invalid chunks or unsupported format";
    if (!parse(&p, data, length)) {
        size_t size = (size_t)p.w*p.h*3, filtered = (1+(size_t)p.w*p.channels)*p.h;
        unsigned char *raw = malloc(filtered), *rgb = NULL;
        why = "out of memory";
        if (raw && gfx_inflate(data, p.compressed, raw, filtered)) {
            why = "invalid compressed data";
        } else if (raw && (rgb = malloc(size))) {
            if (!pixels(&p, raw, rgb, background)) {
                free(raw);
                *image = (struct gfx_image){p.w,p.h,rgb,size,background};
                return 0;
            }
            why = "invalid filter or palette index";
        }
        free(raw);
        free(rgb);
    }
    if (error && error_size)
        (void)snprintf(error, error_size, "PNG: %s", why);
    return -1;
}
