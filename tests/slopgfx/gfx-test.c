/* Host tests for the slopgfx colour packing, drawing, PPM decoding and clipping. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "image.h"

static int failures;
static int checks;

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

static unsigned int fuzz_next(unsigned int *state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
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

            if (operation == 0 && length > 0)
                buffer[fuzz_next(&state) % length] ^= (unsigned char)fuzz_next(&state);
            else if (operation == 1 && length > 0)
                length = fuzz_next(&state) % (length + 1);
            else if (operation == 2 && length < sizeof buffer)
                buffer[length++] = (unsigned char)fuzz_next(&state);
            else if (operation == 3 && length > 0)
                buffer[length - 1] = (unsigned char)fuzz_next(&state);
        }
        {
            /* Parse an exactly sized copy so an over-read cannot stay inside the
             * 128-byte scratch buffer unnoticed. */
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

int main(void)
{
    test_colors_and_fill();
    test_ppm();
    test_blit();
    test_fuzz();

    if (failures != 0) {
        (void)fprintf(stderr, "slopgfx-test: FAIL (%d of %d checks)\n", failures,
                      checks);
        return 1;
    }
    (void)printf("slopgfx-test: PASS (%d checks)\n", checks);
    return 0;
}
