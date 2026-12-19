#include "widgets.h"
#include "font.h"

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
