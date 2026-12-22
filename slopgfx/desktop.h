#ifndef SLOPGFX_DESKTOP_H
#define SLOPGFX_DESKTOP_H

#include "scene.h"
#include "app.h"
#include "kms.h"

struct history {
    struct region dirty[16];
    unsigned count;
    int valid, x, y;
};

enum { WINDOWS = 6, BAR = 36 };
enum placement { PAIR, CENTRE, CASCADE };
enum { MENU_VT = APP_COUNT+1, MENU_EXIT };

struct desktop {
    uint16_t clipboard[TEXT_LIMIT+1];
    struct scene scene;
    struct plane display;
    struct history history[2];
    struct kms *kms;
    int x, y, old_x, old_y, dx, dy;
    int grab, offset_x, offset_y, button, dropped;
    unsigned pressed, local_x, local_y, close_id;
    unsigned resize_id, resize_w, resize_h;
    unsigned toggle_id;
    struct region restore[WINDOWS];
    const char *titles[WINDOWS];
    struct window hidden[WINDOWS];
    unsigned grant, menu, action;
    int invoke, launch_failed;
    uint32_t *storage;
};

int desktop_init(struct desktop *d, struct plane display, const struct session *session);
int desktop_open(struct desktop *d, unsigned id, const struct application *app, enum placement where);
struct window *desktop_window(struct desktop *d, unsigned id);
void desktop_minimise(struct desktop *d);
void desktop_task(struct desktop *d, unsigned id);
void panel_draw(struct desktop *d);
int panel_click(struct desktop *d);
int panel_key(struct desktop *d, unsigned code);
void desktop_compose(struct desktop *d);
void desktop_destroy(struct desktop *d);
int desktop_commit(struct desktop *d, unsigned id, const uint32_t *pixels,
                   int width, int height);
void desktop_disconnect(struct desktop *d, unsigned id);
void desktop_cycle(struct desktop *d);
void desktop_toggle(struct desktop *d);
unsigned desktop_focus(const struct desktop *d);
/* Feed one mouse event. Changes take effect at SYN_REPORT. */
void desktop_mouse(struct desktop *d, unsigned type, unsigned code, int value);
void desktop_present(struct desktop *d);
size_t desktop_copy(struct desktop *d, unsigned regions);
size_t desktop_scanout(struct desktop *d, unsigned regions, int index, struct plane dst);
int bench_cancelled(int parent, int keyboard, int ms);
void *desktop_bench_layers(struct desktop *d);
int desktop_bench(struct desktop *d, struct peer peers[2], int parent, int keyboard);
void desktop_grant(struct desktop *d, unsigned target, int invoke);
int desktop_session(const struct session *session);

#endif
