#ifndef SLOPGFX_CHANNEL_H
#define SLOPGFX_CHANNEL_H

#include <stdint.h>
#include <sys/types.h>

/* Two fixed-extent XRGB slots. Active rows are packed at the configured width. */
enum {
    CLIENT_W = 356, CLIENT_H = 182,
    MAX_W = 4096-4, MAX_H = 2160-36-38, SLOT_BYTES = MAX_W * MAX_H * 4,
    POOL_BYTES = 2*SLOT_BYTES, CHANNEL_FD = 3, SLOT_FD = 4,
    GRANT_FD = 5, UI_FD = 9,
    HELLO = 1, CONFIGURE, PRESS, COMMIT, RELEASE, ACTIVATE, CLOSE,
    INVOKE, INVOKE_PAUSE, INVOKE_LANGUAGE,
    UI_INSPECT, UI_ENABLED, UI_PAUSED, UI_EQUALS, UI_PRESS, UI_PRESS_PAUSE, UI_PRESS_LANGUAGE,
    UI_DONE, UI_DENIED, UI_DISABLED, UI_STALE, UI_TIMEOUT, UI_UNKNOWN, UI_READ_ONLY,
    FIELD_KEY, FIELD_PASTE, FIELD_COMMIT, FIELD_SET_FIRST, FIELD_SET_LAST,
    UI_SET_FIRST, UI_SET_LAST, UI_FIELDS, UI_FIELDS_READ,
    UI_PAD_SET, UI_PAD, UI_PAD_READ,
    FILES_COMMIT, FILES_PATH, FILES_SELECT, UI_PATH, UI_SELECT, UI_FILES, UI_FILES_READ,
    FILES_UP, FILES_REFRESH, UI_UP, UI_REFRESH,
    BUTTON_TAB, TERM_KEY, TERM_READY, TERM_READ, TERM_SCROLL
};
enum { TEXT_LIMIT = 64 };
struct field_text { uint16_t line[2][TEXT_LIMIT+1]; };
struct message { uint32_t op, serial, x, y; };

int channel_send(int fd, struct message m);
int channel_read(int fd, struct message *m, int flags);
int channel_receive(int fd, struct message *m, int flags, struct field_text *text);
int channel_write(int fd, struct message m, const struct field_text *text);
int64_t milliseconds(void);

struct peer {
    int fd;
    pid_t pid;
    const uint32_t *pixels[2];
    uint32_t front_serial, snapshot;
    int counter, fields, files, pad;
    struct desktop *owner;
    unsigned window, selection;
    struct field_text text;
    int terminal, readable;
    uint32_t notice;
    unsigned writable;
    uint32_t serial;
    unsigned width, height, wanted_w, wanted_h;
    int configuring;
    int waiting;
    int64_t close_by;
    unsigned queued;
    struct message queue[16];
};

struct desktop;
struct application;
int peer_start(struct peer *p, const struct application *app, int grant);
void peer_stop(struct peer *p);
int peer_close(struct peer *p, int64_t now);
int peer_closing(const struct peer *p);
int peer_press(struct peer *p, unsigned x, unsigned y);
int peer_resize(struct peer *p, unsigned width, unsigned height);
int peer_resizing(const struct peer *p);
int peer_activate(struct peer *p);
int peer_key(struct peer *p, unsigned code, unsigned mods);
int peer_dispatch(struct peer *p, struct desktop *d, unsigned id);

#endif
