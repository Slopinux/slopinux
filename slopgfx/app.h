#ifndef SLOPGFX_APP_H
#define SLOPGFX_APP_H

#include "channel.h"
#include "gfx.h"

/* Private, built-in launch catalogue. The child owns its state and fully
 * redraws the writable slot for each validated request. */
struct application {
    char *name;
    const char *title;
    int (*frame)(struct gfx_surface *, struct message, unsigned *);
};

struct session {
    const struct application *apps[2];
    char *script;
    unsigned target;
    int invoke;
    int benchmark;
    int login;
    int kms;
    const struct gfx_image *viewer;
    int live;
};

extern const struct session default_session;
enum { APP_COUNT = 7 };
extern const struct application catalogue[APP_COUNT];
const struct application *app_find(const char *name);
int session_parse(struct session *session, int count, char **names);
int client_main(const struct application *app);
/* Counter snapshot: the upper two bits describe the increment control. */
#define COUNTER_PL (1U << 31)
#define COUNTER_PAUSED (1U << 30)
#define COUNTER_VALUE (COUNTER_PAUSED - 1U)
const char *counter_label(unsigned state);
int counter_frame(struct gfx_surface *s, struct message m, unsigned *state);
int palette_frame(struct gfx_surface *s, struct message m, unsigned *state);
int files_frame(struct gfx_surface *s, struct message m, unsigned *state);
const struct field_text *files_snapshot(void);
int files_set(unsigned row, const uint16_t *value);
int files_action(unsigned action);
int demo_frame(struct gfx_surface *s, struct message m, unsigned *state);

#endif
