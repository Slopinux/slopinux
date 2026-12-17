/* G5a: server decorations, a retained desktop and a software pointer. */
#include <stdlib.h>
#include <string.h>

#include "desktop.h"
#include "channel.h"
#include "font.h"

enum { WIDTH = 360, HEIGHT = 220, BAR = 36, CURSOR = 20 };
_Static_assert(WIDTH == CLIENT_W+4 && HEIGHT == CLIENT_H+BAR+2, "client inset");

static struct gfx_surface surface(struct plane p)
{
    return (struct gfx_surface){(unsigned char *)p.pixels, p.width, p.height,
                                p.stride * 4U, 32, {16,8}, {8,8}, {0,8}};
}

static void label(struct gfx_surface *s, int x, int y, const char *text, int scale)
{
    gfx_draw_text(s, &gfx_font_5x7, text, x, y, 0xf3f8ff, scale);
}

static void paint(struct plane p, int second)
{
    struct gfx_surface s = surface(p);
    uint32_t accent = second ? 0x9652df : 0x087f85;
    gfx_fill(&s, accent);
    gfx_fill_rect(&s, 2, BAR, WIDTH-4, HEIGHT-BAR-2, 0x192640);
    label(&s, 34, 11, second ? "02 / Counter" : "01 / Counter", 2);
    label(&s, WIDTH-24, 11, "X", 2);
}

int desktop_commit(struct desktop *d, unsigned id, const uint32_t *pixels)
{
    /* Snapshot the client interior before RELEASE. Even a client writing
     * during this copy cannot change decorations or the retained frame. */
    for (unsigned i = 1; i < d->scene.count; i++) {
        struct window w = d->scene.stack[i];
        if (w.id != id)
            continue;
        struct region r = {CLIENT_W, CLIENT_H, 0, 0};
        const volatile uint32_t *src = pixels;
        for (int y = 0; y < CLIENT_H; y++) {
            uint32_t *row = w.image.pixels + (BAR+y)*WIDTH + 2;
            for (int x = 0; x < CLIENT_W; x++) {
                /* Compare and retain the same sample from shared memory. */
                uint32_t sample = src[y*CLIENT_W+x];
                if (row[x] == sample)
                    continue;
                row[x] = sample;
                if (x < r.left)
                    r.left = x;
                if (x >= r.right)
                    r.right = x+1;
                if (y < r.top)
                    r.top = y;
                r.bottom = y+1;
            }
        }
        scene_damage(&d->scene, (struct region){
            w.x+2+r.left, w.y+BAR+r.top, w.x+2+r.right, w.y+BAR+r.bottom});
        return 0;
    }
    return -1;
}

unsigned desktop_focus(const struct desktop *d)
{
    return d->scene.count > 1 ? d->scene.stack[d->scene.count-1].id : 0;
}

static void mark_focus(struct desktop *d)
{
    for (unsigned i = 1; i < d->scene.count; i++) {
        struct window w = d->scene.stack[i];
        struct gfx_surface s = surface(w.image);
        gfx_fill_rect(&s, 12, 12, 12, 12, w.id == desktop_focus(d) ? 0xffffff : 0x192640);
        scene_put(&d->scene, w);
    }
}

void desktop_cycle(struct desktop *d)
{
    if (d->grab || d->scene.count < 3)
        return;
    struct window rear = d->scene.stack[1];
    if (!scene_remove(&d->scene, rear.id) && !scene_put(&d->scene, rear))
        mark_focus(d);
}

void desktop_disconnect(struct desktop *d, unsigned id)
{
    if (d->grab && d->scene.stack[d->scene.count-1].id == id)
        d->grab = 0;
    if (!scene_remove(&d->scene, id))
        mark_focus(d);
}

int desktop_init(struct desktop *d, struct plane display)
{
    int w = display.width, h = display.height;
    if (w < 640 || h < 480 || w > 4096 || h > 2160 ||
        scene_init(&d->scene, display) < 0)
        return -1;
    size_t n = (size_t)w * h;
    uint32_t *mem = malloc((2*n + 2*WIDTH*HEIGHT) * sizeof *mem);
    if (!mem)
        return -1;
    *d = (struct desktop){.storage = mem, .display = display, .x = w/2, .y = h/2,
                          .old_x = -1, .button = -1};
    struct plane back = {mem, n, w, h, w};
    struct plane wallpaper = {mem+n, n, w, h, w};
    struct gfx_surface s = surface(wallpaper);
    gfx_fill(&s, 0x0b162b);
    for (int y = 52; y < h; y += 24)
        for (int x = 12; x < w; x += 24)
            gfx_fill_rect(&s, x, y, 2, 2, 0x203353);
    gfx_fill_rect(&s, 0, 0, w, 36, 0x192640);
    label(&s, 16, 11, "Slopinux / Desktop", 2);
    if (w >= 880)
        label(&s, w/2-178, 11, "Alt-Tab: focus  Enter: add", 2);
    label(&s, w-220, 11, "Esc: exit  F2: VT2", 2);
    if (scene_init(&d->scene, back) < 0 ||
        scene_put(&d->scene, (struct window){3,0,0,wallpaper}) < 0)
        goto fail;
    for (int i = 0; i < 2; i++) {
        struct plane p = {mem+2*n+i*WIDTH*HEIGHT, WIDTH*HEIGHT, WIDTH, HEIGHT, WIDTH};
        paint(p, i);
        struct window win = {i+1, w/2-310+i*260, h/2-170+i*152, p};
        if (scene_put(&d->scene, win) < 0)
            goto fail;
    }
    mark_focus(d);
    return 0;
fail:
    desktop_destroy(d);
    return -1;
}

void desktop_destroy(struct desktop *d)
{
    free(d->storage);
    d->storage = NULL;
}

static int clamp(long x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : (int)x;
}

static void report(struct desktop *d)
{
    struct scene *s = &d->scene;
    d->x = clamp(d->x + d->dx, 0, d->display.width-1);
    d->y = clamp(d->y + d->dy, 0, d->display.height-1);
    d->dx = d->dy = 0;
    if (d->grab) {
        struct window w = s->stack[s->count-1];
        int x = clamp(d->x - d->offset_x, 0, d->display.width-WIDTH);
        int y = clamp(d->y - d->offset_y, BAR, d->display.height-HEIGHT);
        if (x != w.x || y != w.y) {
            w.x = x;
            w.y = y;
            /* Existing ID, same validated image and bounded coordinates. */
            if (scene_put(s, w) < 0)
                d->grab = 0;
        }
    }
    if (d->button == 0)
        d->grab = 0;
    if (d->button == 1) {
        /* Never raise the wallpaper. */
        for (unsigned i = s->count; i > 1; i--) {
            struct window w = s->stack[i-1];
            int x = d->x - w.x, y = d->y - w.y;
            if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT)
                continue;
            if (desktop_focus(d) != w.id) {
                scene_click(s, d->x, d->y);
                mark_focus(d);
            }
            if (y < BAR && x >= WIDTH-BAR)
                d->close_id = w.id;
            else if (y < BAR)
                d->grab = 1;
            else if (x >= 2 && x < WIDTH-2 && y < HEIGHT-2) {
                d->pressed = w.id;
                d->local_x = x-2;
                d->local_y = y-BAR;
            }
            d->offset_x = x;
            d->offset_y = y;
            break;
        }
    }
    d->button = -1;
}

void desktop_mouse(struct desktop *d, unsigned type, unsigned code, int value)
{
    d->pressed = d->close_id = 0;
    if (type == 0 && code == 3) { /* SYN_DROPPED: cancel capture. */
        d->dropped = 1;
        d->dx = d->dy = d->grab = 0;
        d->button = -1;
    } else if (type == 0 && code == 0) {
        if (!d->dropped)
            report(d);
        d->dropped = 0;
    } else if (!d->dropped) {
        if (type == 2 && code == 0)
            d->dx = clamp((long)d->dx + value, -4096, 4096);
        if (type == 2 && code == 1)
            d->dy = clamp((long)d->dy + value, -4096, 4096);
        if (type == 1 && code == 272 && (value == 0 || value == 1))
            d->button = value;
    }
}

static void copy(struct desktop *d, struct region r)
{
    struct plane src = d->scene.output, dst = d->display;
    int end = clamp(r.right, 0, dst.width);
    for (int y = r.top; y < r.bottom && y < dst.height; y++)
        memcpy(dst.pixels + (size_t)y*dst.stride + r.left,
               src.pixels + (size_t)y*src.stride + r.left,
               (end-r.left) * sizeof(uint32_t));
}

void desktop_present(struct desktop *d)
{
    unsigned n = d->scene.pending;
    if (!n && d->x == d->old_x && d->y == d->old_y)
        return;
    scene_render(&d->scene);
    for (unsigned i = 0; i < n; i++)
        copy(d, d->scene.dirty[i]);
    if (d->old_x >= 0)
        copy(d, (struct region){d->old_x, d->old_y, d->old_x+CURSOR, d->old_y+CURSOR});
    struct gfx_surface s = surface(d->display);
    for (int i = 0; i < CURSOR; i++) {
        int width = i < 14 ? i+1 : 20-i;
        int x = d->x + (i < 14 ? 0 : i-10);
        gfx_fill_rect(&s, x, d->y+i, width, 1, 0x020817);
        if (width > 2)
            gfx_fill_rect(&s, x+1, d->y+i, width-2, 1, 0xffffff);
    }
    d->old_x = d->x;
    d->old_y = d->y;
}
