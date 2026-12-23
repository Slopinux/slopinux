/* Host tests for slopgfx colour packing, drawing, PPM decoding, fonts and clipping. */

#include <stdint.h>
#include <errno.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <poll.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/wait.h>

#include "font.h"
#include "gfx.h"
#include "hold.h"
#include "image.h"
#include "inflate.h"
#include "scene.h"
#include "desktop.h"
#include "channel.h"
#include "ui.h"
#include "surface.h"
#include "terminal.h"
#include "viewer.h"
#include "widgets.h"
#include "fields.h"
#include "pad.h"
#include "greeter.h"

static int failures;
static int checks;

int lifecycle_fuzz(void);
void test_directories(void (*verify)(int, const char *));

static void check(int condition, const char *what)
{
    checks++;
    if (condition) {
        (void)printf("slopgfx-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)fprintf(stderr, "slopgfx-test: FAIL: %s\n", what);
    }
}

static void test_colors_and_fill(void)
{
    unsigned int pixels[8];
    struct gfx_surface surface;
    unsigned int rgb;

    memset(pixels, 0, sizeof pixels);
    surface.pixels = (unsigned char *)pixels;
    surface.width = 4;
    surface.height = 2;
    surface.stride = 16;
    surface.bits_per_pixel = 32;
    surface.red.offset = 16;
    surface.red.length = 8;
    surface.green.offset = 8;
    surface.green.length = 8;
    surface.blue.offset = 0;
    surface.blue.length = 8;

    check(gfx_parse_color("ff0000", &rgb) == 0 && rgb == 0xff0000,
          "parse a red colour");
    check(gfx_parse_color("00ff7F", &rgb) == 0 && rgb == 0x00ff7f,
          "parse mixed-case hexadecimal");
    check(gfx_parse_color("#ff0000", &rgb) != 0, "reject a leading #");
    check(gfx_parse_color("ff000", &rgb) != 0, "reject five digits");
    check(gfx_parse_color("ff00000", &rgb) != 0, "reject seven digits");
    check(gfx_parse_color("gg0000", &rgb) != 0, "reject a non-hex digit");

    check(gfx_pack(&surface, 0xff0000) == 0x00ff0000, "pack red as XRGB");
    check(gfx_pack(&surface, 0x00ff00) == 0x0000ff00, "pack green as XRGB");
    check(gfx_pack(&surface, 0x0000ff) == 0x000000ff, "pack blue as XRGB");
    check(gfx_pack(&surface, 0xffffff) == 0x00ffffff, "pack white as XRGB");

    gfx_fill(&surface, 0x11223344);
    check(pixels[0] == 0x11223344 && pixels[7] == 0x11223344,
          "fill writes every pixel");

    gfx_fill_rect(&surface, 1, 0, 2, 1, 0xaabbccdd);
    check(pixels[0] == 0x11223344 && pixels[1] == 0xaabbccdd &&
              pixels[2] == 0xaabbccdd && pixels[3] == 0x11223344,
          "fill_rect clips horizontally");
    check(pixels[4] == 0x11223344 && pixels[7] == 0x11223344,
          "fill_rect leaves the next row alone");

    gfx_fill_rect(&surface, 3, 1, 0xffffffffU, 0xffffffffU, 0x01020304);
    check(pixels[7] == 0x01020304, "fill_rect clips a huge rectangle");
    check(pixels[0] == 0x11223344, "a huge clipped rectangle does not wrap");

    gfx_fill_rect(&surface, 4, 0, 1, 1, 0xdeadbeef);
    gfx_fill_rect(&surface, 0, 2, 1, 1, 0xdeadbeef);
    check(pixels[0] == 0x11223344 && pixels[3] == 0x11223344,
          "out-of-range rectangles are ignored");

    gfx_line(&surface, 0, 0, 3, 1, 0x55667788);
    check(pixels[0] == 0x55667788 && pixels[7] == 0x55667788,
          "gfx_line reaches both endpoints");
    gfx_line(&surface, -10, -10, -1, -1, 0xdeadbeef);
    gfx_line(&surface, 10, 10, 20, 20, 0xdeadbeef);
    check(pixels[0] == 0x55667788 && pixels[7] == 0x55667788,
          "out-of-range lines do not change the surface");
    gfx_line(&surface, -1000000, -1000000, 1000000, 1000000, 0x99aabbcc);
    check(pixels[0] == 0x99aabbcc && pixels[5] == 0x99aabbcc,
          "a line with extreme coordinates is clipped before drawing");
}

static void test_ppm(void)
{
    static const unsigned char ppm_ok[] = {
        'P', '6', '\n', '2', ' ', '1', '\n', '2', '5', '5', '\n',
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00
    };
    static const unsigned char ppm_comment[] = {
        'P', '6', '\n', '#', ' ', 'c', 'o', 'm', 'm', 'e', 'n', 't', '\n',
        '2', ' ', '1', '\n', '2', '5', '5', '\n',
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00
    };
    static const unsigned char ppm_maxval[] = {
        'P', '6', '\n', '2', ' ', '1', '\n', '1', '5', '\n',
        15, 0, 0, 0, 15, 0
    };
    static const unsigned char ppm_truncated[] = {
        'P', '6', '\n', '2', ' ', '1', '\n', '2', '5', '5', '\n',
        0xff, 0x00, 0x00
    };
    static const unsigned char ppm_trailing[] = {
        'P', '6', '\n', '2', ' ', '1', '\n', '2', '5', '5', '\n',
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 'X'
    };
    static const unsigned char ppm_crlf[] = {
        'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\r',
        0x0a, 0x0a, 0x0a
    };
    static const unsigned char ppm_leading_space[] = {
        ' ', 'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n',
        0, 0, 0
    };
    static const unsigned char ppm_big[] =
        "P6\n5000 5000\n255\n";
    static const unsigned char ppm_missing_space[] =
        "P62 1\n255\n";
    struct gfx_image image;
    char error[160];

    memset(&image, 0, sizeof image);
    check(gfx_image_parse_ppm(ppm_ok, sizeof ppm_ok, &image, error,
                              sizeof error) == 0 &&
              image.width == 2 && image.height == 1 && image.rgb[0] == 0xff &&
              image.rgb[1] == 0 && image.rgb[4] == 0xff,
          "parse a P6 PPM image");
    gfx_image_free(&image);

    check(gfx_image_parse_ppm(ppm_comment, sizeof ppm_comment, &image, error,
                              sizeof error) == 0,
          "parse a PPM comment in the header");
    gfx_image_free(&image);

    check(gfx_image_parse_ppm(ppm_maxval, sizeof ppm_maxval, &image, error,
                              sizeof error) == 0 &&
              image.rgb[0] == 0xff && image.rgb[3] == 0,
          "scale a PPM maxval other than 255");
    gfx_image_free(&image);

    check(gfx_image_parse_ppm(ppm_crlf, sizeof ppm_crlf, &image, error,
                              sizeof error) == 0 && image.rgb[0] == 0x0a,
          "accept one CR separator followed by a 0x0a pixel");
    gfx_image_free(&image);
    check(gfx_image_parse_ppm(ppm_leading_space, sizeof ppm_leading_space, &image,
                              error, sizeof error) == -1,
          "reject leading whitespace before the PPM magic");
    check(gfx_image_parse_ppm(ppm_truncated, sizeof ppm_truncated, &image, error,
                              sizeof error) == -1,
          "reject truncated PPM pixels");
    check(gfx_image_parse_ppm(ppm_trailing, sizeof ppm_trailing, &image, error,
                              sizeof error) == -1,
          "reject trailing non-whitespace after PPM pixels");
    check(gfx_image_parse_ppm(ppm_big, sizeof ppm_big - 1, &image, error,
                              sizeof error) == -1,
          "reject a PPM above the pixel limit");
    check(gfx_image_parse_ppm(ppm_missing_space, sizeof ppm_missing_space - 1,
                              &image, error, sizeof error) == -1,
          "reject a PPM without header whitespace");
    check(gfx_image_parse_ppm((const unsigned char *)"P3\n1 1\n255\n",
                              sizeof("P3\n1 1\n255\n") - 1, &image, error,
                              sizeof error) == -1,
          "reject a non-P6 PPM");
}

static const unsigned char bmp_alpha[134] = {
    'B','M',134, [10]=122, [14]=108, [18]=3, [22]=1, [26]=1, [28]=32,
    [30]=3, [34]=12, [56]=255, [59]=255, [62]=255, [69]=255,
    [122]=0,0,255,255, 0,255,0,128, 255,255,255,0
};

static void test_png(void)
{
    /* Independent Python zlib fixtures: stored, fixed and dynamic blocks. */
    static const unsigned char stored[] = "\x78\x01\x01\x03\x00\xfc\xff\x61\x62\x63\x02\x4d\x01\x27";
    static const unsigned char fixed[] = "\x78\x9c\x4b\x4c\x4a\x06\x00\x02\x4d\x01\x27";
    static const unsigned char dynamic[] =
        "\x78\x9c\xed\xc7\xb7\x01\x00\x20\x0c\xc0\xb0\x5b\x03\x01\x52\x68"
        "\xff\x4f\x9c\xc1\x62\x6d\x92\x52\xb5\xf5\x61\x1e\x39\xd7\x3e\x57"
        "\x38\xe7\x9c\x73\xce\x39\xff\xf8\x07\x36\xc3\x56\x8d";
    unsigned char out[2720];
    check(!gfx_inflate(stored, sizeof stored-1, out, 3) && !memcmp(out, "abc", 3) &&
          !gfx_inflate(fixed, sizeof fixed-1, out, 3) && !memcmp(out, "abc", 3),
          "zlib stored and fixed blocks");
    int ok = !gfx_inflate(dynamic, sizeof dynamic-1, out, sizeof out);
    for (unsigned i = 0; ok && i < sizeof out; i++)
        ok = out[i] == 'a'+i%16;
    check(ok, "dynamic Huffman and overlapping length/distance copies");
    check(gfx_inflate(dynamic, sizeof dynamic-1, out, sizeof out-1) &&
          gfx_inflate(fixed, sizeof fixed-1, out, 4) &&
          gfx_inflate(fixed, sizeof fixed, out, 3) &&
          gfx_inflate(stored, sizeof stored-2, out, 3),
          "require exact inflated size, input consumption and checksum");
    static const unsigned char grey[] =
        "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52"
        "\x00\x00\x00\x02\x00\x00\x00\x05\x08\x00\x00\x00\x00\x4a\xd8\x62"
        "\x40\x00\x00\x00\x03\x49\x44\x41\x54\x78\x9c\x63\xaa\x67\x82\xbe"
        "\x00\x00\x00\x14\x49\x44\x41\x54\x60\x65\x67\x64\x63\x62\x62\x64"
        "\x61\x66\x67\x62\x61\x65\x03\x00\x01\xa1\x00\x38\xc7\x9c\x3d\x79"
        "\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
    static const unsigned char indexed[] =
        "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52"
        "\x00\x00\x00\x02\x00\x00\x00\x01\x08\x03\x00\x00\x00\xc3\xfc\x8f"
        "\xb8\x00\x00\x00\x06\x50\x4c\x54\x45\xff\x00\x00\x00\xff\x00\xd2"
        "\x87\xef\x71\x00\x00\x00\x02\x74\x52\x4e\x53\xff\x80\x08\x0f\xb3"
        "\x6a\x00\x00\x00\x03\x49\x44\x41\x54\x78\x9c\x63\xaa\x67\x82\xbe"
        "\x00\x00\x00\x08\x49\x44\x41\x54\x60\x60\x04\x00\x00\x04\x00\x02"
        "\xc7\x83\x3a\x3f\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
    struct gfx_image image;
    unsigned char data[sizeof indexed];
    memcpy(data, grey, sizeof grey);
    ok = !gfx_image_parse_png(data, sizeof grey-1, 0, &image, NULL, 0) && image.length == 30;
    const unsigned char expected[] = {5,7,6,8,7,12,10,13,15,21};
    for (unsigned i = 0; ok && i < 30; i++)
        ok = image.rgb[i] == expected[i/3];
    check(ok, "PNG reconstructs all five row filters across split IDAT");
    gfx_image_free(&image);
    memcpy(data, indexed, sizeof indexed);
    check(!gfx_image_parse_png(data, sizeof indexed-1, 255, &image, NULL, 0) &&
          image.length == 6 && !memcmp(image.rgb, "\xff\0\0\0\x80\x7f", 6),
          "indexed PNG with tRNS over blue");
    gfx_image_free(&image);
    ok = 1;
    for (size_t i = 0; i < sizeof indexed-1; i++) {
        memcpy(data, indexed, sizeof indexed);
        data[i] ^= 1;
        if (!gfx_image_parse_png(data, sizeof indexed-1, 0, &image, NULL, 0))
            ok = 0;
        gfx_image_free(&image);
        memcpy(data, indexed, sizeof indexed);
        if (!gfx_image_parse_png(data, i, 0, &image, NULL, 0))
            ok = 0;
        gfx_image_free(&image);
    }
    check(ok, "PNG refuses every truncated prefix and single-byte corruption of fixture");
}

static void test_bmp(void)
{
    unsigned char rows[62] = {
        'B','M',62, [10]=54, [14]=40, [18]=1, [22]=2, [26]=1, [28]=24,
        [54]=1,2,3,77, 4,5,6,88
    };
    struct gfx_image image;
    char error[96];
    check(!gfx_image_parse_bmp(rows, sizeof rows, 0, &image, error, sizeof error) &&
          image.width == 1 && image.height == 2 && image.length == 6 &&
          !memcmp(image.rgb, "\6\5\4\3\2\1", 6),
          "bottom-up BGR24 reverses rows and skips padding");
    gfx_image_free(&image);
    memset(rows+22, 255, 4);
    rows[22] = 254;
    rows[28] = 32;
    rows[57] = 0;
    check(!gfx_image_parse_bmp(rows, sizeof rows, 0, &image, error, sizeof error) &&
          !memcmp(image.rgb, "\3\2\1\6\5\4", 6),
          "top-down BGRX ignores reserved bytes including zero");
    gfx_image_free(&image);
    const unsigned char expected[] = {255,0,0, 0,128,127, 0,0,255};
    check(!gfx_image_parse_bmp(bmp_alpha, sizeof bmp_alpha, 0xff, &image, error, sizeof error) &&
          image.length == 9 && image.background == 0xff &&
          !memcmp(image.rgb, expected, sizeof expected),
          "V4 bitfields blend opaque, half-alpha and transparent pixels over blue");
    gfx_image_free(&image);
    unsigned char tmp[150];
    memcpy(tmp, bmp_alpha, 66);
    tmp[2] = 78;
    tmp[10] = 66;
    tmp[14] = 40;
    memcpy(tmp+66, bmp_alpha+122, 12);
    check(!gfx_image_parse_bmp(tmp, 78, 0x123456, &image, error, sizeof error) &&
          image.rgb[4] == 255 && !memcmp(image.rgb+6, "\xff\xff\xff", 3),
          "INFO bitfields with three masks do not infer alpha from reserved bytes");
    gfx_image_free(&image);
    tmp[10] = 54;
    tmp[2] = 66;
    check(gfx_image_parse_bmp(tmp, 66, 0, &image, error, sizeof error) < 0,
          "INFO pixel offset cannot overlap the three colour masks");
    gfx_image_free(&image);
    memcpy(tmp, bmp_alpha, 122);
    memset(tmp+122, 0, 16);
    memcpy(tmp+138, bmp_alpha+122, 12);
    tmp[2] = 150;
    tmp[10] = 138;
    tmp[14] = 124;
    check(!gfx_image_parse_bmp(tmp, sizeof tmp, 0x123456, &image, error, sizeof error) &&
          !memcmp(image.rgb, "\xff\0\0\x09\x9a\x2b\x12\x34\x56", 9),
          "V5 bitfields use the larger header and all three background channels");
    gfx_image_free(&image);
    tmp[126] = 1;
    check(gfx_image_parse_bmp(tmp, sizeof tmp, 0, &image, error, sizeof error) < 0,
          "reject BMP profile references");
    static const struct { unsigned pos, value; } invalid[] = {
        {0,0}, {2,133}, {6,1}, {10,121}, {10,200}, {14,12}, {18,0}, {21,128},
        {22,0}, {25,128}, {26,2}, {28,8}, {30,1}, {34,16}, {46,1}, {56,1}, {69,1}
    };
    int ok = 1;
    for (unsigned i = 0; i < sizeof invalid/sizeof invalid[0]; i++) {
        memcpy(tmp, bmp_alpha, sizeof bmp_alpha);
        tmp[invalid[i].pos] = invalid[i].value;
        if (!gfx_image_parse_bmp(tmp, sizeof bmp_alpha, 0, &image, error, sizeof error) ||
            image.rgb || !error[0])
            ok = 0;
        gfx_image_free(&image);
    }
    check(ok, "reject malformed BMP dimensions, offsets, masks, compression and sizes");
    ok = 1;
    for (size_t n = 0; n < sizeof bmp_alpha; n++) {
        unsigned char *copy = malloc(n ? n : 1);
        if (!copy) {
            ok = 0;
            break;
        }
        memcpy(copy, bmp_alpha, n);
        if (n > 2)
            copy[2] = n; /* Match file length even when the DIB or pixels are short. */
        if (!gfx_image_parse_bmp(copy, n, 0, &image, NULL, 0))
            ok = 0;
        gfx_image_free(&image);
        free(copy);
    }
    check(ok, "reject every truncated V4 prefix even with an adjusted file size");
}

static void test_blit(void)
{
    static const unsigned char ppm[] = {
        'P', '6', '\n', '2', ' ', '1', '\n', '2', '5', '5', '\n',
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00
    };
    unsigned int pixels[8];
    struct gfx_surface surface;
    struct gfx_image image;
    char error[160];

    memset(pixels, 0, sizeof pixels);
    surface.pixels = (unsigned char *)pixels;
    surface.width = 4;
    surface.height = 2;
    surface.stride = 16;
    surface.bits_per_pixel = 32;
    surface.red.offset = 16;
    surface.red.length = 8;
    surface.green.offset = 8;
    surface.green.length = 8;
    surface.blue.offset = 0;
    surface.blue.length = 8;

    check(gfx_image_parse_ppm(ppm, sizeof ppm, &image, error, sizeof error) == 0,
          "parse the blit fixture");
    gfx_blit_rgb(&surface, &image, 1, 1);
    check(pixels[5] == 0x00ff0000 && pixels[6] == 0x0000ff00,
          "blit packs RGB at the requested position");
    gfx_blit_rgb(&surface, &image, 4, 0);
    gfx_blit_rgb(&surface, &image, 0, 2);
    check(pixels[5] == 0x00ff0000, "out-of-range blits are ignored");
    gfx_image_free(&image);
}

static void make_surface(struct gfx_surface *surface, unsigned int *pixels,
                         unsigned int width, unsigned int height)
{
    size_t count = (size_t)width * height;
    size_t i;

    for (i = 0; i < count; i++)
        pixels[i] = 0xdeadbeef;
    surface->pixels = (unsigned char *)pixels;
    surface->width = width;
    surface->height = height;
    surface->stride = width * 4;
    surface->bits_per_pixel = 32;
    surface->red.offset = 16;
    surface->red.length = 8;
    surface->green.offset = 8;
    surface->green.length = 8;
    surface->blue.offset = 0;
    surface->blue.length = 8;
}

static void test_image_scaling(void)
{
    unsigned char rgb[] = {255,0,0, 0,255,0, 0,0,255, 255,255,0};
    struct gfx_image image = {2, 2, rgb, sizeof rgb, 0};
    unsigned pixels[6][8];
    struct gfx_surface s = {(unsigned char *)pixels, 7, 6, sizeof pixels[0], 32,
                            {16,8}, {8,8}, {0,8}};
    for (unsigned y = 0; y < 6; y++)
        pixels[y][7] = 0xdeadbeef;
    struct image_rect r = gfx_draw_image(&s, &image, 0);
    check(r.width == 6 && r.height == 6 && !r.x && !r.y &&
          pixels[2][2] == 0xff0000 && pixels[2][3] == 0xff00 &&
          pixels[3][2] == 0xff && pixels[5][5] == 0xffff00 &&
          !pixels[5][6] && pixels[5][7] == 0xdeadbeef,
          "fit keeps a square on a wide surface and respects row padding");
    r = gfx_draw_image(&s, &image, 2);
    check(r.x == 1 && r.y == 1 && r.width == 4 && r.height == 4 &&
          !pixels[0][1] && pixels[2][2] == 0xff0000 && pixels[3][3] == 0xffff00 &&
          !pixels[5][3], "integer zoom centres replicated pixels on black");
    r = gfx_draw_image(&s, &image, 16);
    check(r.width == 32 && r.height == 32 && !r.x && !r.y &&
          pixels[5][6] == 0xff0000 && pixels[5][7] == 0xdeadbeef,
          "clipped zoom samples the original rectangle without squeezing it");
    s.width = 2;
    image.width = 4;
    image.height = 1;
    r = gfx_draw_image(&s, &image, 0);
    check(r.width == 2 && r.height == 1 && !r.x && r.y == 2 &&
          pixels[2][0] == 0xff00 && pixels[2][1] == 0xffff00 && !pixels[3][0],
          "fit samples pixel centres and keeps a thin row visible");
    image.width = 1;
    image.height = 4;
    s.height = 1;
    r = gfx_draw_image(&s, &image, 0);
    check(r.width == 1 && r.height == 1 && pixels[0][0] == 0xff && !pixels[0][1],
          "portrait reduction preserves a minimum one-pixel column");
    check(!gfx_draw_image(&s, &image, 17).width && pixels[0][0] == 0xff,
          "out-of-range zoom leaves the destination intact");
    image.length--;
    check(!gfx_draw_image(&s, &image, 0).width && pixels[0][0] == 0xff,
          "a short RGB buffer is rejected before clearing the screen");
}

static int exact_margins(unsigned w, unsigned h)
{
    struct gfx_surface s = {.width = 9, .height = 6};
    struct image_rect r[4];
    unsigned n = gfx_image_margins(&s, w, h, r);
    unsigned left = w < s.width ? (s.width-w)/2 : 0;
    unsigned top = h < s.height ? (s.height-h)/2 : 0;
    if (n > 4)
        return 0;
    for (unsigned i = 0; i < n; i++)
        if (!r[i].width || !r[i].height || r[i].x >= s.width || r[i].y >= s.height ||
            r[i].width > s.width-r[i].x || r[i].height > s.height-r[i].y)
            return 0;
    for (unsigned y = 0; y < s.height; y++)
        for (unsigned x = 0; x < s.width; x++) {
            unsigned hits = 0;
            for (unsigned i = 0; i < n; i++)
                hits += x-r[i].x < r[i].width && y-r[i].y < r[i].height;
            if (hits != (x < left || y < top || x-left >= w || y-top >= h))
                return 0;
        }
    return 1;
}

static void test_viewer(void)
{
    check(viewer_event(VIEW_IGNORE, 1, 16, 1) == VIEW_EXIT &&
          viewer_event(VIEW_IGNORE, 1, 1, 1) == VIEW_EXIT &&
          viewer_event(VIEW_IGNORE, 1, 60, 1) == VIEW_SWITCH,
          "Q and Esc exit; F2 switches VT");
    int repeats = 1;
    for (unsigned code = 0; code < 256; code++) {
        int arrow = code == 103 || code == 105 || code == 106 || code == 108;
        if (viewer_event(VIEW_KEY, 1, code, 2) != (arrow ? VIEW_KEY : VIEW_IGNORE))
            repeats = 0;
    }
    check(repeats && viewer_event(VIEW_KEY, 1, 16, 0) == VIEW_IGNORE &&
          viewer_event(VIEW_KEY, 2, 60, 1) == VIEW_IGNORE,
          "only arrows repeat; releases and non-key events are ignored");
    enum viewer_action a = viewer_event(VIEW_KEY, 0, 3, 0);
    check(a == VIEW_DROPPED && viewer_event(a, 1, 16, 1) == VIEW_DROPPED &&
          viewer_event(a, 0, 2, 0) == VIEW_DROPPED &&
          viewer_event(a, 1, 103, 2) == VIEW_DROPPED &&
          viewer_event(a, 1, 60, 1) == VIEW_DROPPED,
          "SYN_DROPPED suppresses exits, switches and repeats across batches");
    a = viewer_event(a, 0, 0, 0);
    check(a == VIEW_IGNORE && viewer_event(a, 1, 35, 1) == VIEW_KEY,
          "SYN_REPORT consumes the sync event and resumes key input");
    check(exact_margins(9, 6) && exact_margins(~0u, ~0u),
          "full and zoomed frames have no background rectangles");
    check(exact_margins(4, 3) && exact_margins(8, 5) &&
          exact_margins(11, 2) && exact_margins(3, 10),
          "odd and clipped margins cover each background pixel exactly once");
    unsigned char rgb[] = {255,0,0, 0,255,0, 0,0,255, 255,255,0};
    struct gfx_image image = {2, 2, rgb, sizeof rgb, 0x112233};
    unsigned pixels[8][9];
    struct gfx_surface s = {(unsigned char *)pixels, 8, 8, sizeof pixels[0], 32,
                            {16,8}, {8,8}, {0,8}};
    struct viewer v;
    pixels[7][8] = 0xabcdef;
    check(!viewer_init(&v, &s, &image) && !viewer_draw(&v) &&
          pixels[0][0] == 0xff0000 && pixels[7][7] == 0xffff00 &&
          pixels[7][8] == 0xabcdef, "viewer starts fitted and respects stride padding");
    check(!viewer_key(&v, 105) && !viewer_key(&v, 108) && !viewer_key(&v, 12),
          "fitted image cannot pan or shrink below its base");
    check(viewer_key(&v, 13) && v.x == 4 && v.y == 4 && v.zoom == 2 &&
          viewer_key(&v, 106) && viewer_key(&v, 108) && !viewer_draw(&v) &&
          pixels[2][2] == 0xff0000 && pixels[3][3] == 0xffff00,
          "zoom and diagonal pan move the colour boundary in both axes");
    check(viewer_key(&v, 78) && v.x == 14 && v.y == 14 &&
          viewer_key(&v, 74) && v.x == 5 && v.y == 5,
          "keypad zoom preserves the centre of a panned crop");
    for (unsigned i = 0; i < 10; i++) {
        viewer_key(&v, 106);
        viewer_key(&v, 108);
    }
    check(v.x == 8 && v.y == 8 && !viewer_key(&v, 106) && !viewer_draw(&v) &&
          pixels[0][0] == 0xffff00, "viewer clamps at the bottom right source edge");
    check(viewer_key(&v, 102) && v.x == 4 && v.y == 4 && v.zoom == 2,
          "Home centres without changing magnification");
    check(viewer_key(&v, 2) && v.native && v.width == 2 && !viewer_draw(&v) &&
          pixels[3][3] == 0xff0000 && pixels[3][2] == 0x112233,
          "actual size centres native pixels on the chosen background");
    for (unsigned i = 0; i < 10; i++)
        viewer_key(&v, 13);
    check(v.zoom == 16 && !viewer_key(&v, 13) && viewer_key(&v, 33) &&
          !v.native && v.zoom == 1 && !v.x && !v.y, "zoom is bounded and F resets fit");
    check(gfx_image_crop(&s, &image, 16, 16, 9, 0) < 0 &&
          gfx_image_crop(&s, &image, 8, 8, 0, ~0u) < 0 &&
          gfx_image_crop(&s, &image, 0, 1, 0, 0) < 0,
          "reject invalid viewport offsets and empty extents");
}

static void test_font(void)
{
    const struct gfx_font *font = &gfx_font_5x7;
    unsigned int pixels[16 * 16];
    struct gfx_surface surface;
    const unsigned char *glyph;
    unsigned int c;
    int all_ink = 1;
    int all_five = 1;
    int all_white = 1;
    int untouched = 1;
    unsigned int i;

    check(font->glyph_width == 5 && font->glyph_height == 7 &&
              font->advance == 6 && font->line_height == 8 &&
              font->first == 32 && font->count == 95,
          "the font covers printable ASCII in a 5x7/6x8 cell");
    check(gfx_font_glyph(font, 'A') == font->rows + ('A' - 32) * 7,
          "a glyph is addressed by its ASCII code");
    check(gfx_font_glyph(font, 0x00) == gfx_font_glyph(font, '?') &&
              gfx_font_glyph(font, 0xff) == gfx_font_glyph(font, '?'),
          "bytes outside printable ASCII fall back to ?");
    check(gfx_font_glyph(font, 'A')[0] == 0x0e &&
              gfx_font_glyph(font, 'A')[1] == 0x11,
          "the A glyph has the expected rows");
    check(gfx_font_glyph(NULL, 'A') == NULL, "a null font has no glyphs");

    for (c = font->first; c < font->first + font->count; c++) {
        unsigned int row;
        int ink = 0;

        glyph = gfx_font_glyph(font, (unsigned char)c);
        if (glyph == NULL) {
            all_ink = 0;
            continue;
        }
        for (row = 0; row < font->glyph_height; row++) {
            if ((glyph[row] & 0x1fU) != 0)
                ink = 1;
            if ((glyph[row] & ~0x1fU) != 0)
                all_five = 0;
        }
        if (c != ' ' && !ink)
            all_ink = 0;
    }
    check(all_ink, "every non-space glyph has ink");
    {
        /* PR #154 review: g, p, q and y sat one row above the baseline. Each
         * lowercase bowl must keep its sides through row 4 and close on row 5,
         * like o, with the descender only on row 6. */
        static const char bowls[] = "opqgy";
        const unsigned char *o = gfx_font_glyph(font, 'o');
        int on_baseline = 1;

        for (i = 1; bowls[i] != '\0'; i++) {
            glyph = gfx_font_glyph(font, (unsigned char)bowls[i]);
            if ((glyph[4] & 0x11U) != 0x11U || glyph[5] == 0 || glyph[6] == 0)
                on_baseline = 0;
        }
        check(on_baseline && o[5] != 0 && o[6] == 0,
              "descender letters close their bowls on the baseline row");
    }
    check(all_five, "glyph rows use only the five columns");

    check(gfx_text_width(font, "", 1) == 0, "empty text has zero width");
    check(gfx_text_width(font, "ABC", 1) == 17,
          "three glyphs are 17 pixels wide without the trailing gap");
    check(gfx_text_width(font, "AB\nC", 1) == 11,
          "width measures the longest line");
    check(gfx_text_width(font, "AB\n", 1) == 11,
          "a trailing newline does not widen the box");
    check(gfx_text_width(font, "A", 2) == 10, "scale doubles the width");
    check(gfx_text_width(font, "A", 0) == 0, "scale 0 has no width");
    check(gfx_text_width(font, "A", 0xffffffffU) == 0xffffffffU,
          "a huge width saturates at the unsigned int maximum");
    check(gfx_text_height(font, "", 1) == 7,
          "empty text is one glyph high");
    check(gfx_text_height(font, "A\nB", 1) == 15,
          "a newline adds a line without the trailing blank row");
    check(gfx_text_height(font, "A", 2) == 14, "scale doubles the height");
    check(gfx_text_height(font, "A", 0) == 0, "scale 0 has no height");
    check(gfx_text_height(font, "A", 0xffffffffU) == 0xffffffffU,
          "a huge height saturates at the unsigned int maximum");
    check(gfx_text_height(font, "A\nB\nC", 0xffffffffU) == 0xffffffffU,
          "a saturated height stays saturated");

    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "I", 0, 0, 0xffffffff, 1);
    check(pixels[0] == 0xffffffff && pixels[4] == 0xffffffff,
          "I draws its top bar");
    check(pixels[16] == 0xdeadbeef && pixels[16 + 1] == 0xdeadbeef &&
              pixels[16 + 2] == 0xffffffff,
          "I draws its centred stem");
    check(pixels[5 * 16] == 0xffffffff && pixels[5 * 16 + 4] == 0xffffffff,
          "I draws its bottom bar");
    check(pixels[6 * 16] == 0xdeadbeef, "the cell's last row stays blank");
    check(pixels[7 * 16] == 0xdeadbeef, "a single line advances 8 pixels");

    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "II", 0, 0, 0xffffffff, 1);
    check(pixels[6] == 0xffffffff,
          "the second glyph starts one advance later");

    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "I", 0, 0, 0xffffffff, 2);
    check(pixels[0] == 0xffffffff && pixels[1] == 0xffffffff &&
              pixels[16] == 0xffffffff && pixels[17] == 0xffffffff,
          "scale 2 draws a 2x2 pixel block");
    check(pixels[2 * 16] == 0xdeadbeef && pixels[2 * 16 + 4] == 0xffffffff,
          "scale 2 maps the stem to columns 4 and 5");
    check(pixels[10] == 0xdeadbeef,
          "scale 2 does not draw past the glyph width");

    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "I\nI", 0, 0, 0xffffffff, 1);
    check(pixels[8 * 16] == 0xffffffff && pixels[7 * 16] == 0xdeadbeef,
          "a newline starts the next glyph one line lower");

    make_surface(&surface, pixels, 4, 4);
    gfx_draw_text(&surface, font, "I", 3, 0, 0xffffffff, 1);
    check(pixels[3] == 0xffffffff && pixels[0] == 0xdeadbeef &&
              pixels[2] == 0xdeadbeef,
          "text is clipped at the right edge");
    make_surface(&surface, pixels, 4, 4);
    gfx_draw_text(&surface, font, "I", 0, 3, 0xffffffff, 1);
    check(pixels[12] == 0xffffffff && pixels[13] == 0xffffffff &&
              pixels[14] == 0xffffffff && pixels[15] == 0xffffffff &&
              pixels[8] == 0xdeadbeef,
          "text is clipped at the bottom edge");

    {
        unsigned int fallback_pixels[16 * 16];
        struct gfx_surface fallback;

        make_surface(&surface, pixels, 16, 16);
        make_surface(&fallback, fallback_pixels, 16, 16);
        gfx_draw_text(&surface, font, "\xff", 0, 0, 0xffffffff, 1);
        gfx_draw_text(&fallback, font, "?", 0, 0, 0xffffffff, 1);
        check(memcmp(pixels, fallback_pixels, sizeof pixels) == 0,
              "an unknown byte draws the ? glyph");
    }

    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "I\nB", 0, 0, 0xffffffff, 0xffffffffU);
    for (i = 0; i < 16 * 16; i++) {
        if (pixels[i] != 0xffffffff)
            all_white = 0;
    }
    check(all_white, "a huge scale clips instead of overflowing");

    /* PR #154 review: the test above cannot see a wrapped glyph position.
     * The second I starts past UINT_MAX; without saturation it would wrap to
     * x = 0 and draw its stem on pixel 2. */
    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "II", 0xfffffffaU, 0, 0xffffffff, 1);
    for (i = 0; i < 16 * 16; i++) {
        if (pixels[i] != 0xdeadbeef)
            untouched = 0;
    }
    check(untouched, "a glyph advanced past UINT_MAX does not wrap to x = 0");
    make_surface(&surface, pixels, 16, 16);
    gfx_draw_text(&surface, font, "I\nI", 0, 0xfffffffaU, 0xffffffff, 1);
    untouched = 1;
    for (i = 0; i < 16 * 16; i++) {
        if (pixels[i] != 0xdeadbeef)
            untouched = 0;
    }
    check(untouched, "a line moved past UINT_MAX does not wrap to y = 0");
    gfx_draw_glyph(NULL, NULL, 'A', 0, 0, 0, 0);
    gfx_draw_text(NULL, NULL, NULL, 0, 0, 0, 0);
    check(1, "glyph and text drawing tolerate null arguments");
}

static unsigned int fuzz_next(unsigned int *state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

/*
 * Fake clocks for gfx_hold_wait. A failing clock counts its failures; after
 * three it writes one byte into the watched pipe (the "watchdog"), so a hold
 * loop that keeps polling on a broken clock wakes up and returns a signal
 * instead of hanging the test (#151).
 */
static int hold_pipe[2] = {-1, -1};
static unsigned int clock_calls;
static unsigned int clock_failures;
static int watchdog_fired;

static long long clock_failure(void)
{
    clock_failures++;
    if (clock_failures == 3 && !watchdog_fired) {
        watchdog_fired = write(hold_pipe[1], "x", 1) == 1;
    }
    return -1;
}

static long long clock_always_fails(void)
{
    clock_calls++;
    return clock_failure();
}

static long long clock_fails_after_start(void)
{
    clock_calls++;
    return clock_calls == 1 ? 1000 : clock_failure();
}

static long long clock_jumps_past_deadline(void)
{
    clock_calls++;
    return clock_calls == 1 ? 0 : 5000;
}

static long long clock_stands_still(void)
{
    clock_calls++;
    return 1000;
}

static void close_hold_pipe(void)
{
    if (hold_pipe[0] >= 0)
        (void)close(hold_pipe[0]);
    if (hold_pipe[1] >= 0)
        (void)close(hold_pipe[1]);
    hold_pipe[0] = -1;
    hold_pipe[1] = -1;
}

static int reset_hold_pipe(void)
{
    close_hold_pipe();
    clock_calls = 0;
    clock_failures = 0;
    watchdog_fired = 0;
    return pipe(hold_pipe);
}

static int open_hold_pipe(const char *name)
{
    int ok = reset_hold_pipe() == 0 && hold_pipe[0] >= 0 && hold_pipe[1] >= 0;

    check(ok, name);
    return ok;
}

static void test_hold(void)
{
    struct signalfd_siginfo info;
    int result;

    if (!open_hold_pipe("the hold test pipe opens"))
        return;
    result = gfx_hold_wait(hold_pipe[0], 1, clock_jumps_past_deadline);
    check(result == 0 && clock_calls == 2,
          "a hold ends once the clock passes the deadline");

    if (!open_hold_pipe("the hold test pipe reopens"))
        return;
    memset(&info, 0, sizeof info);
    info.ssi_signo = SIGINT;
    check(write(hold_pipe[1], &info, sizeof info) == (ssize_t)sizeof info,
          "a held SIGINT is queued");
    result = gfx_hold_wait(hold_pipe[0], 60, clock_stands_still);
    check(result == SIGINT, "a held signal ends the hold with its number");

    /* #151: a clock that never works used to keep the hold polling forever. */
    if (!open_hold_pipe("the hold test pipe reopens"))
        return;
    result = gfx_hold_wait(hold_pipe[0], 1, clock_always_fails);
    check(result == 0 && !watchdog_fired,
          "a clock that cannot be read falls back to sleeping and ends the hold");

    /* #151: a clock that fails after the deadline was set must not spin. */
    if (!open_hold_pipe("the hold test pipe reopens"))
        return;
    result = gfx_hold_wait(hold_pipe[0], 60, clock_fails_after_start);
    check(result == 0 && !watchdog_fired && clock_calls == 2,
          "a clock that fails during the hold ends it at once");
    close_hold_pipe();
}

static void test_fuzz(void)
{
    static const unsigned char seeds[][24] = {
        {'P', '6', '\n', '2', ' ', '1', '\n', '2', '5', '5', '\n',
         0xff, 0x00, 0x00, 0x00, 0xff, 0x00},
        {'P', '6', '\n', '#', 'x', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n',
         0x10, 0x20, 0x30},
        {'P', '6', '\n', '2', ' ', '1', '\n', '1', '5', '\n',
         0x0f, 0, 0, 0, 0x0f, 0}
    };
    static const size_t seed_lengths[] = {17, 17, 16};
    static const size_t seed_count = sizeof seeds / sizeof seeds[0];
    unsigned char buffer[128];
    unsigned int state = 0x5a10U;
    int case_index;

    for (case_index = 0; case_index < 10000; case_index++) {
        struct gfx_image image;
        char error[96];
        size_t source = fuzz_next(&state) % seed_count;
        size_t length = seed_lengths[source];
        size_t i;

        memcpy(buffer, seeds[source], length);
        for (i = 0; i < 1 + fuzz_next(&state) % 4; i++) {
            unsigned int operation = fuzz_next(&state) % 4;

            if (operation == 0 && length > 0) {
                /* Value first, then position: one expression would leave the
                 * order of the two draws unspecified; this is GCC's order. */
                unsigned char flip = (unsigned char)fuzz_next(&state);

                buffer[fuzz_next(&state) % length] ^= flip;
            } else if (operation == 1 && length > 0)
                length = fuzz_next(&state) % (length + 1);
            else if (operation == 2 && length < sizeof buffer)
                buffer[length++] = (unsigned char)fuzz_next(&state);
            else if (operation == 3 && length > 0)
                buffer[length - 1] = (unsigned char)fuzz_next(&state);
        }
        {
            /* Parse an exactly sized copy rather than the 128-byte scratch
             * buffer: a small over-read is less likely to read valid-looking
             * bytes from the scratch buffer, but sloplibc malloc has no guard
             * pages or redzones and UBSan does not catch heap over-reads, so
             * this does not detect over-reads. */
            unsigned char *copy = malloc(length > 0 ? length : 1);

            if (copy == NULL)
                continue;
            memcpy(copy, buffer, length);
            (void)gfx_image_parse_ppm(copy, length, &image, error, sizeof error);
            gfx_image_free(&image);
            free(copy);
        }
    }
    check(1, "10,000 mutated PPM inputs do not crash");
}

static void test_scene(void)
{
    uint32_t out[30], a[] = {1,2,3,99,4,5,6,99}, b[] = {7,8,9,10};
    struct scene s;
    struct window w = {1,-1,1,{a,8,3,2,4}};
    struct window top = {2,1,1,{b,4,2,2,2}};
    memset(out, 0xff, sizeof out);
    if (scene_init(&s, (struct plane){out,30,5,5,6}) < 0) {
        check(0, "valid scene");
        return;
    }
    check(scene_put(&s, w) == 0 && scene_put(&s, top) == 0 &&
          scene_render(&s) == 25 && out[6] == 2 && out[7] == 7 &&
          out[12] == 5 && out[14] == 10 && out[11] == UINT32_MAX,
          "clipped overlapping windows respect both strides");
    check(!scene_click(&s, -1, 1) && !scene_click(&s, 3, 1) &&
          scene_click(&s, 1, 1) == 2 && !scene_render(&s),
          "off-screen and edge misses, top click and idle require no repaint");
    check(scene_click(&s, 0, 1) == 1 && scene_render(&s) == 4 && out[7] == 3,
          "click exposed pixel raises only the clipped window");
    w.image.capacity--;
    check(scene_put(&s, w) < 0 && !scene_render(&s) && out[7] == 3,
          "short buffer rejected before scene mutation");
    w.image.capacity++;
    w.x = 4;
    w.y = 4;
    check(scene_put(&s, w) == 0 && scene_render(&s) == 5 &&
          !out[6] && out[7] == 7 && out[28] == 1 && out[29] == UINT32_MAX,
          "move restores exposed pixels and clips bottom right");
    check(!scene_remove(&s, 1) && scene_remove(&s, 1) < 0 &&
          scene_render(&s) == 1 && !out[28], "close repaints old footprint");

    /* Compare incremental moves with a full per-pixel reference. */
    int ok = 1;
    for (int y = -2; y <= 5; y++) {
        for (int x = -3; x <= 5; x++) {
            w.x = x;
            w.y = y;
            ok &= scene_put(&s, w) == 0;
            scene_render(&s);
            for (int j = 0; j < 5; j++) {
                for (int i = 0; i < 5; i++) {
                    uint32_t expected = 0;
                    if (i >= x && i < x + 3 && j >= y && j < y + 2)
                        expected = a[(j-y)*4 + i-x];
                    else if (i >= 1 && i <= 2 && j >= 1 && j <= 2)
                        expected = b[(j-1)*2 + i-1];
                    ok &= out[j*6+i] == expected;
                }
                ok &= out[j*6+5] == UINT32_MAX;
            }
        }
    }
    check(ok, "72 incremental frames match full reference including padding");
    w.x = 0;
    w.y = 0;
    scene_put(&s, w);
    scene_render(&s);
    w.x++;
    w.y++;
    check(!scene_put(&s, w) && scene_render(&s) == 10 && !out[0] &&
          out[7] == 1 && out[15] == 6, "diagonal drag redraws exactly the union");
    w.image.width = 1;
    check(!scene_put(&s, w) && scene_render(&s) == 6 && out[8] == 8 &&
          out[13] == 4 && out[14] == 10, "shrink redraws exposed strips once");
    scene_remove(&s, 1);
    scene_render(&s);
    w.image = (struct plane){a,8,1,1,1};
    for (int i = 0; i < 17; i++) {
        w.x = i % 5;
        w.y = i / 5;
        scene_put(&s, w);
    }
    check(scene_render(&s) == 25 && out[19] == 1 && out[7] == 7,
          "damage overflow falls back to one full repaint");
}

static void test_channel(void)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) {
        check(0, "private channel");
        return;
    }
    struct message m;
    uint32_t wire[7] = {24, COMMIT, 1, 1, 0, 0, 0};
    int ok = 1;
    /* Reject every partial length and a valid prefix with excess payload. */
    for (size_t len = 1; len <= sizeof wire; len++) {
        if (len == 24)
            continue;
        ok &= send(pair[0], wire, len, MSG_DONTWAIT) == (ssize_t)len &&
              channel_read(pair[1], &m, MSG_DONTWAIT) < 0;
    }
    check(ok, "channel rejects truncated and oversized packets");
    for (unsigned i = 0; i < 4; i++) {
        uint32_t old = wire[i];
        wire[i] = i == 3 ? 0 : UINT32_MAX;
        ok &= send(pair[0], wire, 24, MSG_DONTWAIT) == 24 &&
              channel_read(pair[1], &m, MSG_DONTWAIT) < 0;
        wire[i] = old;
    }
    check(ok, "reject malformed length, opcode/flags, object and serial");

    static uint32_t slot[CLIENT_W*CLIENT_H];
    static uint32_t other[CLIENT_W*CLIENT_H];
    static uint32_t screen[640*480];
    struct desktop d;
    struct peer p = {.fd = pair[0], .pixels = {slot,other}};
    if (desktop_init(&d, (struct plane){screen,640*480,640,480,640}, &default_session)) {
        check(0, "channel desktop");
        goto done;
    }
    check(!channel_send(pair[1], (struct message){COMMIT,1,0,0}) &&
          peer_dispatch(&p, &d, 1) < 0 && !p.serial,
          "commit before handshake cannot map a surface");
    check(!channel_send(pair[1], (struct message){HELLO,1,1,1}) &&
          peer_dispatch(&p, &d, 1) < 0 && !p.serial,
          "single-buffer protocol cannot start a two-slot session");
    check(!channel_send(pair[1], (struct message){HELLO,1,2,2}) &&
          peer_dispatch(&p, &d, 1) < 0 && !p.serial,
          "protocol without control snapshots is refused");
    check(!peer_press(&p, 500, 100) && !peer_press(&p, 5, 6) && !p.queued,
          "ignore clicks before HELLO establishes the window size");
    check(!channel_send(pair[1], (struct message){HELLO,1,3,3}) &&
          !peer_dispatch(&p, &d, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == CONFIGURE && m.x == CLIENT_W && m.y == CLIENT_H,
          "hello configures the server-sized slot");
    slot[0] = 0x112233;
    check(!peer_press(&p, 5, 6) && p.queued == 1 &&
          !channel_send(pair[1], (struct message){COMMIT,1,0,0}) &&
          !peer_dispatch(&p, &d, 1) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == PRESS && m.serial == 2 &&
          m.x == 5 && m.y == 6, "press follows first frame without releasing the visible slot");
    slot[0] = 0xffffff;
    check(!channel_send(pair[1], (struct message){COMMIT,1,0,0}) &&
          peer_dispatch(&p, &d, 1) < 0 &&
          d.scene.stack[1].image.pixels[36*360+2] == 0x112233 &&
          d.scene.stack[1].image.pixels[0] == 0x087f85,
          "stale frame and slot mutation cannot change retained content or decorations");
    check(!channel_send(pair[1], (struct message){COMMIT,2,0,0}) &&
          peer_dispatch(&p, &d, 1) < 0 &&
          !channel_send(pair[1], (struct message){COMMIT,2,2,0}) &&
          peer_dispatch(&p, &d, 1) < 0 && p.front_serial == 1 &&
          d.scene.stack[1].image.pixels[36*360+2] == 0x112233,
          "busy and out-of-range slots rejected before sampling");
    check(peer_press(&p, CLIENT_W, 0) < 0 && peer_press(&p, 0, CLIENT_H) < 0,
          "pointer coordinates bounded by client area");
    for (unsigned i = 0; i < 16; i++)
        ok &= !peer_press(&p, i, 0);
    check(ok && !peer_press(&p, 1, 1) && p.queued == 16,
          "stalled client input queue stays bounded without disconnecting");
    other[0] = 0x654321;
    check(!peer_close(&p, 25) && !peer_closing(&p) && !p.queued &&
          !peer_activate(&p) && !peer_close(&p, 500) && p.close_by == 1025 &&
          !channel_send(pair[1], (struct message){COMMIT,2,1,0}) &&
          !peer_dispatch(&p, &d, 1) && peer_closing(&p) &&
          d.scene.stack[1].image.pixels[36*360+2] == other[0] &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
          m.serial == 1 && !m.x && !m.y &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CLOSE && m.serial == 3 &&
          !m.x && !m.y, "close drops queued input, keeps deadline and follows release");
    check(!peer_close(&p, 900) && !peer_press(&p, 1, 1) &&
          channel_read(pair[1], &m, MSG_DONTWAIT) < 0 &&
          !channel_send(pair[1], (struct message){COMMIT,3,0,0}) &&
          peer_dispatch(&p, &d, 1) < 0, "close is terminal and idempotent");
    desktop_present(&d);
    slot[0] = other[0];
    check(!desktop_commit(&d, 1, slot, CLIENT_W, CLIENT_H) && !d.scene.pending,
          "identical snapshot schedules no redraw");
    slot[0] = 0xabcdef;
    check(!desktop_commit(&d, 1, slot, CLIENT_W, CLIENT_H) && scene_render(&d.scene) == 1 &&
          d.scene.output.pixels[106*640+12] == 0xabcdef,
          "single changed pixel includes title and border offsets");
    slot[CLIENT_W*CLIENT_H-1] = 0x123456;
    slot[(CLIENT_H-3)*CLIENT_W+CLIENT_W-4] = 0x123456;
    check(!desktop_commit(&d, 1, slot, CLIENT_W, CLIENT_H) && scene_render(&d.scene) == 12 &&
          d.scene.output.pixels[287*640+367] != 0x123456,
          "bounding box at bottom right respects occlusion");
    desktop_cycle(&d);
    desktop_present(&d);
    check(screen[287*640+367] == 0x123456, "raise reveals retained damage");
    struct field_text text = {.line = {{'N','E','W'}}};
    const struct peer waiting = {.fd=pair[0], .pixels={slot,other}, .fields=1,
                                 .owner=&d, .serial=1, .waiting=1,
                                 .width=CLIENT_W, .wanted_w=CLIENT_W,
                                 .height=CLIENT_H, .wanted_h=CLIENT_H};
    for (int closing = 0; closing <= 1; closing++) {
        struct peer src = waiting;
        src.window = desktop_focus(&d);
        field_decode(d.clipboard, "OLD");
        int queued = !peer_key(&src, 46, LEFT_CTRL) && src.queued == 1;
        if (closing)
            queued &= !peer_key(&src, 47, LEFT_CTRL) && !peer_close(&src, 25);
        desktop_cycle(&d);
        check(queued && desktop_focus(&d) != src.window && d.clipboard[0] == 'O' &&
              !channel_write(pair[1], (struct message){FIELD_COMMIT,1,0,3<<7}, &text) &&
              !peer_dispatch(&src, &d, src.window) &&
              !channel_read(pair[1], &m, MSG_DONTWAIT) &&
              (closing ? m.op == CLOSE && peer_closing(&src) :
                         m.op == FIELD_KEY && m.x == 46) &&
              !memcmp(d.clipboard, text.line[0], sizeof d.clipboard),
              closing ? "queued copy uses the new frame before close and drops later paste" :
                        "queued copy uses the new frame after focus changes");
    }
    for (unsigned key = 46; key >= 45; key--) {
        struct peer src = waiting;
        src.window = desktop_focus(&d);
        field_decode(d.clipboard, "OLD");
        check(!peer_key(&src, 30, LEFT_CTRL) && !peer_key(&src, key, RIGHT_CTRL) &&
              !peer_close(&src, 25) &&
              !channel_write(pair[1], (struct message){FIELD_COMMIT,1,0,0}, &text) &&
              !peer_dispatch(&src, &d, src.window) && !peer_closing(&src) && src.waiting &&
              !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == FIELD_KEY && m.x == 30 &&
              d.clipboard[0] == 'O' &&
              !channel_write(pair[1], (struct message){FIELD_COMMIT,2,1,3<<7}, &text) &&
              !peer_dispatch(&src, &d, src.window) && peer_closing(&src) && src.close_by == 1025 &&
              !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
              !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CLOSE && m.serial == 3 &&
              !memcmp(d.clipboard, text.line[0], sizeof d.clipboard),
              key == 45 ? "close waits for queued Ctrl+A before cutting within the deadline" :
                          "close waits for queued Ctrl+A before copying within the deadline");
    }
    desktop_destroy(&d);
    {
        const struct application *pal = app_find("palette");
        struct session ps = {.apps = {pal, pal}};
        struct desktop pd;
        struct peer pp = {.fd = pair[0], .pixels = {slot, other}};
        if (!pal || desktop_init(&pd, (struct plane){screen,640*480,640,480,640}, &ps)) {
            check(0, "palette channel desktop");
        } else {
            check(!channel_send(pair[1], (struct message){HELLO,1,3,3}) &&
                  !peer_dispatch(&pp, &pd, 1) &&
                  !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CONFIGURE &&
                  !channel_send(pair[1], (struct message){COMMIT,1,0,1}) &&
                  peer_dispatch(&pp, &pd, 1) < 0 && pp.waiting && !pp.front_serial &&
                  !pp.snapshot && !pp.writable &&
                  !channel_send(pair[1], (struct message){COMMIT,1,0,0}) &&
                  !peer_dispatch(&pp, &pd, 1) && !pp.waiting &&
                  pp.front_serial == 1 && !pp.snapshot,
                  "palette rejects a nonzero snapshot and accepts zero");
            desktop_destroy(&pd);
        }
    }
done:
    check(!close(pair[0]) && !close(pair[1]), "close private endpoints");
}

static void test_input_recovery(void)
{
    static uint32_t screen[640*480], pixels[2][CLIENT_W*CLIENT_H];
    struct desktop d;
    int pair[2];
    if (desktop_init(&d, (struct plane){screen,640*480,640,480,640}, &default_session)) {
        check(0, "input queue setup");
        return;
    }
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        check(0, "input queue socket pair");
        desktop_destroy(&d);
        return;
    }
    /* Stall on the initial CONFIGURE, before the first COMMIT. */
    struct peer p = {.fd = pair[0], .pixels = {pixels[0], pixels[1]}};
    struct message m;
    int ok = !channel_send(pair[1], (struct message){HELLO,1,3,3}) &&
             !peer_dispatch(&p, &d, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
             m.op == CONFIGURE && m.serial == 1;
    for (unsigned i = 0; i < 32; i++)
        ok &= !peer_press(&p, i, 0);
    check(ok && p.queued == 16 && p.serial == 1 && p.waiting,
          "repeated overflow leaves the outstanding request alone");
    ok = 1;
    for (unsigned i = 0; i <= 16; i++) {
        ok &= !channel_send(pair[1], (struct message){COMMIT,i+1,i%2,0}) &&
              !peer_dispatch(&p, &d, 1);
        if (i)
            ok &= !channel_read(pair[1], &m, MSG_DONTWAIT) &&
                  m.op == RELEASE && m.serial == i;
        if (i < 16)
            ok &= !channel_read(pair[1], &m, MSG_DONTWAIT) &&
                  m.op == PRESS && m.serial == i+2 && m.x == i && !m.y;
    }
    check(ok && !p.queued && !p.waiting, "first 16 presses drain in order");
    check(!peer_press(&p, 42, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == PRESS && m.serial == 18 && m.x == 42 && m.y == 1,
          "same client receives fresh input after catching up");
    check(!close(pair[1]) && peer_dispatch(&p, &d, 1) < 0,
          "lost input client still reports a transport error");
    check(!close(pair[0]), "close input queue endpoint");
    desktop_destroy(&d);
}

static void test_resize(void)
{
    static uint32_t screen[640*480], pixels[640*480], initial[640*480];
    struct desktop d;
    int pair[2];
    if (desktop_init(&d, (struct plane){screen,640*480,640,480,640}, &default_session) ||
        socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        check(0, "resize setup");
        return;
    }
    struct peer p = {.fd = pair[0], .pixels = {initial,pixels}, .counter = 1};
    struct message m;
    desktop_present(&d);
    check(!channel_send(pair[1], (struct message){HELLO,1,3,3}) &&
          !peer_dispatch(&p, &d, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          !channel_send(pair[1], (struct message){COMMIT,1,0,0}) &&
          !peer_dispatch(&p, &d, 1) &&
          !peer_resize(&p, 400, 200) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == CONFIGURE && m.serial == 2 && m.x == 400 && m.y == 200,
          "resize uses a fresh configure serial");
    desktop_present(&d);
    check(!peer_resize(&p, 410, 210) && !peer_resize(&p, 420, 220) &&
          !channel_send(pair[1], (struct message){COMMIT,2,1,COUNTER_PAUSED}) &&
          !peer_dispatch(&p, &d, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          !p.snapshot && p.front_serial == 1 &&
          m.op == RELEASE && m.serial == 2 && m.x == 1 && m.y == 1 && !d.scene.pending &&
          d.scene.stack[1].image.width == 360 &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CONFIGURE &&
          m.serial == 3 && m.x == 420 && m.y == 220,
          "superseded resize releases without display and coalesces drag targets");
    pixels[420*220-1] = 0xff00ff;
    check(!channel_send(pair[1], (struct message){COMMIT,2,1,0}) &&
          peer_dispatch(&p, &d, 1) < 0 && !d.scene.pending &&
          !channel_send(pair[1], (struct message){COMMIT,3,1,COUNTER_PL|7}) &&
          !peer_dispatch(&p, &d, 1) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          p.snapshot == (COUNTER_PL|7) && p.front_serial == 3 &&
          m.op == RELEASE && m.serial == 1 && !m.x && !m.y &&
          d.scene.stack[1].image.width == 424 &&
          d.scene.stack[1].image.pixels[255*424+421] == 0xff00ff,
          "only matching resize serial latches full new stride and last pixel");
    check(peer_resize(&p, MAX_W+1, 200) < 0 && peer_resize(&p, 400, MAX_H+1) < 0 &&
          peer_resize(&p, CLIENT_W-1, 200) < 0 &&
          desktop_commit(&d, 1, pixels, 637, 200) < 0 &&
          desktop_commit(&d, 1, pixels, 400, 407) < 0,
          "slot and work area bounds checked independently");
    check(!peer_resize(&p, CLIENT_W, CLIENT_H) && !peer_press(&p, 400, 200) &&
          !p.queued && !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CONFIGURE,
          "press on old image during shrink cannot disconnect or retarget");
    /* A field client shrinking from the same size receives keyboard input
     * in order, even though pointer coordinates belong to the old frame. */
    struct peer field = {.fd = pair[0], .pixels = {initial,pixels}, .fields = 1,
                         .owner = &d, .window = 1,
                         .serial = 1, .front_serial = 1, .writable = 1,
                         .width = 420, .height = 220};
    struct field_text empty = {0}, paste;
    desktop_cycle(&d);
    field_decode(d.clipboard, "paste");
    check(desktop_focus(&d) == 1 && !peer_resize(&field, CLIENT_W, CLIENT_H) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == CONFIGURE &&
          !peer_key(&field, 30, 0) && !peer_press(&field, 32, 44) &&
          !peer_activate(&field) && !peer_key(&field, 48, 0) &&
          !peer_key(&field, 47, LEFT_CTRL) && field.queued == 4 &&
          !channel_write(pair[1], (struct message){FIELD_COMMIT,2,1,0}, &empty) &&
          !peer_dispatch(&field, &d, 1) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == FIELD_KEY &&
          m.serial == 3 && m.x == 30 && !m.y &&
          !channel_write(pair[1], (struct message){FIELD_COMMIT,3,0,0}, &empty) &&
          !peer_dispatch(&field, &d, 1) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == ACTIVATE && m.serial == 4 &&
          !channel_write(pair[1], (struct message){FIELD_COMMIT,4,1,0}, &empty) &&
          !peer_dispatch(&field, &d, 1) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == FIELD_KEY &&
          m.serial == 5 && m.x == 48 && !m.y &&
          !channel_write(pair[1], (struct message){FIELD_COMMIT,5,0,0}, &empty) &&
          !peer_dispatch(&field, &d, 1) &&
          !channel_read(pair[1], &m, MSG_DONTWAIT) && m.op == RELEASE &&
          !channel_receive(pair[1], &m, MSG_DONTWAIT, &paste) && m.op == FIELD_PASTE &&
          m.serial == 6 && !m.x && !m.y && !field.queued &&
          !memcmp(paste.line[0], d.clipboard, sizeof d.clipboard) && !paste.line[1][0],
          "resize preserves a, Enter, b and Ctrl+V in order but drops PRESS");
    desktop_destroy(&d);
    check(!close(pair[0]) && !close(pair[1]), "close resize endpoints");
}

static void test_terminal_font(void)
{
    uint32_t pixels[2*CELL_H][3*CELL_W];
    struct gfx_surface s = {(unsigned char *)pixels, 3*CELL_W, 2*CELL_H,
                            sizeof pixels[0], 32, {16,8}, {8,8}, {0,8}};
    uint32_t fallback[2*CELL_H][3*CELL_W];
    gfx_fill(&s, 0);
    term_glyph(&s, '?', 0, 0, 1);
    memcpy(fallback, pixels, sizeof pixels);
    int ok = 1;
    for (unsigned ch = 0xa1; ch <= 0xff; ch++) {
        gfx_fill(&s, 0);
        term_glyph(&s, ch, 0, 0, 1);
        unsigned ink = 0;
        for (unsigned y = 0; y < CELL_H; y++)
            for (unsigned x = 0; x < CELL_W; x++)
                ink += pixels[y][x];
        if (!ink || !memcmp(fallback, pixels, sizeof pixels))
            ok = 0;
    }
    check(ok, "all 95 visible Latin-1 supplement cells have ink distinct from fallback");
    gfx_fill(&s, 0);
    term_glyph(&s, 0x100, 0, 0, 1);
    term_glyph(&s, 0xa0, CELL_W, 0, 1);
    check(!memcmp(fallback, pixels, sizeof pixels), "unassigned font slots use ? and NBSP stays blank");
    gfx_fill(&s, 0);
    term_glyph(&s, u'←', 0, 0, 1);
    term_glyph(&s, u'→', CELL_W, 0, 1);
    term_glyph(&s, u'é', 2*CELL_W, 0, 1);
    check(pixels[4][2] && !pixels[4][6] && !pixels[4][14] && pixels[4][18] &&
          pixels[0][30] && pixels[2][28] && !pixels[4][28] && pixels[8][24],
          "arrows point in opposite directions and acute accent clears the letter");
    gfx_fill(&s, 0);
    term_glyph(&s, u'┌', 0, 0, 1);
    term_glyph(&s, u'─', CELL_W, 0, 1);
    term_glyph(&s, u'┐', 2*CELL_W, 0, 1);
    term_glyph(&s, u'│', 0, CELL_H, 1);
    ok = 1;
    for (unsigned x = 5; x < 31; x++)
        ok &= pixels[7][x] && pixels[8][x] && !pixels[6][x];
    for (unsigned y = 7; y < s.height; y++)
        ok &= pixels[y][5] && pixels[y][6] && !pixels[y][4];
    check(ok, "box strokes cross both cell seams without gaps");
    gfx_fill(&s, 0);
    term_glyph(&s, u'╔', 0, 0, 1);
    term_glyph(&s, u'═', CELL_W, 0, 1);
    term_glyph(&s, u'╋', 2*CELL_W, 0, 1);
    check(pixels[5][3] && pixels[9][7] && !pixels[8][6] && pixels[5][12] &&
          pixels[9][11] && pixels[6][24] && pixels[9][35] && !pixels[10][35],
          "double corner rails remain separate and heavy strokes are four pixels wide");
    gfx_fill(&s, 0);
    for (unsigned i = 0; i < 3; i++)
        term_glyph(&s, 0x2591+i, i*CELL_W, 0, 1);
    unsigned ink[3] = {0};
    for (unsigned y = 0; y < CELL_H; y++)
        for (unsigned x = 0; x < s.width; x++)
            ink[x/CELL_W] += pixels[y][x];
    check(ink[0] == 48 && ink[1] == 96 && ink[2] == 144, "quarter, half and three-quarter shading");
    term_glyph(&s, u'▂', 0, CELL_H, 1);
    term_glyph(&s, u'▚', CELL_W, CELL_H, 1);
    term_glyph(&s, u'█', s.width-1, s.height-1, 1);
    check(!pixels[27][0] && pixels[28][0] && pixels[16][12] && !pixels[16][18] &&
          !pixels[31][12] && pixels[31][18] && pixels[31][35] && !pixels[31][34],
          "fractional blocks, diagonal quadrants and clipped full block");
}

static void test_terminal(void)
{
    static struct terminal t;
#define FEED(text) term_feed(&t, (const unsigned char *)(text), sizeof(text)-1)
    term_resize(&t, CLIENT_W, CLIENT_H);
    FEED("\033[44m\033[1;10H\033[1K\033[0m");
    term_resize(&t, CLIENT_W-CELL_W, CLIENT_H);
    check(t.grid[0][0].bg == 4 && t.grid[0][9].bg == 4 && !t.grid[0][10].bg,
          "resize keeps the coloured erase up to and including the cursor");
    FEED("\033[42m\033[2;12H\033[1J\033[0m");
    term_resize(&t, CLIENT_W, CLIENT_H);
    check(t.grid[1][11].bg == 2 && !t.grid[1][12].bg,
          "resize keeps the partially erased last row of a coloured display erase");
    memset(&t, 0, sizeof t);
    term_resize(&t, 56, 40);
    FEED("abcde\033[H1234\r\nX");
    term_resize(&t, 80, 40);
    check(t.grid[0][3].ch == '4' && t.grid[1][0].ch == 'X' && t.y == 1,
          "explicit newline replaces a previous automatic wrap on the same row");
    memset(&t, 0, sizeof t);
    term_resize(&t, 56, 40);
    FEED("abcd");
    check(t.x == 4 && t.y == 0 && t.grid[0][3].ch == 'd', "terminal delays right-edge wrap");
    FEED("e\r\nf");
    check(t.y == 1 && t.grid[0][0].ch == 'e' && t.grid[1][0].ch == 'f',
          "terminal wraps and scrolls the bottom row");
    FEED("\033[1;3");
    FEED("2;44mab\033[0mZ");
    check(t.grid[1][1].fg == 10 && t.grid[1][2].bg == 4 && t.grid[1][3].fg == 7,
          "split terminal style and reset");
    FEED("\r\033[2G\033[Kx");
    check(t.grid[1][0].ch == 'f' && t.grid[1][1].ch == 'x' && t.grid[1][2].ch == ' ',
          "slopsh editor moves by column and clears the tail");
    FEED("\033[?25l\033]0;ignored\033\\\033[999999999;99999999H!");
    check(t.hidden && t.grid[1][3].ch == '!', "terminal clamps coordinates and ignores titles");
    FEED("\033[?25h\033[2J\033[H\033[;;;;;;;;;;;;;;;;mabc\bX");
    check(!t.hidden && t.grid[0][2].ch == 'X' && t.grid[1][3].ch == ' ',
          "terminal recovers from too many parameters");
    FEED("\r\nxy");
    term_resize(&t, 32, 24);
    check(t.rows == 1 && t.cols == 2 && t.grid[0][0].ch == 'x' && t.grid[0][1].ch == 'y',
          "terminal shrink keeps the cursor line");
    term_resize(&t, CLIENT_W, CLIENT_H);
    check(t.cols == 29 && t.rows == 10 && t.grid[0][2].ch == ' ' && t.grid[1][0].ch == ' ',
          "terminal grow clears previously clipped cells");
    for (unsigned i = 0; i < HISTORY+20; i++)
        FEED("\r\nH");
    term_scroll(&t, 1);
    check(t.retained == HISTORY && t.offset == 9 &&
          t.history[(t.head+HISTORY-t.offset)%HISTORY][0].ch == 'H',
          "bounded terminal history wraps and pages with a line of overlap");
    FEED("\r\nI");
    check(t.offset == 10 && t.grid[9][0].ch == 'I',
          "output while reading history preserves the visible position");
    term_scroll(&t, 0);
    term_scroll(&t, 0);
    check(!t.offset, "terminal Page Down stops at live output");
    FEED("\033[2J\033[H\xc5");
    check(!t.x, "terminal waits for a split UTF-8 character");
    FEED("\x81" "ódź🙂");
    check(t.x == 5 && t.grid[0][0].ch == 0x141 && t.grid[0][1].ch == 0xf3 &&
          t.grid[0][3].ch == 0x17a && t.grid[0][4].ch == '?',
          "terminal decodes Polish text and counts a four-byte fallback once");
    uint32_t pixels[24][20];
    struct gfx_surface screen = {(unsigned char *)pixels, 20, 24, 80, 32,
                                 {16,8}, {8,8}, {0,8}};
    term_draw(&t, &screen);
    check(pixels[4][4] == 0xdbeafe && pixels[4][6] == 0x101827 &&
          pixels[8][8] == 0xdbeafe, "terminal draws stroked L");
    FEED("\r\xe0\x80\xaf\xed\xa0\x80\xf4\x90\x80\x80\x80\xc4\033[31mA");
    check(t.x == 6 && t.grid[0][0].ch == '?' && t.grid[0][1].ch == '?' &&
          t.grid[0][2].ch == '?' && t.grid[0][3].ch == '?' && t.grid[0][4].ch == '?' &&
          t.grid[0][5].ch == 'A' && t.grid[0][5].fg == 1,
          "invalid UTF-8 cannot swallow the following style escape");
    FEED("\033[2J\033[H\033[0mZaz\u0307o\u0301łc\u0301 ge\u0328s\u0301la\u0328");
    check(t.x == 12 && t.grid[0][2].ch == u'ż' && t.grid[0][3].ch == u'ó' &&
          t.grid[0][5].ch == u'ć' && t.grid[0][8].ch == u'ę' &&
          t.grid[0][9].ch == u'ś' && t.grid[0][11].ch == u'ą',
          "decomposed Polish accents occupy the same twelve cells as Zażółć gęślą");
    FEED("\rA\u0300E\u0302n\u0303u\u0308A\u030ac\u0327Z\u0301");
    check(t.x == 7 && t.grid[0][0].ch == u'À' && t.grid[0][1].ch == u'Ê' &&
          t.grid[0][2].ch == u'ñ' && t.grid[0][3].ch == u'ü' &&
          t.grid[0][4].ch == u'Å' && t.grid[0][5].ch == u'ç' && t.grid[0][6].ch == u'Ź',
          "grave, circumflex, tilde, diaeresis, ring, cedilla and acute compose");
    FEED("\r\u0301x\u0301a\u0328\u0301");
    check(t.x == 5 && t.grid[0][0].ch == '?' && t.grid[0][1].ch == 'x' &&
          t.grid[0][2].ch == '?' && t.grid[0][3].ch == u'ą' && t.grid[0][4].ch == '?',
          "unattached, unsupported and stacked accents use a visible fallback");
    FEED("\rAe\b\u0301");
    check(t.grid[0][0].ch == 'A' && t.grid[0][1].ch == '?',
          "backspace prevents a stray mark from changing an earlier letter");
    memset(&t, 0, sizeof t);
    term_resize(&t, 80, 40);
    FEED("abc\033[1;32;44me\xcc");
    term_resize(&t, 56, 40);
    FEED("\x81");
    check(t.x == 4 && !t.y && !t.live[0].wrapped && t.grid[0][3].ch == u'é' &&
          t.grid[0][3].fg == 10 && t.grid[0][3].bg == 4,
          "split accent across resize preserves colour and pending wrap");
    FEED("f\r\nX");
    term_resize(&t, 80, 40);
    check(t.grid[0][3].ch == u'é' && t.grid[0][4].ch == 'f' && t.grid[1][0].ch == 'X',
          "composed margin character survives scrollback and reflow");
    FEED("\033[HabcZ");
    term_resize(&t, 56, 24);
    FEED("\u0301");
    check(!t.x && !t.y && t.retained && t.history[t.retained-1][3].ch == u'Ź' &&
          t.grid[0][0].ch == 'f', "resize can leave the accent base in the last history row");
    term_resize(&t, 80, 40);
    FEED("\rabcZ");
    term_resize(&t, 56, 40);
    FEED("\u0307");
    check(!t.x && t.y == 1 && t.grid[0][3].ch == u'Ż' && t.grid[1][0].ch == 'f',
          "resize can leave the accent base on the preceding live row");
    memset(&t, 0, sizeof t);
    term_resize(&t, 56, 40);
    FEED("a \033[32młbcdef\r\nXY");
    term_resize(&t, 104, 56);
    check(t.grid[0][2].ch == 0x142 && t.grid[0][2].fg == 2 &&
          t.grid[0][7].ch == 'f' && t.grid[1][0].ch == 'X' && t.y == 1 && t.x == 2,
          "widen joins soft wraps across history but preserves CRLF and colour");
    term_resize(&t, 32, 40);
    check(t.retained == 3 && t.grid[0][0].ch == 'e' && t.grid[1][1].ch == 'Y' &&
          t.x == 2 && t.y == 1, "narrow reflow preserves pending wrap");
    FEED("Z");
    term_resize(&t, 80, 56);
    check(t.grid[0][2].ch == 'Z' && t.x == 3 && !t.y,
          "writing past a resized margin appends without overwriting");
    FEED("\033[H\033[2J123456\r\n\r\nabcdef\033[3;3H");
    term_resize(&t, 44, 104);
    FEED("!");
    check(t.grid[2][0].ch == ' ' && t.grid[3][2].ch == '!' && t.grid[4][0].ch == 'd',
          "reflow preserves empty lines and an interior editing cursor");
    FEED("\033[2J\033[Habcdefg\r\nZ\033[3;1H\033[K");
    term_resize(&t, 80, 104);
    FEED("!");
    check(t.grid[1][0].ch == '!' && t.grid[2][0].ch == 'Z',
          "an erased continuation at the margin cannot overwrite the next hard line");
    term_resize(&t, MAX_W, MAX_H);
    for (unsigned i = 0; i < HISTORY+ROWS; i++)
        FEED("\r\n0123456789");
    term_scroll(&t, 1);
    term_resize(&t, 1, 1);
    check(t.cols == 1 && t.rows == 1 && t.retained == HISTORY && t.offset == HISTORY &&
          t.grid[0][0].ch == '9' && t.history[HISTORY-1][0].ch == '8',
          "one-cell resize bounds history and clamps an evicted scroll anchor");
#undef FEED
    uint32_t b;
    check(term_key(46, LEFT_CTRL, &b) == 1 && b == 3 && term_key(2, LEFT_SHIFT, &b) == 1 &&
          b == '!' && term_key(57, 0, &b) == 1 && b == ' ' &&
          term_key(105, 0, &b) == 3 && b == 0x445b1b &&
          term_key(111, 0, &b) == 4 && b == 0x7e335b1b && !term_key(60,0,&b),
          "terminal keyboard maps Ctrl-C, Shift, Space, Left and Delete but not F2");
    check(term_key(45, ALTGR, &b) == 2 && b == 0xbac5 &&
          term_key(44, ALTGR, &b) == 2 && b == 0xbcc5 &&
          term_key(38, ALTGR | RIGHT_SHIFT, &b) == 2 && b == 0x81c5 &&
          term_key(46, ALTGR | RIGHT_CTRL, &b) == 1 && b == 3,
          "AltGr distinguishes ź and ż, supports Shift and preserves Ctrl-C");
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        check(0, "terminal fixture");
        return;
    }
    struct peer p = {.fd=pair[0], .serial=1, .front_serial=1};
    struct message m;
    check(!channel_send(pair[1], (struct message){TERM_READY,1,0,0}) &&
          peer_dispatch(&p, NULL, 1) < 0, "ordinary client cannot request PTY reads");
    p.terminal = 1;
    check(!peer_key(&p, 30, 0) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == TERM_KEY && m.y == 'a' && m.x == 1 &&
          !channel_send(pair[1], (struct message){TERM_READY,1,0,0}) &&
          !peer_dispatch(&p, NULL, 1) && p.readable && p.waiting &&
          !channel_send(pair[1], (struct message){TERM_READY,1,0,0}) &&
          peer_dispatch(&p, NULL, 1) < 0, "one readiness notice may cross a key request");
    check(!close(pair[0]) && !close(pair[1]), "close terminal fixture");
}

static void test_surface(void)
{
    static uint32_t src[320*180], dst[358*182];
    struct gfx_surface a = {(unsigned char *)src,320,180,1280,32,{16,8},{8,8},{0,8}};
    struct gfx_surface b = {(unsigned char *)dst,356,182,358*4,32,{16,8},{8,8},{0,8}};
    unsigned phase = 0;
    demo_draw(&a, 0);
    memset(dst, 0xff, sizeof dst);
    int ok = !demo_frame(&b, (struct message){CONFIGURE,1,356,182}, &phase);
    for (unsigned y = 0; y < 182; y++)
        for (unsigned x = 0; x < 358; x++) {
            uint32_t expected = x >= 356 ? UINT32_MAX : 0x0b162b;
            if (x >= 16 && x < 339)
                expected = src[(y*180/182)*320+(x-16)*320/323];
            ok &= dst[y*358+x] == expected;
        }
    check(ok, "windowed bars match scaled framebuffer demo including gutters and padding");
    check(!demo_frame(&b, (struct message){ACTIVATE,2,0,0}, &phase) && phase == 1 &&
          !demo_frame(&b, (struct message){PRESS,3,339,110}, &phase) && phase == 1 &&
          !demo_frame(&b, (struct message){PRESS,4,338,181}, &phase) && phase == 7 &&
          demo_frame(&b, (struct message){PRESS,5,356,0}, &phase) < 0 && phase == 7,
          "bars Enter, gutter, final scaled pixel and invalid click");
    b.stride = 4;
    check(demo_frame(&b, (struct message){ACTIVATE,6,0,0}, &phase) < 0 && phase == 7,
          "short surface pitch rejected before input");
}

static void test_scanout(void)
{
    static uint32_t pages[2][641*480], reference[640*480];
    struct desktop d;
    if (desktop_init(&d, (struct plane){reference,640*480,640,480,640}, &default_session)) {
        check(0, "scanout desktop");
        return;
    }
    memset(pages, 0xff, sizeof pages);
    int ok = 1;
    for (unsigned i = 0; i < 32; i++) {
        int index = i & 1;
        struct plane dst = {pages[index],641*480,640,480,641};
        if (i%3 != 1) {
            d.x = (i*37)%640;
            d.y = (i*91)%480;
        }
        if (!(i%5))
            desktop_cycle(&d);
        if (i%3 != 2) {
            struct window w = d.scene.stack[2];
            w.image.pixels[40*w.image.stride+5+i] = 0xaa00+i;
            scene_damage(&d.scene, (struct region){w.x+5+(int)i,w.y+40,w.x+6+(int)i,w.y+41});
        }
        unsigned n = d.scene.pending;
        scene_render(&d.scene);
        size_t copied = desktop_scanout(&d, n, index, dst);
        if (i < 2)
            ok &= copied == 640*480;
        if (i == 8)
            ok &= copied < 1000;
        scene_damage(&d.scene, (struct region){0,0,640,480});
        desktop_present(&d);
        for (int y = 0; y < 480; y++)
            ok &= !memcmp(pages[index]+641*y, reference+640*y, 640*4) &&
                  pages[index][641*y+640] == UINT32_MAX;
    }
    check(ok, "32 alternating padded scanouts match full redraw including cursor and old damage");
    desktop_destroy(&d);

    int fds[2];
    if (pipe(fds)) {
        check(0, "flip event fixture");
        return;
    }
    struct kms k = {.fd=fds[0], .crtc=5, .pending=1, .serial=42};
    uint32_t words[8] = {2,32,41,0,0,0,0,5};
    check(write(fds[1], words, sizeof words) == sizeof words && kms_complete(&k) < 0 &&
          k.pending && !k.next, "stale flip event cannot free a busy page");
    words[2] = 42;
    words[7] = 6;
    check(write(fds[1], words, sizeof words) == sizeof words && kms_complete(&k) < 0 &&
          k.pending && !k.next, "wrong CRTC cannot advance scanout");
    words[7] = 5;
    check(write(fds[1], words, sizeof words) == sizeof words && !kms_complete(&k) &&
          !k.pending && k.next == 1 && kms_complete(&k) < 0,
          "matching completion advances exactly once");
    check(!close(fds[0]) && !close(fds[1]), "close flip fixtures");
}

static void edit(struct fields *f, unsigned code, unsigned mods)
{
    fields_event(f, (struct message){FIELD_KEY,1,code,mods});
}

static void test_fields(void)
{
    struct fields f = {0};
    uint16_t line[TEXT_LIMIT+1];
    check(!field_decode(line, "Łódź") && field_valid(line) && line[0] == 0x141 &&
          line[3] == 0x17a && !line[4], "field decodes Polish text as four cells");
    fields_set(&f, 0, line);
    edit(&f, 105, LEFT_SHIFT);
    edit(&f, 45, LEFT_CTRL);
    check(f.cursor[0] == 3 && !f.text.line[0][3] && f.clip[0] == 0x17a,
          "cut one selected cell without splitting UTF-8");
    edit(&f, 15, 0);
    edit(&f, 47, RIGHT_CTRL);
    edit(&f, 38, ALTGR);
    check(f.text.line[1][0] == 0x17a && f.text.line[1][1] == 0x142 &&
          f.cursor[1] == 2, "paste between fields and type AltGr+L");
    edit(&f, 102, LEFT_SHIFT);
    edit(&f, 46, LEFT_CTRL);
    edit(&f, 30, 0);
    check(f.text.line[1][0] == 'a' && !f.text.line[1][1] && f.clip[1] == 0x142,
          "Shift+Home selects both cells and typing replaces them");
    for (unsigned i = 1; i < TEXT_LIMIT; i++)
        edit(&f, 48, 0);
    static uint32_t pixels[CLIENT_H][CLIENT_W];
    struct gfx_surface surface = {(unsigned char *)pixels, CLIENT_W, CLIENT_H,
                                  sizeof pixels[0], 32, {16,8},{8,8},{0,8}};
    /* 356 px leaves 25 cells including the caret, starting at x=24. */
    edit(&f, 102, 0);
    edit(&f, 107, 0);
    fields_draw(&f, &surface);
    check(f.cursor[1] == 64 && f.start[1] == 40 && pixels[102][312] == 0x41e0b0,
          "End scrolls the full line to expose the caret in the last cell");
    fields_event(&f, (struct message){PRESS,1,60,106});
    check(f.cursor[1] == 43 && f.anchor[1] == 43,
          "click three cells into the scrolled line includes the hidden prefix");
    edit(&f, 102, 0);
    fields_draw(&f, &surface);
    check(!f.cursor[1] && !f.start[1] && pixels[102][24] == 0x41e0b0,
          "Home restores the first cell and caret");
    edit(&f, 107, 0);
    edit(&f, 105, LEFT_SHIFT);
    edit(&f, 47, LEFT_CTRL);
    check(f.cursor[1] == TEXT_LIMIT-1 && f.anchor[1] == TEXT_LIMIT &&
          f.text.line[1][TEXT_LIMIT-1] == 'b' && field_valid(f.text.line[1]),
          "oversize paste preserves text and selection");
    edit(&f, 111, 0);
    edit(&f, 14, 0);
    check(!f.text.line[1][TEXT_LIMIT-2] && field_valid(f.text.line[1]),
          "Delete and Backspace clear removed cells");
    check(field_decode(line, "a\nb") && field_decode(line, "\xc0\xaf") &&
          field_decode(line, "\xc5") && field_decode(line, "😀") &&
          field_decode(line, "01234567890123456789012345678901234567890123456789012345678901234"),
          "reject controls, malformed UTF-8, unsupported scalars and overlong text");
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) {
        check(0, "field channel");
        return;
    }
    struct message m = {FIELD_COMMIT,1,0,0};
    struct field_text result;
    check(!channel_write(pair[0], m, &f.text) &&
          !channel_receive(pair[1], &m, MSG_DONTWAIT, &result) &&
          !memcmp(&result, &f.text, sizeof result), "field commit carries both lines atomically");
    f.text.line[0][TEXT_LIMIT] = 'x';
    check(!channel_write(pair[0], m, &f.text) &&
          channel_receive(pair[1], &m, MSG_DONTWAIT, &result) < 0 &&
          channel_send(pair[0], m) < 0, "reject nonzero tail and missing field payload");
    struct desktop d = {0};
    d.scene.count = 2;
    d.scene.stack[1].id = 2;
    struct peer p = {.serial=1, .fields=1, .fd=pair[0], .owner=&d, .window=2};
    field_decode(p.text.line[1], "AŁódźZ");
    f.active = 1;
    f.anchor[1] = 5;
    f.cursor[1] = 1;
    p.selection = fields_selection(&f);
    check(!peer_key(&p, 46, LEFT_CTRL) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == FIELD_KEY && m.x == 46 && d.clipboard[0] == 0x141 &&
          d.clipboard[3] == 0x17a && !d.clipboard[4],
          "Ctrl+C publishes just the reverse selection in the focused window");
    check(fields_copy(&p.text, 2<<14, d.clipboard) < 0 &&
          fields_copy(&p.text, 10<<7, d.clipboard) < 0 &&
          fields_copy(&p.text, 1, d.clipboard) < 0 &&
          !fields_copy(&p.text, 0, d.clipboard) && d.clipboard[0] == 0x141,
          "bad offsets, unknown rows and empty selections cannot replace clipboard");
    p.waiting = 0;
    d.scene.stack[1].id = 1;
    check(!peer_key(&p, 47, LEFT_CTRL) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == FIELD_KEY && !m.x && !m.y,
          "a paste dispatched after focus loss carries neither text nor shortcut");
    p.waiting = 0;
    p.selection = (1<<14) | (1<<7);
    check(!peer_key(&p, 45, LEFT_CTRL) && !channel_read(pair[1], &m, MSG_DONTWAIT) &&
          m.op == FIELD_KEY && !m.x && !m.y && d.clipboard[0] == 0x141,
          "a cut dispatched after focus loss leaves the clipboard and selection alone");
    p.waiting = 0;
    p.window = 1;
    check(!peer_key(&p, 47, RIGHT_CTRL) && !channel_receive(pair[1], &m, MSG_DONTWAIT, &result) &&
          m.op == FIELD_PASTE && !memcmp(result.line[0], d.clipboard, sizeof d.clipboard) &&
          !result.line[1][0], "focused paste receives only the desktop clipboard");
    check(!close(pair[0]) && !close(pair[1]), "close field sockets");
}

static void test_pad(void)
{
    struct fields f = {0};
    struct pad p = {0};
    uint16_t text[TEXT_LIMIT+1];
    field_decode(text, "Łódź");
    fields_set(&f, 0, text);
    pad_event(&p, &f, (struct message){FIELD_KEY,1,105,0});
    pad_event(&p, &f, (struct message){ACTIVATE,2,0,0});
    check(p.count == 2 && p.row == 1 && p.dirty && p.lines[0][2] == 'd' &&
          !p.lines[0][3] && f.text.line[0][0] == 0x17a && f.text.line[1][0] == '2',
          "SlopPad splits Polish cells and publishes the new line number");
    pad_event(&p, &f, (struct message){FIELD_KEY,3,14,0});
    check(p.count == 1 && f.cursor[0] == 3 && !memcmp(f.text.line[0], text, sizeof text),
          "Backspace joins lines at the old boundary");
    pad_event(&p, &f, (struct message){FIELD_KEY,4,105,LEFT_SHIFT});
    pad_event(&p, &f, (struct message){ACTIVATE,5,0,0});
    check(!p.lines[0][2] && p.lines[1][0] == 0x17a,
          "Enter replaces selection with a newline");
    pad_event(&p, &f, (struct message){FIELD_KEY,6,103,0});
    pad_event(&p, &f, (struct message){FIELD_KEY,7,107,0});
    pad_event(&p, &f, (struct message){FIELD_KEY,8,111,0});
    check(p.count == 1 && p.lines[0][2] == 0x17a && !p.lines[0][3],
          "Delete at line end joins the following line");
    for (unsigned i = 0; i < PAD_LINES; i++)
        pad_event(&p, &f, (struct message){ACTIVATE,9,0,0});
    check(p.count == PAD_LINES && p.row == PAD_LINES-1 && p.status[0] &&
          p.lines[PAD_LINES-1][0] == 0x17a, "line limit preserves the note");
    for (unsigned i = 0; i < TEXT_LIMIT; i++)
        p.lines[p.row-1][i] = 'a';
    pad_event(&p, &f, (struct message){FIELD_KEY,10,14,0});
    check(p.count == PAD_LINES && f.text.line[0][0] == 0x17a &&
          !strcmp(p.status, "Line too long"), "oversize join preserves both lines");
    pad_event(&p, &f, (struct message){FIELD_KEY,11,103,0});
    p.status[0] = 0;
    p.dirty = 0;
    pad_event(&p, &f, (struct message){FIELD_KEY,12,48,0});
    check(!strcmp(p.status, "Line too long") && !p.dirty && !f.cursor[0],
          "SlopPad reports a rejected 65th cell");
    pad_event(&p, &f, (struct message){FIELD_KEY,13,106,LEFT_SHIFT});
    field_decode(f.clip, "ab");
    p.status[0] = 0;
    pad_event(&p, &f, (struct message){FIELD_KEY,14,47,LEFT_CTRL});
    check(!strcmp(p.status, "Line too long") && !p.dirty && f.cursor[0] == 1 &&
          !f.anchor[0], "SlopPad reports oversize paste and keeps selection");
}

static void test_pad_save(void)
{
    struct pad p = {0};
    struct fields f = {0};
    char dir[32], name[64];
    int pid = (int)getpid();
    if ((mkdir("build", 0700) && errno != EEXIST) ||
        snprintf(dir, sizeof dir, "build/pad-%d", pid) < 0 || mkdir(dir, 0700)) {
        check(0, "create private SlopPad test directory");
        return;
    }
    pad_event(&p, &f, (struct message){FIELD_KEY,1,30,0});
    struct sigaction ignore = {.sa_handler = SIG_IGN}, old;
    struct rlimit saved;
    struct stat st;
    int limited = !getrlimit(RLIMIT_FSIZE, &saved) && !sigaction(SIGXFSZ, &ignore, &old);
    if (limited) {
        struct rlimit small = saved;
        small.rlim_cur = 1;
        limited = !setrlimit(RLIMIT_FSIZE, &small);
        if (limited)
            pad_save(&p, dir);
        if (setrlimit(RLIMIT_FSIZE, &saved) || sigaction(SIGXFSZ, &old, NULL))
            limited = 0;
    }
    check(snprintf(name, sizeof name, "%s/pad-%d-1.txt", dir, pid) > 0 &&
          limited && p.dirty && !strcmp(p.status, "Save failed") &&
          stat(name, &st) < 0 && errno == ENOENT, "failed SlopPad write removes partial copy");
    for (unsigned i = 0; i < 110; i++)
        pad_save(&p, dir);
    check(!p.dirty && !strcmp(p.status, "No changes") && !stat(name, &st) && st.st_size == 2 &&
          snprintf(name, sizeof name, "%s/pad-%d-2.txt", dir, pid) > 0 &&
          stat(name, &st) < 0 && errno == ENOENT, "110 unchanged saves produce one copy");
    pad_event(&p, &f, (struct message){FIELD_KEY,2,48,0});
    pad_event(&p, &f, (struct message){FIELD_KEY,3,14,0});
    pad_save(&p, dir);
    check(!p.dirty && !strcmp(p.status, "No changes") && stat(name, &st) < 0 &&
          errno == ENOENT, "reverting an edit preserves the next save name");
    for (unsigned i = 1; i <= 100; i++) {
        pad_event(&p, &f, (struct message){ACTIVATE,2,0,0});
        pad_save(&p, dir);
    }
    check(p.dirty && !strcmp(p.status, "No free save names"), "SlopPad reports exhausted names");
    int ok = 1;
    for (unsigned i = 1; i <= 100; i++)
        if (snprintf(name, sizeof name, "%s/pad-%d-%u.txt", dir, pid, i) < 0 || unlink(name))
            ok = 0;
    check(ok && !rmdir(dir), "remove all 100 SlopPad copies");
}

static void test_files(void)
{
    struct session session;
    char *args[] = {"--control","1","slopui inspect","files"};
    check(!session_parse(&session, 4, args) && session.apps[0]->frame == files_frame,
          "SlopFiles is an eligible script target");
    uint16_t name[TEXT_LIMIT+1];
    check(!field_decode(name, "relative") && files_set(0, name) < 0 &&
          !field_decode(name, "/../") && files_set(0, name) < 0 &&
          !field_decode(name, "//") && files_set(0, name) < 0 &&
          !files_snapshot()->line[0][0], "invalid paths leave the initial view empty");
    int user[2], client[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, user) ||
        socketpair(AF_UNIX, SOCK_SEQPACKET, 0, client)) {
        check(0, "SlopFiles channels");
        return;
    }
    struct peer p = {.fd=client[0], .serial=1, .front_serial=1, .files=1};
    struct automation ui = {.fd=user[0], .writer=client[0], .target=&p, .expires=1000};
    field_decode(p.text.line[0], "/");
    struct field_text text = {0};
    struct message m;
    check(!channel_send(user[1], (struct message){UI_UP,1,1,100}) &&
          ui_step(&ui, POLLIN, 10) > 0 && !channel_read(user[1], &m, MSG_DONTWAIT) &&
          m.op == UI_DISABLED, "Up at root cannot dispatch to client");
    field_decode(text.line[0], "/etc");
    check(!channel_write(user[1], (struct message){UI_PATH,2,1,100}, &text) &&
          ui_step(&ui, POLLIN, 20) == 100 &&
          !channel_receive(client[1], &m, MSG_DONTWAIT, &text) &&
          m.op == FILES_PATH && m.x == 1 && m.y == 120 && text.line[0][1] == 'e',
          "directory request carries exact generation, path and deadline");
    p.front_serial = 2;
    p.waiting = 0;
    p.snapshot = 1;
    check(ui_step(&ui, 0, 30) > 0 && !channel_read(user[1], &m, MSG_DONTWAIT) &&
          m.op == UI_UNKNOWN, "wrong committed path cannot acknowledge navigation");
    check(!channel_write(user[1], (struct message){UI_SET_FIRST,3,2,100}, &text) &&
          ui_step(&ui, POLLIN, 40) > 0 && !channel_read(user[1], &m, MSG_DONTWAIT) &&
          m.op == UI_DENIED, "Text Fields selector cannot write into SlopFiles");
    check(!close(user[0]) && !close(user[1]) && !close(client[0]) && !close(client[1]),
          "close SlopFiles test sockets");
}

static int denied_get(struct automation *ui, int fd, char *id)
{
    int errors[2];
    if (pipe(errors))
        return 0;
    pid_t child = fork();
    if (!child) {
        char *args[] = {"slopui", "get", id, NULL};
        int error = dup2(errors[1], 2), control = dup2(fd, UI_FD);
        int status = error == 2 && control == UI_FD ? slopui_main(3, args) : 2;
        (void)close(error);
        (void)close(control);
        _exit(status);
    }
    struct pollfd request = {ui->fd, POLLIN, 0};
    int status;
    int ok = !close(errors[1]) && child > 0 && poll(&request, 1, 1500) == 1 &&
             ui_step(ui, POLLIN, 300) > 0;
    static const char expected[] = "slopui: denied\n";
    char output[sizeof expected];
    ok = child > 0 && waitpid(child, &status, 0) == child && ok &&
         WIFEXITED(status) && WEXITSTATUS(status) == 1 &&
         read(errors[0], output, sizeof output) == sizeof expected-1 &&
         !memcmp(output, expected, sizeof expected-1);
    return !close(errors[0]) && ok;
}

static void test_grants(void)
{
    struct session session;
    char *args[] = {"--control","2","slopui inspect","palette","counter"};
    check(!session_parse(&session, 5, args) && session.target == 2 &&
          session.invoke && session.apps[1] == app_find("counter"),
          "script grant selects a single counter instance by launch position");
    args[1] = "1";
    check(session_parse(&session, 5, args) < 0 && session.target == 2,
          "Palette has no scriptable controls");
    args[1] = "02";
    check(session_parse(&session, 5, args) < 0, "reject ambiguous instance syntax");

    int user[2], client[2], grant[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, user) ||
        socketpair(AF_UNIX, SOCK_SEQPACKET, 0, client) || pipe(grant)) {
        check(0, "grant test channels");
        return;
    }
    struct peer p = {.fd = client[0], .serial = 4, .front_serial = 4, .counter = 1};
    struct automation ui = {.fd = user[0], .writer = grant[1], .target = &p, .expires = 900};
    struct message m;
    check(!channel_send(user[1], (struct message){UI_PRESS,17,4,50}) &&
          ui_step(&ui, POLLIN, 100) == 50 &&
          !channel_read(client[1], &m, MSG_DONTWAIT) && m.op == INVOKE &&
          m.serial == 5 && m.x == 4 && m.y == 150 && p.waiting,
          "script action binds the visible revision and deadline");
    check(ui_step(&ui, 0, 149) == 1 && ui_step(&ui, 0, 150) == 750 &&
          !channel_read(user[1], &m, MSG_DONTWAIT) && m.op == UI_UNKNOWN && m.serial == 17 &&
          channel_read(client[1], &m, MSG_DONTWAIT) < 0,
          "timeout after dispatch reports unknown and never retries");
    check(!channel_send(user[1], (struct message){UI_PRESS,18,4,20}) &&
          ui_step(&ui, POLLIN, 160) == 20 && ui_step(&ui, 0, 180) == 720 &&
          !channel_read(user[1], &m, MSG_DONTWAIT) && m.op == UI_TIMEOUT && m.serial == 18 &&
          channel_read(client[1], &m, MSG_DONTWAIT) < 0,
          "timeout while client is busy never dispatches the second action");
    p.waiting = 0;
    p.front_serial = 5;
    p.snapshot = 1;
    check(!channel_send(user[1], (struct message){UI_EQUALS,19,1,100}) &&
          ui_step(&ui, POLLIN, 200) == 700 &&
          !channel_read(user[1], &m, MSG_DONTWAIT) && m.op == UI_DONE && m.serial == 19 &&
          m.x == 5 && m.y == 1, "wait observes a late commit without a second event");
    /* Abandon a wait without reading its timeout. Run the real CLI twice
     * on that same endpoint; a later press must be acknowledged exactly once. */
    check(!channel_send(user[1], (struct message){UI_EQUALS,21,2,10}) &&
          ui_step(&ui, POLLIN, 210) == 10 && ui_step(&ui, 0, 220) == 680,
          "leave an abandoned wait reply queued");
    pid_t child = fork();
    if (!child) {
        char *inspect[] = {"slopui", "inspect", NULL};
        char *press[] = {"slopui", "press", "counter/main/increment", "--generation", "5", NULL};
        int fd = dup2(user[1], UI_FD);
        if (fd < 0)
            _exit(2);
        int failed = slopui_main(2, inspect) || slopui_main(5, press);
        _exit(close(fd) || failed);
    }
    struct pollfd requests = {ui.fd, POLLIN, 0};
    int status;
    int ok = child > 0 && poll(&requests, 1, 1500) == 1 &&
             ui_step(&ui, POLLIN, 230) == 670 && poll(&requests, 1, 1500) == 1 &&
             ui_step(&ui, POLLIN, 240) > 0 && !channel_read(client[1], &m, MSG_DONTWAIT) &&
             m.op == INVOKE && m.serial == 6;
    if (ok) {
        p.waiting = 0;
        p.front_serial = 6;
        p.snapshot = 2;
        ok = ui_step(&ui, 0, 250) == 650;
    }
    check(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) &&
          !WEXITSTATUS(status) && ok, "inspect and press recover after abandoned wait");
    check(!channel_send(user[1], (struct message){UI_PRESS_PAUSE,22,6,100}) &&
          ui_step(&ui, POLLIN, 270) == 100 && !channel_read(client[1], &m, MSG_DONTWAIT) &&
          m.op == INVOKE_PAUSE && m.x == 6 && m.y == 370,
          "scripted pause carries its own operation, generation and deadline");
    p.front_serial = 7;
    p.waiting = 0;
    p.snapshot = 3;
    check(ui_step(&ui, 0, 275) > 0 && !channel_read(user[1], &m, MSG_DONTWAIT) &&
          m.op == UI_UNKNOWN, "an increment cannot acknowledge a scripted pause");
    p.snapshot |= COUNTER_PAUSED;
    check(!channel_send(user[1], (struct message){UI_PRESS_LANGUAGE,23,7,100}) &&
          ui_step(&ui, POLLIN, 280) == 100 && !channel_read(client[1], &m, MSG_DONTWAIT) &&
          m.op == INVOKE_LANGUAGE, "language remains scriptable while increment is disabled");
    p.front_serial = 8;
    p.waiting = 0;
    p.snapshot |= COUNTER_PL;
    check(ui_step(&ui, 0, 290) > 0 && !channel_read(user[1], &m, MSG_DONTWAIT) &&
          m.op == UI_DONE && m.y == (COUNTER_PL|COUNTER_PAUSED|3),
          "only the expected toggle snapshot acknowledges the click");
    check(denied_get(&ui, user[1], "fields/main/first"), "Counter denies field get on stderr");
    p = (struct peer){.fd = client[0], .fields = 1, .front_serial = 8, .serial = 8};
    check(denied_get(&ui, user[1], "counter/main/value"), "Fields denies counter get on stderr");
    struct field_text desired = {.line = {{'x'}}};
    struct pollfd pending = {client[1], POLLIN, 0};
    check(!channel_write(user[1], (struct message){UI_SET_FIRST,24,7,100}, &desired) &&
          ui_step(&ui, POLLIN, 310) > 0 &&
          !channel_read(user[1], &m, MSG_DONTWAIT) && m.op == UI_STALE &&
          m.serial == 24 && m.x == 8 && !p.waiting && !poll(&pending, 1, 0),
          "stale field SET reports current generation without dispatch");
    struct pollfd read_end = {grant[0], POLLIN, 0};
    check(!poll(&read_end, 1, 0) && ui_step(&ui, 0, 900) < 0 &&
          poll(&read_end, 1, 0) == 1 && (read_end.revents & POLLHUP) &&
          channel_send(user[1], (struct message){UI_INSPECT,20,0,100}) < 0,
          "grant expiration revokes the client pipe and script endpoint");
    ui_stop(&ui);
    check(!close(user[1]) && !close(client[0]) && !close(client[1]) && !close(grant[0]),
          "close grant fixtures");
}

static void test_apps(void)
{
    struct session session;
    char *names[] = {"palette", "counter", "palette"};
    char *live[] = {"--live", "terminal"};
    check(!session_parse(&session, 2, live) && session.apps[0] == app_find("terminal") &&
          !session.apps[1] && session.live, "Live desktop selects a single terminal");
    check(session_parse(&session, 1, live) < 0, "Live requires the terminal");
    check(!session_parse(&session, 0, NULL) && !session.live && session.apps[0] == app_find("counter") &&
          session.apps[1] == session.apps[0], "no app names starts two counters");
    check(!session_parse(&session, 1, names) && session.apps[0] == app_find("palette") &&
          !session.apps[1], "one explicit name starts only one app");
    check(!session_parse(&session, 2, names) && session.apps[0] == app_find("palette") &&
          session.apps[1] == app_find("counter"), "session preserves launch order");
    names[1] = "/bin/slopgfx";
    check(session_parse(&session, 3, names) < 0 && session_parse(&session, 2, names) < 0 &&
          !app_find("") && !app_find("Palette") && !app_find("counter ") &&
          session.apps[1] == app_find("counter"), "reject non-catalogue sessions atomically");

    static uint32_t pixels[500*300];
    struct gfx_surface s = {(unsigned char *)pixels, CLIENT_W, CLIENT_H, CLIENT_W*4,
                            32, {16,8}, {8,8}, {0,8}};
    unsigned state = 0;
    check(!palette_frame(&s, (struct message){PRESS,1,333,151}, &state) &&
          state == 5 && pixels[24*CLIENT_W+24] == 0xff88c2 &&
          !palette_frame(&s, (struct message){PRESS,2,64,151}, &state) && state == 5,
          "last swatch works and the gap between swatches is inert");
    unsigned value = 0;
    struct ui_button pause = counter_button(PAUSE, 0, CLIENT_W);
    struct ui_button resume = counter_button(PAUSE, COUNTER_PL|COUNTER_PAUSED, 500);
    struct ui_button disabled = counter_button(INCREMENT, COUNTER_PAUSED, CLIENT_W);
    check(counter_focus(COUNTER_ACTIONS, 0, 0) == PAUSE &&
          counter_focus(COUNTER_ACTIONS, 0, 1) == INCREMENT &&
          counter_focus(INCREMENT, 0, 0) == PAUSE &&
          counter_focus(PAUSE, 0, 1) == INCREMENT,
          "Tab and reverse Tab enter and wrap in visual order");
    check(counter_focus(LANGUAGE, COUNTER_PAUSED, 0) == PAUSE &&
          counter_focus(PAUSE, COUNTER_PAUSED, 1) == LANGUAGE,
          "keyboard navigation skips disabled buttons in both directions");
    ui_draw_button(&s, &pause);
    ui_focus_ring(&s, &pause);
    check(pixels[pause.y*CLIENT_W+pause.x] == 0xffffff &&
          pixels[(pause.y+2)*CLIENT_W+pause.x+2] == pause.background &&
          pixels[(pause.y+pause.height-1)*CLIENT_W+pause.x+pause.width-1] == 0xffffff,
          "keyboard focus ring stays inside button bounds");
    for (unsigned count = 0; count < 2; count++) {
        struct ui_button inc = counter_button(INCREMENT, count, CLIENT_W);
        ui_draw_button(&s, &inc);
        ui_focus_ring(&s, &inc);
        unsigned left = (inc.y+inc.height/2)*CLIENT_W+inc.x;
        const uint32_t dark = 0x0b162b;
        check(pixels[left] == dark && pixels[left+1] == dark &&
              pixels[left+2] == inc.background && pixels[left+inc.width-1] == dark &&
              pixels[inc.y*CLIENT_W+inc.x+4] == dark &&
              pixels[(inc.y+inc.height-1)*CLIENT_W+inc.x+4] == dark,
              count ? "dark Increment focus ring on green" : "dark Increment focus ring on blue");
    }
    check(!strcmp(pause.id, resume.id) && strcmp(pause.label, resume.label) &&
          ui_hit(&pause, pause.x, pause.y) && !ui_hit(&pause, pause.x+pause.width, pause.y) &&
          !ui_hit(&disabled, disabled.x, disabled.y),
          "button identity survives resize and translation; hit tests exclude disabled controls");
    check(!counter_frame(&s, (struct message){PRESS,1,200,70}, &value) &&
          !strcmp(counter_label(value), "+ Dodaj") &&
          !counter_frame(&s, (struct message){PRESS,2,40,120}, &value) &&
          !counter_frame(&s, (struct message){ACTIVATE,3,0,0}, &value) &&
          value == (COUNTER_PL|2), "translated increment shares click and Enter action");
    check(!counter_frame(&s, (struct message){PRESS,4,50,70}, &value) &&
          !counter_frame(&s, (struct message){PRESS,5,40,120}, &value) &&
          !counter_frame(&s, (struct message){ACTIVATE,6,0,0}, &value) &&
          value == (COUNTER_PL|COUNTER_PAUSED|2), "pause disables both input paths");
    value = COUNTER_VALUE | COUNTER_PL;
    check(!counter_frame(&s, (struct message){ACTIVATE,7,0,0}, &value) &&
          value == COUNTER_PL, "counter wraps without changing enabled state or language");
    s.width = 500;
    s.height = 300;
    s.stride = s.width*4;
    check(!palette_frame(&s, (struct message){CONFIGURE,3,500,300}, &state) &&
          pixels[24*500+24] == 0xff88c2 &&
          !palette_frame(&s, (struct message){ACTIVATE,4,0,0}, &state) &&
          !state && pixels[24*500+24] == 0xff8066,
          "palette selection survives resize and wraps on Enter");
}

static void click_at(struct desktop *d, int x, int y)
{
    desktop_mouse(d, 2, 0, x-d->x);
    desktop_mouse(d, 2, 1, y-d->y);
    desktop_mouse(d, 1, 272, 1);
    desktop_mouse(d, 0, 0, 0);
    desktop_mouse(d, 1, 272, 0);
    desktop_mouse(d, 0, 0, 0);
}

static void test_manager(void)
{
    static uint32_t pixels[640*480], frame[636*406];
    struct desktop d;
    if (desktop_init(&d, (struct plane){pixels,640*480,640,480,640}, &default_session)) {
        check(0, "window manager desktop");
        return;
    }
    struct scene initial = d.scene;
    void *layers = desktop_bench_layers(&d);
    struct window *stack = d.scene.stack;
    check(layers && d.scene.count == 9 && stack[0].id == WINDOWS+1 &&
          stack[0].image.pixels == initial.stack[0].image.pixels &&
          stack[0].image.width == 640 && stack[0].image.height == 480 &&
          stack[1].id == 1 && stack[8].id == 2, "benchmark preserves wallpaper and clients");
    int separate = d.scene.count == 9;
    for (unsigned i = 2; i+1 < d.scene.count; i++)
        separate &= stack[i].id > WINDOWS+1;
    check(separate, "benchmark layers use no desktop-owned IDs");
    d.scene = initial;
    free(layers);
    click_at(&d, 540, 232);
    check(desktop_focus(&d) == 1 && d.hidden[1].id == 2, "title minus minimises front client");
    click_at(&d, 220, 16);
    check(desktop_focus(&d) == 2 && !d.hidden[1].id, "task restores minimised window");
    desktop_toggle(&d);
    desktop_minimise(&d);
    desktop_present(&d);
    frame[0] = 0xff3344;
    check(!desktop_commit(&d, 2, frame, 636, 406) && !d.scene.pending &&
          desktop_focus(&d) == 1, "late resize commits offscreen without stealing focus");
    click_at(&d, 220, 16);
    desktop_present(&d);
    check(pixels[72*640+2] == 0xff3344 && d.restore[1].right,
          "restored maximised window shows retained client frame");
    click_at(&d, 220, 16);
    desktop_disconnect(&d, 2);
    check(!desktop_window(&d, 2) && !d.restore[1].right &&
          desktop_commit(&d, 2, frame, CLIENT_W, CLIENT_H) < 0,
          "hidden disconnect retires geometry and rejects stale commits");
    click_at(&d, 12, 12);
    desktop_present(&d);
    check(d.menu && pixels[80*640+8] == 0x087f85, "Apps opens above the scene");
    /* Sample one filled cell per 8x8 mask, in catalogue order. */
    static const struct {
        unsigned col, row;
        uint32_t colour;
    } samples[] = {
        {3, 1, 0x76ebce}, /* Counter */
        {2, 0, 0xf9a8d4}, /* Palette */
        {6, 0, 0xc4b5fd}, /* Color Bars */
        {1, 1, 0x93c5fd}, /* slopsh */
        {0, 0, 0xfda4af}, /* Text Fields */
        {1, 0, 0xfcd373}, /* SlopFiles */
        {1, 0, 0xbae6fd}, /* SlopPad */
    };
    _Static_assert(sizeof samples / sizeof samples[0] == APP_COUNT, "missing launcher sample");
    for (unsigned i = 0; i < APP_COUNT; i++) {
        unsigned x = 16 + 2*samples[i].col;
        unsigned y = 84 + 40*i + 2*samples[i].row;
        char label[64];
        int n = snprintf(label, sizeof label, "launcher icon colour: %s", catalogue[i].title);
        check(pixels[y*640+x] == samples[i].colour, n > 0 ? label : catalogue[i].title);
    }
    check(pixels[11*640+150] == 0x76ebce && pixels[86*640+22] == 0x76ebce,
          "compact task and launcher share the Counter plus");
    check(pixels[284*640+18] == 0xfcd373 && pixels[324*640+18] == 0xbae6fd &&
          pixels[290*640+18] == 0x14233b && pixels[328*640+20] == 0x14233b,
          "folder and note silhouettes preserve their negative space");
    click_at(&d, 48, 120);
    check(!d.menu && d.action == 2 && !d.pressed && !d.grab,
          "launcher chooses Palette without click-through");
    d.action = 0;
    for (unsigned id = 2; id <= WINDOWS; id++)
        check(!desktop_open(&d, id, app_find("palette"), CASCADE) &&
              desktop_focus(&d) == id, "fresh instance joins the stack");
    check(desktop_open(&d, WINDOWS+1, app_find("palette"), CASCADE) < 0 &&
          desktop_open(&d, 2, app_find("counter"), CASCADE) < 0 &&
          d.scene.count == WINDOWS+1, "capacity and live slots are protected");
    panel_key(&d, 59);
    panel_key(&d, 28);
    check(d.menu && !d.action, "launcher refuses extra windows at capacity");
    panel_key(&d, 1);
    desktop_grant(&d, 1, 1);
    click_at(&d, 610, 12);
    check(d.hidden[WINDOWS-1].id == WINDOWS, "last task fits beside grant at 640 pixels");
    desktop_cycle(&d);
    check(desktop_focus(&d) == 1, "cycle skips minimised clients");
    for (unsigned id = 1; id <= WINDOWS; id++)
        desktop_disconnect(&d, id);
    check(!desktop_focus(&d) && d.scene.count == 1, "wallpaper survives all client exits");
    desktop_present(&d);
    check(pixels[390*640+560] == 0xffdfaa && pixels[415*640+560] == 0x47568e &&
          pixels[430*640+560] == 0x243b66 && pixels[479*640+560] == 0x10213e,
          "retained sunset and three ridges reappear after all windows close");
    panel_key(&d, 59);
    panel_key(&d, 103);
    panel_key(&d, 28);
    check(d.action == MENU_EXIT && !d.menu, "system menu wraps to exit");
    desktop_destroy(&d);
}

static void test_desktop(void)
{
    static uint32_t pixels[641*480];
    struct desktop d;
    if (desktop_init(&d, (struct plane){pixels,641*480,640,480,641}, &default_session) < 0) {
        check(0, "desktop allocation");
        return;
    }
    desktop_present(&d);
    desktop_mouse(&d, 1, 272, 1);
    desktop_mouse(&d, 0, 0, 0);
    desktop_mouse(&d, 2, 0, -60);
    check(d.grab && d.x == 320, "title capture waits for complete motion report");
    desktop_mouse(&d, 0, 0, 0);
    desktop_present(&d);
    check(d.x == 260 && d.scene.stack[2].x == 210 &&
          pixels[240*641+320] == d.scene.output.pixels[240*640+320] &&
          pixels[240*641+320] != 0x020817, "drag restores old pointer");
    desktop_mouse(&d, 0, 3, 0);
    desktop_mouse(&d, 2, 0, 100);
    desktop_mouse(&d, 0, 0, 0);
    check(!d.grab && d.x == 260, "dropped report cancels capture and discards tail");
    desktop_mouse(&d, 2, 0, INT32_MAX);
    desktop_mouse(&d, 2, 1, INT32_MAX);
    desktop_mouse(&d, 0, 0, 0);
    desktop_present(&d);
    check(d.x == 639 && d.y == 479 && !pixels[641*480-1] &&
          d.scene.stack[2].x == 210, "cursor clips at bottom right without moving window");
    desktop_mouse(&d, 2, 0, -600);
    desktop_mouse(&d, 2, 1, -400);
    desktop_mouse(&d, 1, 272, 1);
    desktop_mouse(&d, 0, 0, 0);
    desktop_mouse(&d, 1, 272, 0);
    desktop_mouse(&d, 0, 0, 0);
    check(d.scene.stack[2].id == 1 && !d.grab, "raise rear window and release");
    desktop_toggle(&d);
    check(d.resize_id == 1 && d.resize_w == 636 && d.resize_h == 406 &&
          d.scene.stack[2].x == 10 && d.scene.stack[2].y == 70 &&
          d.scene.stack[2].image.width == 360,
          "maximise waits for commit without moving retained frame");
    static uint32_t frame[636*406];
    check(!desktop_commit(&d, 1, frame, 636, 406) &&
          d.scene.stack[2].x == 0 && d.scene.stack[2].y == 36 &&
          d.scene.stack[2].image.width == 640 && d.scene.stack[2].image.height == 444,
          "maximise covers work area only");
    desktop_mouse(&d, 2, 1, -30);
    desktop_mouse(&d, 1, 272, 1);
    desktop_mouse(&d, 0, 0, 0);
    check(!d.grab, "maximised title does not start drag");
    desktop_mouse(&d, 1, 272, 0);
    desktop_mouse(&d, 0, 0, 0);
    desktop_cycle(&d);
    desktop_toggle(&d);
    check(d.resize_id == 2 && !desktop_commit(&d, 2, frame, 636, 406),
          "second window maximises independently");
    desktop_cycle(&d);
    desktop_toggle(&d);
    check(d.resize_id == 1 && d.resize_w == CLIENT_W && d.resize_h == CLIENT_H &&
          !desktop_commit(&d, 1, frame, CLIENT_W, CLIENT_H) &&
          d.scene.stack[2].x == 10 && d.scene.stack[2].y == 70,
          "restore geometry follows client through focus changes");
    desktop_cycle(&d);
    desktop_toggle(&d);
    check(!desktop_commit(&d, 2, frame, CLIENT_W, CLIENT_H) &&
          d.scene.stack[2].x == 210 && d.scene.stack[2].y == 222,
          "restore remembers dragged position of second client");
    desktop_destroy(&d);
}

/* Host-only bridge fixture. Each record updates one rectangle of the front
 * window. Return a real desktop hit-test and the composed interior. */
static int transfer(int output, void *data, size_t size)
{
    unsigned char *p = data;
    while (size) {
        ssize_t n = output ? write(1, p, size) : read(0, p, size);
        if (n <= 0)
            return -1;
        size -= (size_t)n;
        p += n;
    }
    return 0;
}

static int window_fixture(void)
{
    static uint32_t screen[640*480], pixels[CLIENT_W*CLIENT_H];
    struct desktop d;
    if (desktop_init(&d, (struct plane){screen,640*480,640,480,640}, &default_session))
        return 1;
    struct window w = d.scene.stack[2];
    int result = 1;
    for (;;) {
        uint32_t r[4];
        if (transfer(0, r, sizeof r))
            break;
        unsigned x = r[0], y = r[1], width = r[2], height = r[3];
        if (!(x | y | width | height)) {
            desktop_disconnect(&d, 2);
            desktop_present(&d);
            result = desktop_focus(&d) != 1;
            break;
        }
        if (!width || !height || x >= CLIENT_W || y >= CLIENT_H ||
            width > CLIENT_W-x || height > CLIENT_H-y)
            break;
        for (unsigned i = 0; i < height; i++)
            if (transfer(0, pixels+(y+i)*CLIENT_W+x, width*4))
                goto done;
        if (desktop_commit(&d, 2, pixels, CLIENT_W, CLIENT_H))
            break;
        desktop_mouse(&d, 2, 0, w.x+2+17-d.x);
        desktop_mouse(&d, 2, 1, w.y+36+23-d.y);
        desktop_mouse(&d, 1, 272, 1);
        desktop_mouse(&d, 0, 0, 0);
        desktop_present(&d);
        uint32_t hit[] = {d.local_x, d.local_y};
        if (d.pressed != 2 || transfer(1, hit, sizeof hit))
            break;
        for (int i = 0; i < CLIENT_H; i++)
            if (transfer(1, d.scene.output.pixels+(w.y+36+i)*640+w.x+2, CLIENT_W*4))
                goto done;
    }
done:
    desktop_destroy(&d);
    return result;
}

/* Host-only bridge for gfx-png.py. Return 1 only for a decoder rejection. */
static int decoder_fixture(int png)
{
    /* Each fixture runs in a fresh process. End the input at a guard page
     * so a truncated stored block cannot read into spare buffer space. */
    enum { PAGE = 4096, CAP = 98 * PAGE };
    static _Alignas(PAGE) unsigned char storage[CAP + PAGE];
    static unsigned char output[65537];
    uint32_t header[2];
    if (transfer(0, header, sizeof header) || header[0] > 400000 ||
        header[1] >= sizeof output || mprotect(storage + CAP, PAGE, PROT_NONE))
        return 2;
    unsigned char *input = storage + CAP - header[0];
    if (transfer(0, input, header[0]))
        return 2;
    if (png) {
        struct gfx_image image;
        if (gfx_image_parse_png(input, header[0], 255, &image, NULL, 0))
            return 1;
        int failed = transfer(1, image.rgb, image.length);
        gfx_image_free(&image);
        return failed ? 2 : 0;
    }
    size_t size = header[1];
    output[size] = 0xa5;
    int rejected = gfx_inflate(input, header[0], output, size);
    if (output[size] != 0xa5)
        return 2;
    if (rejected)
        return 1;
    return transfer(1, output, size) ? 2 : 0;
}

static unsigned number(const char *text)
{
    unsigned value = 0;
    while (*text >= '0' && *text <= '9')
        value = value*10 + (unsigned)(*text++ - '0');
    return value;
}

/* For login.py: print what login_check concludes about PROGRAM. Descriptor 0 stands
 * for the supervisor's pipe. */
static int login_fixture(const char *program, int timeout_ms)
{
    char password[129] = "secret";
    struct login_check c;
    struct identity id;
    int failed = login_check(&c, program, timeout_ms, 0, "alice", password,
                             sizeof password, &id);
    int wiped = 1;
    for (size_t i = 0; i < sizeof password; i++)
        wiped &= !password[i];
    int denied = !failed && !id.uid && !id.gid;
    failed = failed || login_check_end(&c, denied);
    (void)printf("%s ", wiped ? "wiped" : "kept");
    if (failed || denied)
        (void)puts(failed ? "failed" : "denied");
    else
        (void)printf("%u %u\n", id.uid, id.gid);
    return 0;
}

static int path_fixture(const char *home, const char *uid, const char *size)
{
    char out[4200];
    size_t room = size ? number(size) : sizeof out;
    return room > sizeof out ||
           terminal_path(home, number(uid), out, room) ||
           fputs(out, stdout) < 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "--login"))
        return login_fixture(argv[2], (int)number(argv[3]));
    if ((argc == 4 || argc == 5) && !strcmp(argv[1], "--path"))
        return path_fixture(argv[2], argv[3], argv[4]);
    if (argc == 2 && !strcmp(argv[1], "--png"))
        return decoder_fixture(1);
    if (argc == 2 && !strcmp(argv[1], "--inflate"))
        return decoder_fixture(0);
    if (argc == 2 && !strcmp(argv[1], "--window"))
        return window_fixture();
    if (argc == 2 && !strcmp(argv[1], "--files")) {
        test_directories(check);
        return failures != 0;
    }
    test_channel();
    test_input_recovery();
    test_apps();
    test_grants();
    test_fields();
    test_files();
    test_pad();
    test_pad_save();
    test_scanout();
    test_surface();
    test_terminal_font();
    test_terminal();
    test_resize();
    check(lifecycle_fuzz(), "128 display lifetimes: resize, focus, invalid commits and exit");
    test_desktop();
    test_manager();
    test_scene();
    test_colors_and_fill();
    test_ppm();
    test_bmp();
    test_png();
    test_blit();
    test_image_scaling();
    test_viewer();
    test_font();
    test_hold();
    test_fuzz();

    if (failures != 0) {
        (void)fprintf(stderr, "slopgfx-test: FAIL (%d of %d checks)\n", failures,
                      checks);
        return 1;
    }
    (void)printf("slopgfx-test: PASS (%d checks)\n", checks);
    return 0;
}
