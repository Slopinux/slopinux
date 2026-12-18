/* Open and map the kernel framebuffer (D-123). */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "fb.h"

_Static_assert(sizeof(struct fb_bitfield) == 12, "fb_bitfield ABI size");
_Static_assert(sizeof(struct fb_var_screeninfo) == 160, "fb_var_screeninfo ABI size");
_Static_assert(sizeof(struct fb_fix_screeninfo) == 80, "fb_fix_screeninfo ABI size");
_Static_assert(offsetof(struct fb_fix_screeninfo, line_length) == 48,
               "fb_fix_screeninfo line_length offset");
_Static_assert(offsetof(struct fb_fix_screeninfo, mmio_start) == 56,
               "fb_fix_screeninfo mmio_start offset");

int fbdev_open(struct fbdev *fb, const char *path)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    size_t expected;

    if (fb == NULL || path == NULL) {
        errno = EINVAL;
        return -1;
    }
    memset(fb, 0, sizeof *fb);
    fb->fd = -1;
    fb->fd = open(path, O_RDWR | O_CLOEXEC);
    if (fb->fd < 0)
        return -1;
    memset(&var, 0, sizeof var);
    memset(&fix, 0, sizeof fix);
    if (ioctl(fb->fd, FBIOGET_VSCREENINFO, &var) != 0 ||
        ioctl(fb->fd, FBIOGET_FSCREENINFO, &fix) != 0)
        goto fail;
    if (var.bits_per_pixel != 32 || var.xres == 0 || var.yres == 0 ||
        var.xoffset != 0 || var.yoffset != 0 ||
        (size_t)fix.line_length < (size_t)var.xres * 4U ||
        var.red.length != 8 || var.green.length != 8 || var.blue.length != 8 ||
        var.red.offset > 24 || var.green.offset > 24 || var.blue.offset > 24) {
        errno = EOPNOTSUPP;
        goto fail;
    }
    expected = (size_t)fix.line_length * var.yres;
    if (fix.smem_len < expected) {
        errno = EINVAL;
        goto fail;
    }
    fb->map_length = fix.smem_len;
    fb->map = mmap(NULL, fb->map_length, PROT_READ | PROT_WRITE, MAP_SHARED,
                   fb->fd, 0);
    if (fb->map == MAP_FAILED) {
        fb->map = NULL;
        goto fail;
    }
    fb->surface.pixels = fb->map;
    fb->surface.width = var.xres;
    fb->surface.height = var.yres;
    fb->surface.stride = fix.line_length;
    fb->surface.bits_per_pixel = var.bits_per_pixel;
    fb->surface.red.offset = var.red.offset;
    fb->surface.red.length = var.red.length;
    fb->surface.green.offset = var.green.offset;
    fb->surface.green.length = var.green.length;
    fb->surface.blue.offset = var.blue.offset;
    fb->surface.blue.length = var.blue.length;
    return 0;

fail:
    {
        int saved = errno;

        (void)close(fb->fd);
        fb->fd = -1;
        errno = saved;
    }
    return -1;
}

void fbdev_close(struct fbdev *fb)
{
    if (fb == NULL)
        return;
    if (fb->map != NULL)
        (void)munmap(fb->map, fb->map_length);
    if (fb->fd >= 0)
        (void)close(fb->fd);
    fb->map = NULL;
    fb->fd = -1;
}
