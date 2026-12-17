#ifndef SLOPGFX_CHANNEL_H
#define SLOPGFX_CHANNEL_H

#include <stdint.h>
#include <sys/types.h>

/* G5a private profile: one connection, one surface, one fixed XRGB slot. */
enum {
    CLIENT_W = 356, CLIENT_H = 182, SLOT_BYTES = CLIENT_W * CLIENT_H * 4,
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
int peer_activate(struct peer *p);
int peer_dispatch(struct peer *p, struct desktop *d, unsigned id);

#endif
