#ifndef SLOPGFX_UI_H
#define SLOPGFX_UI_H

#include "app.h"

struct automation {
    int fd, writer;
    pid_t pid;
    struct peer *target;
    int64_t expires, deadline;
    struct message request;
    struct field_text text;
    uint32_t sent, before;
};

int ui_start(struct automation *ui, const struct session *session, struct peer peers[2]);
void ui_revoke(struct automation *ui);
void ui_stop(struct automation *ui);
int ui_step(struct automation *ui, short events, int64_t now);
int slopui_main(int argc, char **argv);

#endif
