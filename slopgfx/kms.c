/* Linux DRM legacy mode-setting ABI, x86_64 (D-006). Use only the active
 * CRTC and mode; do not change output routing or pick a new resolution. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "channel.h"
#include "kms.h"

struct resources {
    uint64_t fbs, crtcs, connectors, encoders;
    uint32_t nfbs, ncrtcs, nconnectors, nencoders, min_w, max_w, min_h, max_h;
};
struct crtc_info {
    uint64_t connectors;
    uint32_t count, id, fb, x, y, gamma, valid, clock;
    uint16_t width, hsync_start, hsync_end, htotal, hskew, height;
    unsigned char rest[52];
};
struct dumb {
    uint32_t height, width, bpp, flags, handle, pitch;
    uint64_t size;
};
struct mapping { uint32_t handle, pad; uint64_t offset; };
struct frame { uint32_t id, width, height, pitch, bpp, depth, handle; };
struct flip { uint32_t crtc, fb, flags, reserved; uint64_t cookie; };
struct event {
    uint32_t type, length;
    uint64_t cookie;
    uint32_t sec, usec, sequence, crtc;
};
_Static_assert(sizeof(struct resources) == 64 && sizeof(struct crtc_info) == 104 &&
               sizeof(struct dumb) == 32 && sizeof(struct mapping) == 16 &&
               sizeof(struct frame) == 28 && sizeof(struct flip) == 24 &&
               sizeof(struct event) == 32, "DRM ioctl layouts");

static int allocate(struct kms *k, int i, unsigned w, unsigned h)
{
    struct dumb b = {.width=w, .height=h, .bpp=32};
    if (ioctl(k->fd, 0xc02064b2UL, &b)) /* CREATE_DUMB */
        return -1;
    if (!b.handle || b.pitch < w*4 || b.pitch%4 || b.size%4 || b.size < (uint64_t)b.pitch*h ||
        b.size > 64*1024*1024) {
        errno = EOPNOTSUPP;
        return -1;
    }
    struct frame f = {0,w,h,b.pitch,32,24,b.handle};
    struct mapping m = {.handle=b.handle};
    if (ioctl(k->fd, 0xc01c64aeUL, &f) || /* ADDFB */
        ioctl(k->fd, 0xc01064b3UL, &m))   /* MAP_DUMB */
        return -1;
    if (!f.id || m.offset > INT64_MAX-b.size) {
        errno = EOVERFLOW;
        return -1;
    }
    void *p = mmap(NULL, b.size, PROT_READ|PROT_WRITE, MAP_SHARED, k->fd, m.offset);
    if (p == MAP_FAILED)
        return -1;
    k->fb[i] = f.id;
    k->buffers[i] = (struct plane){p,b.size/4,w,h,b.pitch/4};
    return 0;
}

int kms_open(struct kms *k, int width, int height)
{
    *k = (struct kms){.fd=open("/dev/dri/card0", O_RDWR|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW)};
    if (k->fd < 0)
        return -1;
    uint32_t id = 0;
    struct resources r = {.crtcs=(uintptr_t)&id, .ncrtcs=1};
    if (ioctl(k->fd, 0xc04064a0UL, &r)) /* GETRESOURCES */
        return -1;
    if (r.ncrtcs != 1 || !id) {
        errno = EOPNOTSUPP;
        return -1;
    }
    struct crtc_info c = {.id=id};
    if (ioctl(k->fd, 0xc06864a1UL, &c)) /* GETCRTC */
        return -1;
    if (!c.valid || !c.fb || c.x || c.y || c.width != width || c.height != height) {
        errno = EOPNOTSUPP;
        return -1;
    }
    k->original = c.fb;
    k->crtc = id;
    if (allocate(k, 0, width, height) || allocate(k, 1, width, height))
        return -1;
    return 0;
}

static int submit(struct kms *k, uint32_t fb)
{
    int64_t now = milliseconds();
    if (now < 0 || k->pending || k->serial == UINT64_MAX)
        return -1;
    struct flip flip = {k->crtc,fb,1,0,k->serial+1}; /* PAGE_FLIP_EVENT */
    if (ioctl(k->fd, 0xc01864b0UL, &flip))
        return -1;
    k->pending = 1;
    k->deadline = now+1000;
    k->serial++;
    return 0;
}

int kms_submit(struct kms *k)
{
    return submit(k, k->fb[k->next]);
}

int kms_complete(struct kms *k)
{
    struct event e;
    if (!k->pending || read(k->fd, &e, sizeof e) != sizeof e ||
        e.type != 2 || e.length != sizeof e || e.cookie != k->serial ||
        (e.crtc && e.crtc != k->crtc)) {
        errno = EIO;
        return -1;
    }
    k->pending = 0;
    k->next ^= 1;
    return 0;
}

int kms_wait(struct kms *k)
{
    struct pollfd fd = {k->fd, POLLIN, 0};
    int64_t now = milliseconds();
    if (now < 0 || now >= k->deadline ||
        poll(&fd, 1, (int)(k->deadline-now)) != 1 || fd.revents != POLLIN) {
        errno = ETIMEDOUT;
        return -1;
    }
    return kms_complete(k);
}

int kms_close(struct kms *k)
{
    int result = 0;
    if (k->fd < 0)
        return 0;
    if (k->serial && ((k->pending && kms_wait(k)) ||
                      submit(k, k->original) || kms_wait(k)))
        result = -1;
    /* Closing our private DRM fd releases its framebuffer IDs and handles. */
    for (int i = 0; i < 2; i++) {
        struct plane p = k->buffers[i];
        if (p.pixels && munmap(p.pixels, p.capacity*4))
            result = -1;
    }
    if (close(k->fd))
        result = -1;
    k->fd = -1;
    return result;
}
