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
};

extern const struct session default_session;
const struct application *app_find(const char *name);
int session_parse(struct session *session, int count, char **names);
int client_main(const struct application *app);
int counter_frame(struct gfx_surface *s, struct message m, unsigned *state);
int palette_frame(struct gfx_surface *s, struct message m, unsigned *state);

#endif
