/* Exercise private display lifetimes over real packet boundaries. No child
 * processes or device access: the test plays the client on the other fd. */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "channel.h"
#include "desktop.h"

enum { W = 640, H = 480 };
static uint32_t screen[W*H], buffers[2][W*H], reference[W*H];

static unsigned random_word(unsigned *seed)
{
    *seed = *seed * 1664525U + 1013904223U;
    return *seed >> 8;
}

/* The incremental image must equal a fresh composition, including the
 * uncovered sibling and the pointer. */
static int matches_full(struct desktop *d)
{
    desktop_present(d);
    memcpy(reference, screen, sizeof screen);
    scene_damage(&d->scene, (struct region){0,0,W,H});
    desktop_present(d);
    return !memcmp(reference, screen, sizeof screen);
}

static int lifetime(struct desktop *d, int server, int *client, unsigned seed)
{
    struct peer p = {.fd = server, .pixels = {buffers[0],buffers[1]}};
    unsigned writable = 0, front = 0;
    struct message m;
    unsigned id = 1 + (seed & 1);
    unsigned end = (seed >> 1) % 4;
    unsigned count = 3 + random_word(&seed) % 10;
    unsigned width = 0, height = 0;
    if (channel_send(*client, (struct message){HELLO,1,3,3}) ||
        peer_dispatch(&p, d, id))
        return 0;
    for (unsigned serial = 1; serial <= count; serial++) {
        if (channel_read(*client, &m, MSG_DONTWAIT) || m.serial != serial ||
            (m.op != CONFIGURE && m.op != PRESS && m.op != ACTIVATE))
            return 0;
        if (random_word(&seed) & 1)
            desktop_cycle(d);
        if (m.op == CONFIGURE) {
            width = m.x;
            height = m.y;
        }
        if (width < CLIENT_W || width > W-4 || height < CLIENT_H || height > H-74)
            return 0;
        if (serial == count)
            break;
        /* Replace an outstanding size, sometimes several times, or
         * queue a close behind the final in-flight frame. */
        unsigned changes = random_word(&seed) % 4;
        if (serial == count-1) {
            changes = 0;
            if (!end && peer_close(&p, 5))
                return 0;
        }
        unsigned w = width, h = height;
        for (unsigned j = 0; j < changes; j++) {
            w = CLIENT_W + random_word(&seed) % 281;
            h = CLIENT_H + random_word(&seed) % 225;
            if (peer_resize(&p, w, h))
                return 0;
        }
        unsigned last = width*height-1;
        uint32_t tag = random_word(&seed);
        uint32_t *slot = buffers[writable];
        int next_size = w != width || h != height;
        int discard = serial > 1 && m.op == CONFIGURE && next_size;
        slot[0] = slot[last] = tag;
        if (channel_send(*client, (struct message){COMMIT,serial,writable,0}) ||
            peer_dispatch(&p, d, id))
            return 0;
        if (front && (channel_read(*client, &m, MSG_DONTWAIT) || m.op != RELEASE ||
            m.serial != (discard ? serial : front) || m.y != (unsigned)discard ||
            m.x != (discard ? writable : writable ^ 1U)))
            return 0;
        if (!discard) {
            front = serial;
            writable ^= 1;
        }
        slot[0] = slot[last] = tag ^ 0xffffff;
        if (!discard) {
            struct plane image = d->scene.stack[desktop_focus(d) == id ? 2 : 1].image;
            if (image.width != (int)width+4 || image.height != (int)height+38 ||
                image.pixels[36*image.stride+2] != tag ||
                image.pixels[(35+height)*image.stride+1+width] != tag)
                return 0;
        }
        if (!(serial % 4) && !matches_full(d))
            return 0;
        if (!end && serial == count-1)
            return !channel_read(*client, &m, MSG_DONTWAIT) &&
                   m.op == CLOSE && m.serial == count && peer_closing(&p);
        if (!next_size) {
            if (serial == count-1) {
                if (peer_resize(&p, width == 401 ? 402 : 401, 211))
                    return 0;
            } else if (random_word(&seed) & 1) {
                if (peer_activate(&p))
                    return 0;
            } else if (peer_press(&p, random_word(&seed) % CLIENT_W,
                                  random_word(&seed) % CLIENT_H)) {
                return 0;
            }
        }
    }

    desktop_present(d);
    memcpy(reference, screen, sizeof screen);
    if (end == 1) {
        if (close(*client))
            return 0;
        *client = -1;
    } else {
        struct message bad = {COMMIT, count, writable, 0};
        if (end == 2)
            bad.serial--;
        else
            bad.x = 2 + random_word(&seed);
        if (channel_send(*client, bad))
            return 0;
    }
    if (peer_dispatch(&p, d, id) >= 0 || d->scene.pending)
        return 0;
    scene_damage(&d->scene, (struct region){0,0,W,H});
    desktop_present(d);
    return !memcmp(reference, screen, sizeof screen);
}

int lifecycle_fuzz(void)
{
    for (unsigned i = 0; i < 128; i++) {
        struct desktop d;
        int pair[2];
        if (desktop_init(&d, (struct plane){screen,W*H,W,H,W}, &default_session))
            return 0;
        if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
            desktop_destroy(&d);
            return 0;
        }
        int ok = lifetime(&d, pair[0], &pair[1], i);
        desktop_disconnect(&d, 1 + (i & 1));
        ok &= desktop_focus(&d) == 2 - (i & 1) && matches_full(&d);
        desktop_destroy(&d);
        ok &= !close(pair[0]);
        if (pair[1] >= 0)
            ok &= !close(pair[1]);
        if (!ok) {
            (void)fprintf(stderr, "display lifetime seed %u failed\n", i);
            return 0;
        }
    }
    return 1;
}
