#ifndef SLOPGFX_FB_H
#define SLOPGFX_FB_H

#include <stddef.h>

#include "gfx.h"

/*
 * The Linux fbdev ABI used by the QEMU bochs-drm driver. These structures are defined
 * here from the kernel's uapi/linux/fb.h layout rather than including kernel headers
 * (D-006/D-123). The static assertions pin the x86_64 sizes.
 */

struct fb_bitfield {
    unsigned int offset;
    unsigned int length;
    unsigned int msb_right;
};

struct fb_var_screeninfo {
    unsigned int xres;
    unsigned int yres;
    unsigned int xres_virtual;
    unsigned int yres_virtual;
    unsigned int xoffset;
    unsigned int yoffset;
    unsigned int bits_per_pixel;
    unsigned int grayscale;
    struct fb_bitfield red;
    struct fb_bitfield green;
    struct fb_bitfield blue;
    struct fb_bitfield transp;
    unsigned int nonstd;
    unsigned int activate;
    unsigned int height;
    unsigned int width;
    unsigned int accel_flags;
    unsigned int pixclock;
    unsigned int left_margin;
    unsigned int right_margin;
    unsigned int upper_margin;
    unsigned int lower_margin;
    unsigned int hsync_len;
    unsigned int vsync_len;
    unsigned int sync;
    unsigned int vmode;
    unsigned int rotate;
    unsigned int colorspace;
    unsigned int reserved[4];
};

struct fb_fix_screeninfo {
    char id[16];
    unsigned long smem_start;
    unsigned int smem_len;
    unsigned int type;
    unsigned int type_aux;
    unsigned int visual;
    unsigned short xpanstep;
    unsigned short ypanstep;
    unsigned short ywrapstep;
    unsigned int line_length;
    unsigned long mmio_start;
    unsigned int mmio_len;
    unsigned int accel;
    unsigned short capabilities;
    unsigned short reserved[2];
};

#define FBIOGET_VSCREENINFO 0x4600UL
#define FBIOGET_FSCREENINFO 0x4602UL

struct fbdev {
    int fd;
    void *map;
    size_t map_length;
    struct gfx_surface surface;
};

/* Open /dev/fb0, query its mode and map the framebuffer. Returns 0 or -1 (errno). */
int fbdev_open(struct fbdev *fb, const char *path);
void fbdev_close(struct fbdev *fb);

#endif
