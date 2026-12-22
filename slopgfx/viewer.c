/* A viewport on a single decoded image. No allocation at any zoom. */
#include <stdio.h>

#include "font.h"
#include "viewer.h"

enum viewer_action viewer_event(enum viewer_action previous, unsigned type,
                                unsigned code, int value)
{
    if (!type && !code) /* SYN_REPORT */
        return VIEW_IGNORE;
    if (previous == VIEW_DROPPED || (!type && code == 3)) /* SYN_DROPPED */
        return VIEW_DROPPED;
    if (type != 1 || (value != 1 && value != 2))
        return VIEW_IGNORE;
    if (value == 2 && code != 103 && code != 105 && code != 106 && code != 108)
        return VIEW_IGNORE;
    if (code == 1 || code == 16) /* Escape or Q */
        return VIEW_EXIT;
    return code == 60 ? VIEW_SWITCH : VIEW_KEY;
}

static unsigned limit(unsigned size, unsigned screen)
{
    return size > screen ? size-screen : 0;
}

static void reset(struct viewer *v, unsigned native)
{
    struct image_rect r = gfx_image_rect(v->screen, v->image, native);
    v->native = native;
    v->zoom = 1;
    v->width = r.width;
    v->height = r.height;
    v->x = limit(r.width, v->screen->width)/2;
    v->y = limit(r.height, v->screen->height)/2;
}

int viewer_init(struct viewer *v, struct gfx_surface *s, const struct gfx_image *image)
{
    if (!s || s->width > 4096 || s->height > 2160)
        return -1;
    *v = (struct viewer){.image = image, .screen = s, .help = 1};
    reset(v, 0);
    return v->width ? 0 : -1;
}

/* Preserve the centre of the current crop unless a new edge intervenes. */
static unsigned zoom_axis(unsigned pos, unsigned size, unsigned screen, int in)
{
    unsigned max = limit(in ? size*2 : size/2, screen);
    if (size <= screen)
        return max/2;
    unsigned centre = pos + screen/2;
    centre = in ? centre*2 : centre/2;
    unsigned start = centre > screen/2 ? centre-screen/2 : 0;
    return start < max ? start : max;
}

static unsigned pan(unsigned pos, unsigned size, unsigned screen, int forward)
{
    unsigned max = limit(size, screen), step = screen/8 + (screen < 8);
    if (forward)
        return max-pos > step ? pos+step : max;
    return pos > step ? pos-step : 0;
}

int viewer_key(struct viewer *v, unsigned code)
{
    unsigned w = v->screen->width, h = v->screen->height;
    unsigned x = v->x, y = v->y;
    switch (code) {
    case 33: case 11: reset(v, 0); return 1; /* F or 0 */
    case 2: reset(v, 1); return 1;           /* 1: actual size */
    case 35: v->help ^= 1; return 1;         /* H */
    case 102: /* Home */
        v->x = limit(v->width, w)/2;
        v->y = limit(v->height, h)/2;
        break;
    case 105: case 106:
        v->x = pan(x, v->width, w, code == 106);
        break;
    case 103: case 108:
        v->y = pan(y, v->height, h, code == 108);
        break;
    case 13: case 78: case 12: case 74: { /* =/+ and -, including keypad */
        int in = code == 13 || code == 78;
        if (in ? v->zoom == 16 : v->zoom == 1)
            return 0;
        v->x = zoom_axis(x, v->width, w, in);
        v->y = zoom_axis(y, v->height, h, in);
        v->zoom = in ? v->zoom*2 : v->zoom/2;
        v->width = in ? v->width*2 : v->width/2;
        v->height = in ? v->height*2 : v->height/2;
        return 1;
    }
    default: return 0;
    }
    return x != v->x || y != v->y;
}

int viewer_draw(const struct viewer *v)
{
    struct gfx_surface *s = v->screen;
    if (gfx_image_crop(s, v->image, v->width, v->height, v->x, v->y))
        return -1;
    if (v->help && s->height >= 32) {
        char status[128];
        int n = snprintf(status, sizeof status,
                         "%ux%u  %s x%u   +/- zoom   Arrows pan   Home centre   F fit   1 actual   H hide   Esc exit",
                         v->image->width, v->image->height, v->native ? "Actual" : "Fit", v->zoom);
        if (n < 0 || (size_t)n >= sizeof status)
            return -1;
        unsigned scale = s->width >= (unsigned)n*12+16 ? 2 : 1;
        gfx_fill_rect(s, 0, s->height-32, s->width, 32, 0x101827);
        gfx_draw_text(s, &gfx_font_5x7, status, 8, s->height-16-4*scale, 0x5eead4, scale);
    }
    return 0;
}
