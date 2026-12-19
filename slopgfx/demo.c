#include "app.h"
#include "surface.h"

/* Shared by the original full-screen demo and its windowed port. */
void demo_draw(struct gfx_surface *s, unsigned phase)
{
    static const unsigned colors[] = {
        0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
        0xff00ff, 0xff0000, 0x0000ff, 0x000000
    };
    for (unsigned i = 0; i < 8; i++) {
        unsigned x = (unsigned)((unsigned long)s->width*i/8);
        unsigned end = (unsigned)((unsigned long)s->width*(i+1)/8);
        gfx_fill_rect(s, x, 0, end-x, s->height, gfx_pack(s, colors[(i+phase)%8]));
    }
    gfx_line(s, 0, 0, (int)s->width-1, (int)s->height-1, gfx_pack(s, 0xffffff));
}

static int update(struct gfx_surface *s, struct surface_event e, void *data)
{
    unsigned *phase = data;
    if (e.action == SURFACE_PRESS)
        *phase = e.x*8/s->width;
    if (e.action == SURFACE_ACTIVATE)
        *phase = (*phase+1)%8;
    demo_draw(s, *phase);
    return 0;
}

int demo_frame(struct gfx_surface *s, struct message m, unsigned *phase)
{
    /* One client process per window. This canvas survives slot rotation. */
    static uint32_t pixels[320*180];
    struct canvas c = {
        {(unsigned char *)pixels,320,180,320*4,32,{16,8},{8,8},{0,8}},
        phase, update
    };
    struct surface_event event = {SURFACE_DRAW,0,0};
    if (m.op == PRESS)
        event = (struct surface_event){SURFACE_PRESS,m.x,m.y};
    else if (m.op == ACTIVATE)
        event.action = SURFACE_ACTIVATE;
    else if (m.op != CONFIGURE)
        return -1;
    return surface_frame(&c, s, event);
}
