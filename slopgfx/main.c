/*
 * slopgfx: a small framebuffer tool for the display workstream (D-123).
 * The kernel's DRM/fbdev driver supplies the pixels; this program only packs
 * colours and writes them. No graphics library is linked.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "fb.h"
#include "gfx.h"
#include "image.h"

static void usage(void)
{
    (void)fputs("usage: slopgfx info\n"
                "       slopgfx clear RRGGBB [--hold SECONDS]\n"
                "       slopgfx image FILE.ppm [--hold SECONDS]\n"
                "       slopgfx demo [--hold SECONDS]\n",
                stderr);
}

static int open_fb(struct fbdev *fb)
{
    if (fbdev_open(fb, "/dev/fb0") != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/fb0: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

/*
 * Stop fbcon from repainting the active VT while we own the framebuffer. The mode is
 * restored by vt_release() on the normal path; a killed process can leave KD_GRAPHICS
 * until the VT is switched or KD_TEXT is set again (the test always exits cleanly).
 */
static int vt_acquire(int *fd)
{
    int tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);

    if (tty < 0)
        return -1;
    if (ioctl_int(tty, KDSETMODE, KD_GRAPHICS) != 0) {
        int saved = errno;

        (void)close(tty);
        errno = saved;
        return -1;
    }
    *fd = tty;
    return 0;
}

static void vt_release(int fd)
{
    if (fd >= 0) {
        (void)ioctl_int(fd, KDSETMODE, KD_TEXT);
        (void)close(fd);
    }
}

static int parse_seconds(const char *text, unsigned int *seconds);

static int command_info(void)
{
    struct fbdev fb;

    if (open_fb(&fb) != 0)
        return 1;
    (void)printf("slopgfx: %ux%u, %u bpp, stride %u\n", fb.surface.width,
                 fb.surface.height, fb.surface.bits_per_pixel, fb.surface.stride);
    fbdev_close(&fb);
    return 0;
}

static int command_clear(int argc, char **argv)
{
    struct fbdev fb;
    unsigned int rgb;
    unsigned int color;
    unsigned int hold = 0;
    int tty = -1;

    if (argc != 3 && !(argc == 5 && strcmp(argv[3], "--hold") == 0)) {
        usage();
        return 2;
    }
    if (argc == 5 && parse_seconds(argv[4], &hold) != 0) {
        usage();
        return 2;
    }
    if (gfx_parse_color(argv[2], &rgb) != 0) {
        (void)fprintf(stderr, "slopgfx: colour must be six hexadecimal digits\n");
        return 2;
    }
    if (open_fb(&fb) != 0)
        return 1;
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        return 1;
    }
    color = gfx_pack(&fb.surface, rgb);
    gfx_fill(&fb.surface, color);
    (void)printf("slopgfx: cleared %ux%u\n", fb.surface.width, fb.surface.height);
    (void)fflush(stdout);
    if (hold > 0)
        (void)sleep(hold);
    vt_release(tty);
    fbdev_close(&fb);
    return 0;
}

static int parse_seconds(const char *text, unsigned int *seconds)
{
    unsigned long value = 0;
    size_t i;

    if (text == NULL || *text == '\0')
        return -1;
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        value = value * 10 + (unsigned long)(text[i] - '0');
        if (value > 3600)
            return -1;
    }
    *seconds = (unsigned int)value;
    return 0;
}

static int command_image(int argc, char **argv)
{
    struct gfx_image image;
    struct fbdev fb;
    char error[160];
    unsigned int hold = 0;
    unsigned int x;
    unsigned int y;
    int tty = -1;

    if (argc != 3 && !(argc == 5 && strcmp(argv[3], "--hold") == 0)) {
        usage();
        return 2;
    }
    if (argc == 5 && parse_seconds(argv[4], &hold) != 0) {
        usage();
        return 2;
    }
    if (gfx_image_load_ppm(argv[2], &image, error, sizeof error) != 0) {
        (void)fprintf(stderr, "slopgfx: %s\n", error);
        return 1;
    }
    if (open_fb(&fb) != 0) {
        gfx_image_free(&image);
        return 1;
    }
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        gfx_image_free(&image);
        return 1;
    }
    x = fb.surface.width > image.width ? (fb.surface.width - image.width) / 2 : 0;
    y = fb.surface.height > image.height ? (fb.surface.height - image.height) / 2 : 0;
    gfx_fill(&fb.surface, gfx_pack(&fb.surface, 0x000000));
    gfx_blit_rgb(&fb.surface, &image, x, y);
    (void)printf("slopgfx: image %ux%u at %u,%u\n", image.width, image.height, x, y);
    (void)fflush(stdout);
    if (hold > 0)
        (void)sleep(hold);
    vt_release(tty);
    fbdev_close(&fb);
    gfx_image_free(&image);
    return 0;
}

static int command_demo(int argc, char **argv)
{
    static const unsigned int colors[] = {
        0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
        0xff00ff, 0xff0000, 0x0000ff, 0x000000
    };
    struct fbdev fb;
    unsigned int hold = 0;
    unsigned int bar;
    unsigned int count = (unsigned int)(sizeof colors / sizeof colors[0]);
    int tty = -1;

    if (argc == 4 && strcmp(argv[2], "--hold") == 0) {
        if (parse_seconds(argv[3], &hold) != 0) {
            usage();
            return 2;
        }
    } else if (argc != 2) {
        usage();
        return 2;
    }
    if (open_fb(&fb) != 0)
        return 1;
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        return 1;
    }
    gfx_fill(&fb.surface, gfx_pack(&fb.surface, 0x000000));
    for (bar = 0; bar < count; bar++) {
        unsigned int x = (unsigned int)((unsigned long)fb.surface.width * bar / count);
        unsigned int next = (unsigned int)((unsigned long)fb.surface.width * (bar + 1) /
                                           count);

        gfx_fill_rect(&fb.surface, x, 0, next - x, fb.surface.height,
                      gfx_pack(&fb.surface, colors[bar]));
    }
    gfx_line(&fb.surface, 0, 0, (int)fb.surface.width - 1,
             (int)fb.surface.height - 1, gfx_pack(&fb.surface, 0xffffff));
    (void)printf("slopgfx: drew %ux%u\n", fb.surface.width, fb.surface.height);
    (void)fflush(stdout);
    if (hold > 0)
        (void)sleep(hold);
    vt_release(tty);
    fbdev_close(&fb);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "info") == 0 && argc == 2)
        return command_info();
    if (strcmp(argv[1], "clear") == 0)
        return command_clear(argc, argv);
    if (strcmp(argv[1], "image") == 0)
        return command_image(argc, argv);
    if (strcmp(argv[1], "demo") == 0)
        return command_demo(argc, argv);
    usage();
    return 2;
}
