/* Server-owned panel. Menu pixels are composited last, never sent to a client. */
#include "desktop.h"
#include "font.h"

enum { APPS = 120, MENU_W = 272, ROW = 40, HEADER = 36,
       MENU_H = HEADER + MENU_EXIT*ROW + 4 };

static struct gfx_surface surface(struct plane p)
{
    return (struct gfx_surface){(unsigned char *)p.pixels, p.width, p.height,
                                p.stride*4U, 32, {16,8}, {8,8}, {0,8}};
}

static void text(struct gfx_surface *s, int x, int y, const char *str, int scale)
{
    gfx_draw_text(s, &gfx_font_5x7, str, x, y, 0xf3f8ff, scale);
}

static int origin(const struct desktop *d)
{
    return d->grant ? 256 : 0;
}

static int task_width(const struct desktop *d)
{
    int width = (d->display.width-origin(d)-APPS)/WINDOWS;
    return width > 176 ? 176 : width;
}

void panel_draw(struct desktop *d)
{
    struct gfx_surface s = surface(d->scene.stack[0].image);
    int start = origin(d), width = task_width(d);
    gfx_fill_rect(&s, 0, 0, s.width, BAR, 0x121f36);
    if (d->grant) {
        gfx_fill_rect(&s, 0, 0, start, BAR, 0x7d4017);
        text(&s, 10, 11, d->grant == 1 ? "#1" : "#2", 2);
        text(&s, 46, 11, d->invoke ? "Act / F8: revoke" : "Read / F8: revoke", 2);
    }
    gfx_fill_rect(&s, start, 0, APPS-2, BAR, d->menu ? 0x087f85 : 0x192640);
    for (int i = 0; i < 3; i++)
        gfx_fill_rect(&s, start+10, 11+6*i, 16, 2, 0x76ebce);
    text(&s, start+34, 11, "Apps", 2);
    text(&s, start+93, 15, "F1", 1);
    for (int i = 0; i < WINDOWS; i++) {
        if (!d->titles[i])
            continue;
        int x = start+APPS+i*width;
        int focus = desktop_focus(d) == (unsigned)i+1;
        int hidden = d->hidden[i].id != 0;
        gfx_fill_rect(&s, x, 2, width-2, BAR-4, focus ? 0x315576 : 0x1e304b);
        char number[] = "1";
        number[0] += i;
        text(&s, x+8, 11, number, 2);
        if (width >= 94)
            text(&s, x+26, width >= 156 ? 11 : 15, d->titles[i], width >= 156 ? 2 : 1);
        gfx_fill_rect(&s, x+5, BAR-4, hidden ? 12 : width-12, 3,
                      hidden ? 0x92a6bd : focus ? 0x76ebce : 0x739ddd);
    }
    scene_damage(&d->scene, (struct region){0,0,d->display.width,BAR});
    /* A grant change moves the menu. Invalidate both possible positions. */
    if (d->menu)
        scene_damage(&d->scene, (struct region){0,BAR,256+MENU_W,BAR+MENU_H});
}

static int full(const struct desktop *d)
{
    for (int i = 0; i < WINDOWS; i++)
        if (!d->titles[i])
            return 0;
    return 1;
}

void desktop_compose(struct desktop *d)
{
    scene_render(&d->scene);
    if (!d->menu)
        return;
    struct gfx_surface s = surface(d->scene.output);
    int x = origin(d);
    gfx_fill_rect(&s, x, BAR, MENU_W, MENU_H, 0x354e6b);
    gfx_fill_rect(&s, x+1, BAR, MENU_W-2, MENU_H-1, 0x14233b);
    text(&s, x+14, BAR+12, d->launch_failed ? "Launch failed" :
         full(d) ? "Window limit: 6" : "Slopinux", 2);
    for (unsigned i = 1; i <= MENU_EXIT; i++) {
        int y = BAR+HEADER+(i-1)*ROW;
        const char *name = i <= APP_COUNT ? catalogue[i-1].title :
                           i == MENU_VT ? "Switch to tty2" : "Exit desktop";
        if (d->menu == i)
            gfx_fill_rect(&s, x+4, y, MENU_W-8, ROW, 0x087f85);
        else if (i == MENU_VT)
            gfx_fill_rect(&s, x+10, y, MENU_W-20, 1, 0x354e6b);
        text(&s, x+16, y+13, name, 2);
        if (i >= MENU_VT || &catalogue[i-1] == app_find("terminal"))
            text(&s, x+216, y+16, i == MENU_VT ? "F2" : i == MENU_EXIT ? "Esc" : "Alt+T", 1);
    }
}

static void select_row(struct desktop *d, unsigned row)
{
    if (d->grab)
        return;
    d->launch_failed = 0;
    scene_damage(&d->scene, (struct region){origin(d),BAR,origin(d)+MENU_W,BAR+MENU_H});
    d->menu = row;
    panel_draw(d);
}

static void choose(struct desktop *d, unsigned row)
{
    if (row && row <= APP_COUNT && full(d)) {
        select_row(d, row);
        return;
    }
    select_row(d, 0);
    d->action = row;
}

int panel_key(struct desktop *d, unsigned code)
{
    if (code == 59) {
        select_row(d, d->menu ? 0 : 1);
        return 1;
    }
    if (!d->menu)
        return 0;
    if (code == 1)
        select_row(d, 0);
    else if (code == 103)
        select_row(d, d->menu == 1 ? MENU_EXIT : d->menu-1);
    else if (code == 108)
        select_row(d, d->menu == MENU_EXIT ? 1 : d->menu+1);
    else if (code == 28 || code == 96)
        choose(d, d->menu);
    return 1;
}

int panel_click(struct desktop *d)
{
    int x = d->x-origin(d), y = d->y-BAR-HEADER;
    if (d->menu) {
        unsigned row = x >= 0 && x < MENU_W && y >= 0 && y < MENU_EXIT*ROW ?
                       (unsigned)(y/ROW+1) : 0;
        choose(d, row);
        return 1;
    }
    if (d->y >= BAR)
        return 0;
    if (x >= APPS)
        desktop_task(d, 1+(x-APPS)/task_width(d));
    else if (x >= 0)
        select_row(d, 1);
    return 1;
}
