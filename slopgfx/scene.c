#include "scene.h"

#include <string.h>

enum { LIMIT = 16384 };

static int valid(struct plane p)
{
    return p.pixels && p.width > 0 && p.width <= LIMIT &&
           p.height > 0 && p.height <= LIMIT && p.stride >= p.width &&
           p.capacity <= SIZE_MAX / sizeof(uint32_t) &&
           p.capacity / (size_t)p.stride >= (size_t)p.height;
}

static void full(struct scene *s)
{
    s->dirty[0] = (struct region){0, 0, s->output.width, s->output.height};
    s->pending = 1;
}

int scene_init(struct scene *s, struct plane output)
{
    if (!valid(output))
        return -1;
    s->output = output;
    s->count = 0;
    full(s);
    return 0;
}

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

static struct region clip(struct region r, const struct window *w)
{
    return (struct region){max(r.left, w->x), max(r.top, w->y),
                           min(r.right, w->x + w->image.width),
                           min(r.bottom, w->y + w->image.height)};
}

void scene_damage(struct scene *s, struct region r)
{
    r.left = max(r.left, 0);
    r.top = max(r.top, 0);
    r.right = min(r.right, s->output.width);
    r.bottom = min(r.bottom, s->output.height);
    if (r.left >= r.right || r.top >= r.bottom)
        return;
    for (unsigned i = 0; i < s->pending; i++) {
        struct region d = s->dirty[i];
        if (d.left <= r.left && d.top <= r.top &&
            d.right >= r.right && d.bottom >= r.bottom)
            return;
    }
    if (s->pending == sizeof s->dirty / sizeof s->dirty[0])
        full(s);
    else
        s->dirty[s->pending++] = r;
}

static void damage(struct scene *s, const struct window *w)
{
    scene_damage(s, (struct region){w->x, w->y, w->x + w->image.width,
                                   w->y + w->image.height});
}

/* Replacement will damage the entire new footprint. Recompose only
 * the exposed strips of the old one, so overlap is never copied twice. */
static void expose(struct scene *s, const struct window *old, const struct window *next)
{
    struct region r = {old->x, old->y, old->x+old->image.width, old->y+old->image.height};
    struct region overlap = clip(r, next);
    if (overlap.left >= overlap.right || overlap.top >= overlap.bottom) {
        damage(s, old);
        return;
    }
    scene_damage(s, (struct region){r.left,r.top,r.right,overlap.top});
    scene_damage(s, (struct region){r.left,overlap.bottom,r.right,r.bottom});
    scene_damage(s, (struct region){r.left,overlap.top,overlap.left,overlap.bottom});
    scene_damage(s, (struct region){overlap.right,overlap.top,r.right,overlap.bottom});
}

int scene_put(struct scene *s, struct window w)
{
    if (!w.id || !valid(w.image) || w.x < -LIMIT || w.x > LIMIT ||
        w.y < -LIMIT || w.y > LIMIT)
        return -1;
    unsigned i = 0;
    while (i < s->count && s->stack[i].id != w.id)
        i++;
    if (i == s->count) {
        if (i == sizeof s->stack / sizeof s->stack[0])
            return -1;
        s->count++;
    } else {
        expose(s, &s->stack[i], &w);
    }
    s->stack[i] = w;
    damage(s, &w);
    return 0;
}

int scene_remove(struct scene *s, unsigned id)
{
    for (unsigned i = 0; i < s->count; i++) {
        if (s->stack[i].id == id) {
            damage(s, &s->stack[i]);
            s->count--;
            memmove(&s->stack[i], &s->stack[i + 1], (s->count - i) * sizeof s->stack[0]);
            return 0;
        }
    }
    return -1;
}

unsigned scene_click(struct scene *s, int x, int y)
{
    if (x < 0 || y < 0 || x >= s->output.width || y >= s->output.height)
        return 0;
    for (unsigned i = s->count; i > 0; i--) {
        struct window w = s->stack[i - 1];
        if (x >= w.x && y >= w.y && x < w.x + w.image.width && y < w.y + w.image.height) {
            if (i != s->count) {
                scene_remove(s, w.id);
                s->stack[s->count++] = w;
            }
            return w.id;
        }
    }
    return 0;
}

static uint32_t *pixel(struct plane p, int x, int y)
{
    return p.pixels + (size_t)y * p.stride + x;
}

size_t scene_render(struct scene *s)
{
    size_t visited = 0;
    while (s->pending) {
        struct region d = s->dirty[--s->pending];
        visited += (size_t)(d.right - d.left) * (d.bottom - d.top);
        /* Skip everything behind the highest opaque window covering d. */
        unsigned start = s->count;
        while (start) {
            struct region r = clip(d, &s->stack[start - 1]);
            if (r.left == d.left && r.top == d.top &&
                r.right == d.right && r.bottom == d.bottom)
                break;
            start--;
        }
        if (!start) {
            for (int y = d.top; y < d.bottom; y++)
                memset(pixel(s->output, d.left, y), 0, (d.right - d.left) * sizeof(uint32_t));
        } else {
            start--;
        }
        for (unsigned i = start; i < s->count; i++) {
            const struct window *w = &s->stack[i];
            struct region r = clip(d, w);
            if (r.left >= r.right)
                continue;
            for (int y = r.top; y < r.bottom; y++)
                memcpy(pixel(s->output, r.left, y), pixel(w->image, r.left - w->x, y - w->y),
                       (r.right - r.left) * sizeof(uint32_t));
        }
    }
    return visited;
}
