/* G5a: server decorations, a retained desktop and a software pointer. */
#include <stdlib.h>
#include <string.h>

#include "desktop.h"
#include "channel.h"
#include "font.h"
#include "terminal.h"

enum { WIDTH = 360, HEIGHT = 220, CURSOR = 20, MOVE = 1, RESIZE };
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

static void paint(struct plane p, unsigned id, int maximised, const char *title)
{
    struct gfx_surface s = surface(p);
    uint32_t accent = id % 2 ? 0x087f85 : 0x9652df;
    gfx_fill(&s, accent);
    gfx_fill_rect(&s, 2, BAR, p.width-4, p.height-BAR-2, 0x192640);
    char number[] = "00 /";
    number[1] += id;
    label(&s, 34, 11, number, 2);
    label(&s, 94, 11, title, 2);
    gfx_fill_rect(&s, p.width-96, 23, 14, 3, 0xffffff);
    label(&s, p.width-24, 11, "X", 2);
    if (maximised) {
        gfx_fill_rect(&s, p.width-56, 9, 14, 14, 0xffffff);
        gfx_fill_rect(&s, p.width-54, 11, 10, 10, accent);
    } else {
        gfx_fill_rect(&s, p.width-16, p.height-2, 16, 2, 0xffffff);
        gfx_fill_rect(&s, p.width-2, p.height-16, 2, 16, 0xffffff);
    }
    gfx_fill_rect(&s, p.width-60, 13, 14, 14, 0xffffff);
    gfx_fill_rect(&s, p.width-58, 15, 10, 10, accent);
}

struct window *desktop_window(struct desktop *d, unsigned id)
{
    if (!id || id > WINDOWS)
        return NULL;
    if (d->hidden[id-1].id)
        return &d->hidden[id-1];
    for (unsigned i = 1; i < d->scene.count; i++)
        if (d->scene.stack[i].id == id)
            return &d->scene.stack[i];
    return NULL;
}

int desktop_commit(struct desktop *d, unsigned id, const uint32_t *pixels,
                   int width, int height)
{
    if (width < CLIENT_W || height < CLIENT_H || width > d->display.width-4 ||
        height > d->display.height-2*BAR-2)
        return -1;
    /* Snapshot the client interior before RELEASE. Even a client writing
     * during this copy cannot change decorations or the retained frame. */
    struct window *slot = desktop_window(d, id);
    if (slot) {
        struct window w = *slot;
        if (w.image.width != width+4 || w.image.height != height+BAR+2) {
            w.image.width = w.image.stride = width+4;
            w.image.height = height+BAR+2;
            if (w.x + w.image.width > d->display.width)
                w.x = d->display.width - w.image.width;
            if (w.y + w.image.height > d->display.height)
                w.y = d->display.height - w.image.height;
            struct region *saved = &d->restore[id-1];
            if (saved->right && w.image.width == saved->right-saved->left &&
                w.image.height == saved->bottom-saved->top) {
                w.x = saved->left;
                w.y = saved->top;
                *saved = (struct region){0};
            }
            paint(w.image, id, saved->right != 0, d->titles[id-1]);
            struct gfx_surface s = surface(w.image);
            gfx_fill_rect(&s, 12, 12, 12, 12, id == desktop_focus(d) ? 0xffffff : 0x192640);
            for (int y = 0; y < height; y++)
                memcpy(w.image.pixels + (BAR+y)*w.image.stride + 2,
                       pixels + y*width, width * sizeof *pixels);
            if (!d->hidden[id-1].id)
                return scene_put(&d->scene, w);
            *slot = w;
            return 0;
        }
        struct region r = {width, height, 0, 0};
        const volatile uint32_t *src = pixels;
        for (int y = 0; y < height; y++) {
            uint32_t *row = w.image.pixels + (BAR+y)*w.image.stride + 2;
            for (int x = 0; x < width; x++) {
                /* Compare and retain the same sample from shared memory. */
                uint32_t sample = src[y*width+x];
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
        if (!d->hidden[id-1].id)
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

/* Called only when no previous resize is outstanding for this window.
 * The old geometry stays on screen until the matching commit. */
void desktop_toggle(struct desktop *d)
{
    unsigned id = desktop_focus(d);
    d->resize_id = 0;
    if (!id || d->grab)
        return;
    struct window w = d->scene.stack[d->scene.count-1];
    struct region *saved = &d->restore[id-1];
    if (saved->right) {
        d->resize_w = saved->right-saved->left-4;
        d->resize_h = saved->bottom-saved->top-BAR-2;
    } else if (w.image.width == d->display.width &&
               w.image.height == d->display.height-BAR) {
        /* A manual corner drag can also fill the work area. */
        d->resize_w = CLIENT_W;
        d->resize_h = CLIENT_H;
    } else {
        *saved = (struct region){w.x, w.y, w.x+w.image.width, w.y+w.image.height};
        d->resize_w = d->display.width-4;
        d->resize_h = d->display.height-2*BAR-2;
    }
    d->resize_id = id;
}

static void mark_focus(struct desktop *d)
{
    panel_draw(d);
    for (unsigned i = 1; i < d->scene.count; i++) {
        struct window w = d->scene.stack[i];
        struct gfx_surface s = surface(w.image);
        gfx_fill_rect(&s, 12, 12, 12, 12, w.id == desktop_focus(d) ? 0xffffff : 0x192640);
        scene_put(&d->scene, w);
    }
}

void desktop_minimise(struct desktop *d)
{
    unsigned id = desktop_focus(d);
    if (!id || d->grab)
        return;
    d->hidden[id-1] = d->scene.stack[d->scene.count-1];
    scene_remove(&d->scene, id);
    mark_focus(d);
}

void desktop_task(struct desktop *d, unsigned id)
{
    struct window *slot = desktop_window(d, id);
    if (!slot || d->grab)
        return;
    if (desktop_focus(d) == id) {
        desktop_minimise(d);
        return;
    }
    struct window w = *slot;
    if (!d->hidden[id-1].id)
        scene_remove(&d->scene, id);
    if (!scene_put(&d->scene, w)) {
        d->hidden[id-1] = (struct window){0};
        mark_focus(d);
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
    struct window *w = desktop_window(d, id);
    if (!w)
        return;
    if (d->grab && desktop_focus(d) == id)
        d->grab = 0;
    free(w->image.pixels);
    if (d->hidden[id-1].id)
        d->hidden[id-1] = (struct window){0};
    else
        scene_remove(&d->scene, id);
    d->restore[id-1] = (struct region){0};
    d->titles[id-1] = NULL;
    mark_focus(d);
}

void desktop_grant(struct desktop *d, unsigned target, int invoke)
{
    d->grant = target;
    d->invoke = invoke;
    panel_draw(d);
}

int desktop_open(struct desktop *d, unsigned id, const struct application *app, enum placement where)
{
    if (!id || id > WINDOWS || d->titles[id-1] || !app)
        return -1;
    int w = d->display.width, h = d->display.height;
    size_t n = (size_t)w * h;
    struct plane p = {malloc(n * sizeof(uint32_t)), n, WIDTH, HEIGHT, WIDTH};
    if (!p.pixels)
        return -1;
    if (where != PAIR && app->frame == terminal_frame) {
        int width = 80*CELL_W+2*PAD+4;
        int height = 24*CELL_H+2*PAD+BAR+2;
        p.width = p.stride = width < w ? width : w;
        p.height = height < h-BAR ? height : h-BAR;
    }
    paint(p, id, 0, app->title);
    int i = (int)id-1;
    struct window win = {id, (w-p.width)/2, (h-p.height)/2, p};
    if (where == PAIR && id <= 2) {
        win.x = w/2-310+i*260;
        win.y = h/2-170+i*152;
    } else if (where == CASCADE) {
        win.x = (w-p.width)*(i+1)/(WINDOWS+1);
        win.y = BAR+(h-BAR-p.height)*(i+1)/(WINDOWS+1);
    }
    if (win.y < BAR)
        win.y = BAR;
    if (scene_put(&d->scene, win)) {
        free(p.pixels);
        return -1;
    }
    d->grab = 0;
    d->titles[i] = app->title;
    mark_focus(d);
    return 0;
}

/* Piecewise linear skylines in a 16 by 100 design grid. Paint once into
 * the retained bottom plane, so moving a window only exposes old pixels. */
static void landscape(struct gfx_surface *s)
{
    static const unsigned char ridges[][17] = {
        {84,80,85,79,83,86,82,87,83,85,81,84,78,83,86,82,85},
        {88,86,89,85,88,91,88,90,88,92,89,86,88,85,89,87,84},
        {91,93,92,94,91,89,93,95,96,94,92,94,91,93,91,90,87}
    };
    static const uint32_t colours[] = {0x47568e, 0x243b66, 0x10213e};
    int w = s->width, h = s->height, r = h/25;
    gfx_fill(s, 0x0b162b);
    for (int y = 52; y < 3*h/4; y += 24)
        for (int x = 12; x < w; x += 24)
            gfx_fill_rect(s, x, y, 2, 2, 0x203353);
    int start = 3*h/4;
    for (int y = start; y < h; y++) {
        unsigned t = (y-start)*100/(h-start);
        uint32_t sky = ((11+t*2)<<16) | ((22+t)<<8) | (43+t*2);
        gfx_fill_rect(s, 0, y, w, 1, sky);
    }
    for (int dy = -r; dy <= r; dy++) {
        int dx = r;
        while (dx*dx+dy*dy > r*r)
            dx--;
        gfx_fill_rect(s, 7*w/8-dx, 13*h/16+dy, 2*dx+1, 1, 0xffdfaa);
    }
    for (int x = 0; x < w; x++) {
        int i = 16*x/w, rem = 16*x%w;
        for (unsigned j = 0; j < sizeof colours / sizeof colours[0]; j++) {
            const unsigned char *p = ridges[j]+i;
            int y = h*((w-rem)*p[0]+rem*p[1])/(100*w);
            gfx_fill_rect(s, x, y, 1, h-y, colours[j]);
        }
    }
}

int desktop_init(struct desktop *d, struct plane display, const struct session *session)
{
    int w = display.width, h = display.height;
    if (w < 640 || h < 480 || w > 4096 || h > 2160 ||
        scene_init(&d->scene, display) < 0)
        return -1;
    size_t n = (size_t)w * h;
    uint32_t *mem = malloc(2*n * sizeof *mem);
    if (!mem)
        return -1;
    *d = (struct desktop){.storage = mem, .display = display, .x = w/2, .y = h/2,
                          .old_x = -1, .button = -1};
    struct plane back = {mem, n, w, h, w};
    struct plane wallpaper = {mem+n, n, w, h, w};
    struct gfx_surface s = surface(wallpaper);
    landscape(&s);
    if (scene_init(&d->scene, back) < 0 ||
        scene_put(&d->scene, (struct window){WINDOWS+1,0,0,wallpaper}) < 0)
        goto fail;
    for (int i = 0; i < 2 && session->apps[i]; i++) {
        if (desktop_open(d, i+1, session->apps[i], session->apps[1] ? PAIR : CENTRE))
            goto fail;
    }
    mark_focus(d);
    return 0;
fail:
    desktop_destroy(d);
    return -1;
}

/* Add six retained copies below the front window for the timed drag.
 * The caller owns the returned block until the scene is discarded. */
void *desktop_bench_layers(struct desktop *d)
{
    struct scene scene = d->scene;
    if (scene.count != 3)
        return NULL;
    struct window top = scene.stack[2];
    size_t bytes = (size_t)top.image.width * top.image.height * sizeof(uint32_t);
    unsigned char *storage = malloc(6*bytes);
    if (!storage)
        return NULL;
    if (scene_remove(&scene, top.id))
        goto fail;
    for (int i = 0; i < 6; i++) {
        struct window layer = top;
        layer.id = WINDOWS+2+i;
        layer.x -= 36*(6-i);
        layer.y -= 24*(6-i);
        layer.image.pixels = memcpy(storage + i*bytes, top.image.pixels, bytes);
        layer.image.capacity = bytes / sizeof(uint32_t);
        if (scene_put(&scene, layer))
            goto fail;
    }
    if (scene_put(&scene, top))
        goto fail;
    d->scene = scene;
    return storage;
fail:
    free(storage);
    return NULL;
}

void desktop_destroy(struct desktop *d)
{
    for (unsigned i = 1; i <= WINDOWS; i++) {
        struct window *w = desktop_window(d, i);
        if (w)
            free(w->image.pixels);
    }
    free(d->storage);
    *d = (struct desktop){0};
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
    if (d->grab == RESIZE) {
        struct window w = s->stack[s->count-1];
        d->resize_id = w.id;
        d->resize_w = clamp(d->x + d->offset_x - w.x, WIDTH, d->display.width-w.x)-4;
        d->resize_h = clamp(d->y + d->offset_y - w.y, HEIGHT, d->display.height-w.y)-BAR-2;
    } else if (d->grab == MOVE) {
        struct window w = s->stack[s->count-1];
        int x = clamp(d->x - d->offset_x, 0, d->display.width-w.image.width);
        int y = clamp(d->y - d->offset_y, BAR, d->display.height-w.image.height);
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
        if (panel_click(d)) {
            d->button = -1;
            return;
        }
        /* Never raise the wallpaper. */
        for (unsigned i = s->count; i > 1; i--) {
            struct window w = s->stack[i-1];
            int x = d->x - w.x, y = d->y - w.y;
            int width = w.image.width, height = w.image.height;
            if (x < 0 || y < 0 || x >= width || y >= height)
                continue;
            if (desktop_focus(d) != w.id) {
                scene_click(s, d->x, d->y);
                mark_focus(d);
            }
            d->offset_x = x;
            d->offset_y = y;
            if (y < BAR && x >= width-BAR)
                d->close_id = w.id;
            else if (y < BAR && x >= width-2*BAR)
                d->toggle_id = w.id;
            else if (y < BAR && x >= width-3*BAR)
                desktop_minimise(d);
            else if (y < BAR)
                d->grab = d->restore[w.id-1].right ? 0 : MOVE;
            else if (!d->restore[w.id-1].right && x >= width-16 && y >= height-16) {
                d->grab = RESIZE;
                d->offset_x = width-x;
                d->offset_y = height-y;
            } else if (x >= 2 && x < width-2 && y < height-2) {
                d->pressed = w.id;
                d->local_x = x-2;
                d->local_y = y-BAR;
            }
            break;
        }
    }
    d->button = -1;
}

void desktop_mouse(struct desktop *d, unsigned type, unsigned code, int value)
{
    d->pressed = d->close_id = d->resize_id = d->toggle_id = 0;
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

static size_t copy(struct desktop *d, struct region r)
{
    struct plane src = d->scene.output, dst = d->display;
    int end = clamp(r.right, 0, dst.width);
    for (int y = r.top; y < r.bottom && y < dst.height; y++)
        memcpy(dst.pixels + (size_t)y*dst.stride + r.left,
               src.pixels + (size_t)y*src.stride + r.left,
               (end-r.left) * sizeof(uint32_t));
    return (size_t)(end-r.left) * (clamp(r.bottom, 0, dst.height)-r.top);
}

void desktop_present(struct desktop *d)
{
    unsigned n = d->scene.pending;
    desktop_compose(d);
    desktop_copy(d, n);
}

size_t desktop_copy(struct desktop *d, unsigned n)
{
    if (!n && d->x == d->old_x && d->y == d->old_y)
        return 0;
    size_t copied = 0;
    for (unsigned i = 0; i < n; i++)
        copied += copy(d, d->scene.dirty[i]);
    if (d->old_x >= 0)
        copied += copy(d, (struct region){d->old_x, d->old_y, d->old_x+CURSOR, d->old_y+CURSOR});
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
    return copied;
}

/* Alternating buffers are one update behind the visible frame. Repair
 * that damage from current retained RAM and erase this buffer's own cursor.
 * The caller owns the flip fence and must never pass a busy destination. */
size_t desktop_scanout(struct desktop *d, unsigned n, int index, struct plane dst)
{
    struct history *h = &d->history[index], *other = &d->history[index^1];
    struct plane saved = d->display;
    d->display = dst;
    size_t copied = 0;
    if (!h->valid) {
        copied = copy(d, (struct region){0,0,dst.width,dst.height});
        d->old_x = -1;
    } else {
        for (unsigned i = 0; i < other->count; i++)
            copied += copy(d, other->dirty[i]);
        d->old_x = h->x;
        d->old_y = h->y;
    }
    /* A stationary cursor may also have been overwritten by the repair. */
    if (!n && d->old_x == d->x && d->old_y == d->y)
        d->old_x = -1;
    copied += desktop_copy(d, h->valid ? n : 0);
    h->valid = 1;
    h->x = d->x;
    h->y = d->y;
    h->count = n;
    memcpy(h->dirty, d->scene.dirty, n*sizeof h->dirty[0]);
    d->display = saved;
    return copied;
}
