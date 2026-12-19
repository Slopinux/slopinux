#ifndef SLOPGFX_VIEWER_H
#define SLOPGFX_VIEWER_H

#include "image.h"

struct viewer {
    const struct gfx_image *image;
    struct gfx_surface *screen;
    unsigned width, height, x, y, zoom, native, help;
};

int viewer_init(struct viewer *v, struct gfx_surface *s, const struct gfx_image *image);
/* Return one if the frame changed. The seat handles exit and VT keys. */
int viewer_key(struct viewer *v, unsigned code);
int viewer_draw(const struct viewer *v);

#endif
