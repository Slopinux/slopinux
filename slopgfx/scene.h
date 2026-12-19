#ifndef SLOPGFX_SCENE_H
#define SLOPGFX_SCENE_H

#include <stddef.h>
#include <stdint.h>

/* Internal, opaque XRGB8888 buffers. Stride and capacity count pixels.
 * The owner retains each disjoint allocation until removal/replacement. */
struct plane {
    uint32_t *pixels;
    size_t capacity;
    int width, height, stride;
};

struct window {
    unsigned id;
    int x, y;
    struct plane image;
};

struct region { int left, top, right, bottom; };

struct scene {
    struct plane output;
    struct window stack[32]; /* back to front */
    struct region dirty[16];
    unsigned count, pending;
};

int scene_init(struct scene *s, struct plane output);
/* Insert on top or replace in place; zero is reserved for the desktop. */
int scene_put(struct scene *s, struct window w);
int scene_remove(struct scene *s, unsigned id);
/* Invalidate a half-open rectangle in output coordinates. */
void scene_damage(struct scene *s, struct region r);
/* Click raises the topmost hit. Return zero on a miss. */
unsigned scene_click(struct scene *s, int x, int y);
/* Return the number of output pixels visited, counting overlaps. */
size_t scene_render(struct scene *s);

#endif
