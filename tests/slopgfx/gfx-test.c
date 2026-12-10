/* Host tests for the slopgfx colour packing and rectangle clipping. */

#include <stdio.h>
#include <string.h>

#include "gfx.h"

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

int main(void)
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

    if (failures != 0) {
        (void)fprintf(stderr, "slopgfx-test: FAIL (%d of %d checks)\n", failures,
                      checks);
        return 1;
    }
    (void)printf("slopgfx-test: PASS (%d checks)\n", checks);
    return 0;
}
