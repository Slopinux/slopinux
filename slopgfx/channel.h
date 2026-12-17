#ifndef SLOPGFX_CHANNEL_H
#define SLOPGFX_CHANNEL_H

#include <stdint.h>
#include <sys/types.h>

/* One fixed-extent XRGB slot. Active rows are packed at the configured width. */
enum {
    CLIENT_W = 356, CLIENT_H = 182,
    MAX_W = 4096-4, MAX_H = 2160-36-38, SLOT_BYTES = MAX_W * MAX_H * 4,
    CHANNEL_FD = 3, SLOT_FD = 4,
    HELLO = 1, CONFIGURE, PRESS, COMMIT, RELEASE, ACTIVATE, CLOSE
};
struct message { uint32_t op, serial, x, y; };

int channel_send(int fd, struct message m);
int channel_read(int fd, struct message *m, int flags);
int counter_main(void);

struct peer {
    int fd;
    pid_t pid;
    const uint32_t *pixels;
    uint32_t serial;
    unsigned width, height, wanted_w, wanted_h;
    int configuring;
    int waiting;
    int64_t close_by;
    unsigned queued;
    struct message queue[16];
};

struct desktop;
int peer_start(struct peer *p);
void peer_stop(struct peer *p);
int peer_close(struct peer *p, int64_t now);
int peer_closing(const struct peer *p);
int peer_press(struct peer *p, unsigned x, unsigned y);
int peer_resize(struct peer *p, unsigned width, unsigned height);
int peer_resizing(const struct peer *p);
int peer_activate(struct peer *p);
int peer_dispatch(struct peer *p, struct desktop *d, unsigned id);

#endif
