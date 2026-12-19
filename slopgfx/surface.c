#include <stdint.h>
#include "surface.h"

static int valid(const struct gfx_surface *s)
{
    return s && s->pixels && !((uintptr_t)s->pixels % 4) &&
           s->width && s->width <= 4096 && s->height && s->height <= 2160 &&
           s->bits_per_pixel == 32 && !(s->stride % 4) && s->stride >= 4*s->width &&
           s->red.offset == 16 && s->green.offset == 8 && s->blue.offset == 0 &&
           s->red.length == 8 && s->green.length == 8 && s->blue.length == 8;
}

int surface_frame(struct canvas *c, struct gfx_surface *out, struct surface_event e)
{
    if (!c || !c->update || !valid(&c->image) || !valid(out) ||
        c->image.pixels == out->pixels || (unsigned)e.action > SURFACE_ACTIVATE)
        return -1;
    struct gfx_surface *src = &c->image;
    unsigned w = out->width, h = out->height;
    if (w*src->height > h*src->width)
        w = h*src->width/src->height;
    else
        h = w*src->height/src->width;
    if (!w || !h)
        return -1;
    unsigned left = (out->width-w)/2, top = (out->height-h)/2;
    int deliver = 1;
    if (e.action == SURFACE_PRESS) {
        if (e.x >= out->width || e.y >= out->height)
            return -1;
        if (e.x < left || e.x >= left+w || e.y < top || e.y >= top+h)
            deliver = 0;
        else {
            e.x = (e.x-left)*src->width/w;
            e.y = (e.y-top)*src->height/h;
        }
    }
    struct gfx_surface view = *src;
    if (deliver && c->update(&view, e, c->state))
        return -1;
    gfx_fill(out, 0x0b162b);
    for (unsigned y = 0; y < h; y++) {
        const uint32_t *from = (const uint32_t *)(src->pixels +
            (size_t)(y*src->height/h)*src->stride);
        uint32_t *to = (uint32_t *)(out->pixels + (size_t)(top+y)*out->stride) + left;
        for (unsigned x = 0; x < w; x++)
            to[x] = from[x*src->width/w];
    }
    return 0;
}
