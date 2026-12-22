#include "widgets.h"
#include "font.h"

void ui_focus_ring(struct gfx_surface *s, const struct ui_button *b)
{
    if (!b->enabled || b->width < 4 || b->height < 4 ||
        b->x >= s->width || b->width > s->width-b->x ||
        b->y >= s->height || b->height > s->height-b->y)
        return;
    gfx_fill_rect(s, b->x, b->y, b->width, 2, b->foreground);
    gfx_fill_rect(s, b->x, b->y+b->height-2, b->width, 2, b->foreground);
    gfx_fill_rect(s, b->x, b->y, 2, b->height, b->foreground);
    gfx_fill_rect(s, b->x+b->width-2, b->y, 2, b->height, b->foreground);
}

int ui_hit(const struct ui_button *b, unsigned x, unsigned y)
{
    return b->enabled && x >= b->x && x-b->x < b->width &&
           y >= b->y && y-b->y < b->height;
}

void ui_draw_button(struct gfx_surface *s, const struct ui_button *b)
{
    gfx_fill_rect(s, b->x, b->y, b->width, b->height,
                  b->enabled ? b->background : 0x64748b);
    if (!b->label)
        return;
    unsigned w = gfx_text_width(&gfx_font_5x7, b->label, b->scale);
    unsigned h = gfx_text_height(&gfx_font_5x7, b->label, b->scale);
    if (w <= b->width && h <= b->height)
        gfx_draw_text(s, &gfx_font_5x7, b->label, b->x+(b->width-w)/2,
                      b->y+(b->height-h)/2, b->foreground, b->scale);
}
