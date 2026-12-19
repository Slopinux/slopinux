#ifndef SLOPGFX_SURFACE_H
#define SLOPGFX_SURFACE_H

#include "gfx.h"

/* Source API for fixed-size software applications. The caller owns a
 * persistent XRGB8888 canvas. No display handles or protocol serials. */
enum surface_action { SURFACE_DRAW, SURFACE_PRESS, SURFACE_ACTIVATE };
struct surface_event {
    enum surface_action action;
    unsigned x, y;
};

struct canvas {
    struct gfx_surface image;
    void *state;
    int (*update)(struct gfx_surface *, struct surface_event, void *);
};

/* Aspect-fit with nearest-neighbour sampling. Clicks in the bars produce
 * no input. Return -1 on invalid geometry or application failure. */
int surface_frame(struct canvas *canvas, struct gfx_surface *output,
                  struct surface_event event);
void demo_draw(struct gfx_surface *s, unsigned phase);

#endif
