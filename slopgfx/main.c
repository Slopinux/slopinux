/*
 * slopgfx: a small framebuffer tool for the display workstream (D-123).
 * The kernel's DRM/fbdev driver supplies the pixels; this program only packs
 * colours and writes them. No graphics library is linked.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <time.h>
#include <unistd.h>

#include "fb.h"
#include "desktop.h"
#include "app.h"
#include "channel.h"
#include "font.h"
#include "gfx.h"
#include "hold.h"
#include "image.h"
#include "ui.h"
#include "surface.h"

static void usage(void)
{
    (void)fputs("usage: slopgfx info\n"
                "       slopgfx login\n"
                "       slopgfx desktop --live terminal\n"
                "       slopgfx desktop [--kms] [--observe|--control N SCRIPT] [APP [APP]]\n"
                "         N: 1 or 2; APP: counter, palette, bars, terminal, fields, files or pad\n"
                "       slopgfx bench [--kms]\n"
                "       slopgfx mode\n"
                "       slopgfx clear RRGGBB [--hold SECONDS]\n"
                "       slopgfx view FILE [--background RRGGBB]\n"
                "       slopgfx image FILE [--fit | --scale 1..16] [--background RRGGBB] "
                "[--hold SECONDS]\n"
                "       slopgfx text [--] TEXT [--color RRGGBB] [--scale N] "
                "[--hold SECONDS]\n"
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

/* Hold signals through the graphics window so Ctrl-C can restore KD_TEXT first. */
static int signal_fd = -1;
static sigset_t saved_signal_mask;
static int signals_blocked;

static void block_hold_signals(void)
{
    sigset_t set;

    if (signals_blocked)
        return;
    if (sigemptyset(&set) != 0 || sigaddset(&set, SIGINT) != 0 ||
        sigaddset(&set, SIGTERM) != 0 ||
        sigprocmask(SIG_BLOCK, &set, &saved_signal_mask) != 0)
        return;
    signal_fd = signalfd(-1, &set, SFD_CLOEXEC);
    /* If signalfd is unavailable, keep the signals blocked and sleep; the pending
     * signal is delivered after KD_TEXT is restored. */
    signals_blocked = 1;
}

static void unblock_hold_signals(void)
{
    if (!signals_blocked)
        return;
    (void)sigprocmask(SIG_SETMASK, &saved_signal_mask, NULL);
    if (signal_fd >= 0)
        (void)close(signal_fd);
    signal_fd = -1;
    signals_blocked = 0;
}

static long long monotonic_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    return (long long)now.tv_sec * 1000LL + now.tv_nsec / 1000000L;
}

/* Wait until the deadline; return a signal number if a held signal arrives, else 0. */
static int hold_seconds(unsigned int seconds)
{
    if (signal_fd < 0) {
        (void)sleep(seconds);
        return 0;
    }
    return gfx_hold_wait(signal_fd, seconds, monotonic_ms);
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

static int command_mode(void)
{
    int tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    int mode = -1;

    if (tty < 0 || ioctl(tty, KDGETMODE, &mode) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        if (tty >= 0)
            (void)close(tty);
        return 1;
    }
    (void)close(tty);
    (void)printf("slopgfx: mode %s\n", mode == (int)KD_GRAPHICS ? "graphics" : "text");
    return 0;
}

static int command_clear(int argc, char **argv)
{
    struct fbdev fb;
    unsigned int rgb;
    unsigned int color;
    unsigned int hold = 0;
    int tty = -1;
    int interrupted;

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
    block_hold_signals();
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        unblock_hold_signals();
        return 1;
    }
    color = gfx_pack(&fb.surface, rgb);
    gfx_fill(&fb.surface, color);
    (void)printf("slopgfx: cleared %ux%u\n", fb.surface.width, fb.surface.height);
    (void)fflush(stdout);
    interrupted = hold > 0 ? hold_seconds(hold) : 0;
    vt_release(tty);
    fbdev_close(&fb);
    unblock_hold_signals();
    return interrupted > 0 ? 128 + interrupted : 0;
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

static int command_text(int argc, char **argv)
{
    const struct gfx_font *font = &gfx_font_5x7;
    struct fbdev fb;
    const char *text;
    unsigned int rgb = 0xffffff;
    unsigned int scale = 1;
    unsigned int hold = 0;
    unsigned int width;
    unsigned int height;
    unsigned int x;
    unsigned int y;
    int tty = -1;
    int interrupted;
    int i = 2;

    /* TEXT comes first; "--" before it allows text that starts with "--". */
    if (argc > 2 && strcmp(argv[2], "--") == 0)
        i = 3;
    if (argc <= i) {
        usage();
        return 2;
    }
    if (i == 2 && strncmp(argv[2], "--", 2) == 0) {
        (void)fprintf(stderr, "slopgfx: text: TEXT must come before the options "
                              "(use -- before text that starts with --)\n");
        return 2;
    }
    text = argv[i];
    for (i++; i < argc; i++) {
        if (strcmp(argv[i], "--hold") == 0 && i + 1 < argc) {
            if (parse_seconds(argv[++i], &hold) != 0) {
                usage();
                return 2;
            }
        } else if (strcmp(argv[i], "--color") == 0 && i + 1 < argc) {
            if (gfx_parse_color(argv[++i], &rgb) != 0) {
                (void)fprintf(stderr,
                              "slopgfx: colour must be six hexadecimal digits\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            if (parse_seconds(argv[++i], &scale) != 0 || scale == 0 ||
                scale > 16) {
                (void)fprintf(stderr, "slopgfx: scale must be 1..16\n");
                return 2;
            }
        } else {
            usage();
            return 2;
        }
    }

    width = gfx_text_width(font, text, scale);
    height = gfx_text_height(font, text, scale);
    if (open_fb(&fb) != 0)
        return 1;
    block_hold_signals();
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        unblock_hold_signals();
        return 1;
    }
    x = fb.surface.width > width ? (fb.surface.width - width) / 2 : 0;
    y = fb.surface.height > height ? (fb.surface.height - height) / 2 : 0;
    gfx_fill(&fb.surface, gfx_pack(&fb.surface, 0x000000));
    gfx_draw_text(&fb.surface, font, text, x, y, gfx_pack(&fb.surface, rgb),
                  scale);
    (void)printf("slopgfx: text %ux%u at %u,%u\n", width, height, x, y);
    (void)fflush(stdout);
    interrupted = hold > 0 ? hold_seconds(hold) : 0;
    vt_release(tty);
    fbdev_close(&fb);
    unblock_hold_signals();
    return interrupted > 0 ? 128 + interrupted : 0;
}

static int command_image(int argc, char **argv, int interactive)
{
    struct gfx_image image;
    struct fbdev fb;
    char error[160];
    unsigned int hold = 0;
    unsigned int scale = 1;
    unsigned background = 0;
    int sized = interactive, held = interactive, colored = 0;
    int tty = -1;
    int interrupted;

    if (argc < 3 || !strncmp(argv[2], "--", 2)) {
        usage();
        return 2;
    }
    for (int i = 3; i < argc; i++) {
        if (!sized && !strcmp(argv[i], "--fit")) {
            sized = 1;
            scale = 0;
        } else if (!sized && !strcmp(argv[i], "--scale") && i+1 < argc &&
                   !parse_seconds(argv[i+1], &scale) && scale && scale <= 16) {
            i++;
            sized = 1;
        } else if (!colored && !strcmp(argv[i], "--background") && i+1 < argc &&
                   !gfx_parse_color(argv[i+1], &background)) {
            i++;
            colored = 1;
        } else if (!held && !strcmp(argv[i], "--hold") && i+1 < argc &&
                   !parse_seconds(argv[i+1], &hold)) {
            i++;
            held = 1;
        } else {
            usage();
            return 2;
        }
    }
    if (gfx_image_load(argv[2], background, &image, error, sizeof error) != 0) {
        (void)fprintf(stderr, "slopgfx: %s\n", error);
        return 1;
    }
    if (interactive) {
        struct session session = {.viewer = &image};
        int result = desktop_session(&session);
        gfx_image_free(&image);
        return result;
    }
    if (open_fb(&fb) != 0) {
        gfx_image_free(&image);
        return 1;
    }
    block_hold_signals();
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        gfx_image_free(&image);
        unblock_hold_signals();
        return 1;
    }
    struct image_rect dest = gfx_draw_image(&fb.surface, &image, scale);
    if (!dest.width) {
        (void)fprintf(stderr, "slopgfx: invalid image or framebuffer\n");
        interrupted = 0;
    } else {
        (void)printf("slopgfx: image %ux%u at %u,%u\n", dest.width, dest.height, dest.x, dest.y);
        (void)fflush(stdout);
        interrupted = hold > 0 ? hold_seconds(hold) : 0;
    }
    vt_release(tty);
    fbdev_close(&fb);
    gfx_image_free(&image);
    unblock_hold_signals();
    return interrupted > 0 ? 128 + interrupted : !dest.width;
}

static int command_demo(int argc, char **argv)
{
    struct fbdev fb;
    unsigned int hold = 0;
    int tty = -1;
    int interrupted;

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
    block_hold_signals();
    if (vt_acquire(&tty) != 0) {
        (void)fprintf(stderr, "slopgfx: /dev/tty0: %s\n", strerror(errno));
        fbdev_close(&fb);
        unblock_hold_signals();
        return 1;
    }
    demo_draw(&fb.surface, 0);
    (void)printf("slopgfx: drew %ux%u\n", fb.surface.width, fb.surface.height);
    (void)fflush(stdout);
    interrupted = hold > 0 ? hold_seconds(hold) : 0;
    vt_release(tty);
    fbdev_close(&fb);
    unblock_hold_signals();
    return interrupted > 0 ? 128 + interrupted : 0;
}

int main(int argc, char **argv)
{
    if (argc && (!strcmp(argv[0], "slopui") || !strcmp(argv[0], "/bin/slopui")))
        return slopui_main(argc, argv);
    if (argc < 2) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "info") == 0 && argc == 2)
        return command_info();
    if (!strcmp(argv[1], "bench") && (argc == 2 || (argc == 3 && !strcmp(argv[2], "--kms")))) {
        struct session session = default_session;
        session.benchmark = 1;
        session.kms = argc == 3;
        return desktop_session(&session);
    }
    if (!strcmp(argv[1], "login") && argc == 2 && !getuid() && !geteuid()) {
        struct session session = {.login = 1, .apps = {app_find("terminal")}};
        return desktop_session(&session);
    }
    if (strcmp(argv[1], "desktop") == 0) {
        struct session session;
        if (session_parse(&session, argc-2, argv+2)) {
            usage();
            return 2;
        }
        return desktop_session(&session);
    }
    if (argc == 2 && geteuid() != 0) {
        const struct application *app = app_find(argv[1]);
        if (app)
            return client_main(app);
    }
    if (strcmp(argv[1], "mode") == 0 && argc == 2)
        return command_mode();
    if (strcmp(argv[1], "clear") == 0)
        return command_clear(argc, argv);
    if (strcmp(argv[1], "image") == 0)
        return command_image(argc, argv, 0);
    if (strcmp(argv[1], "view") == 0)
        return command_image(argc, argv, 1);
    if (strcmp(argv[1], "text") == 0)
        return command_text(argc, argv);
    if (strcmp(argv[1], "demo") == 0)
        return command_demo(argc, argv);
    usage();
    return 2;
}
