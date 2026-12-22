#ifndef SLOPGFX_VIEWER_H
#define SLOPGFX_VIEWER_H

#include "image.h"

struct viewer {
    const struct gfx_image *image;
    struct gfx_surface *screen;
    unsigned width, height, x, y, zoom, native, help;
};

enum viewer_action { VIEW_IGNORE, VIEW_DROPPED, VIEW_KEY, VIEW_EXIT, VIEW_SWITCH };
/* Pass the preceding action across reads, initially VIEW_IGNORE. */
enum viewer_action viewer_event(enum viewer_action previous, unsigned type,
                                unsigned code, int value);
int viewer_init(struct viewer *v, struct gfx_surface *s, const struct gfx_image *image);
/* Return one if the frame changed. The seat handles exit and VT keys. */
int viewer_key(struct viewer *v, unsigned code);
int viewer_draw(const struct viewer *v);

#endif
