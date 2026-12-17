#ifndef SLOPGFX_DESKTOP_H
#define SLOPGFX_DESKTOP_H

#include "scene.h"

struct desktop {
    struct scene scene;
    struct plane display;
    int x, y, old_x, old_y, dx, dy;
    int grab, offset_x, offset_y, button, dropped;
    uint32_t *storage;
};

int desktop_init(struct desktop *d, struct plane display);
void desktop_destroy(struct desktop *d);
/* Feed one mouse event. Changes take effect at SYN_REPORT. */
void desktop_mouse(struct desktop *d, unsigned type, unsigned code, int value);
void desktop_present(struct desktop *d);
int desktop_session(void);

#endif
