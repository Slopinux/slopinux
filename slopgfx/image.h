#ifndef SLOPGFX_IMAGE_H
#define SLOPGFX_IMAGE_H

#include <stddef.h>

#include "gfx.h"

/* Top-down 8-bit RGB. Alpha is resolved against background during decode. */
struct gfx_image {
    unsigned int width;
    unsigned int height;
    unsigned char *rgb;
    size_t length;
    unsigned background;
};

/* 16 million pixels (48 MiB of RGB data) is the first-version bound. */
#define GFX_IMAGE_MAX_PIXELS (16U * 1024U * 1024U)
#define GFX_IMAGE_MAX_BYTES  (64U * 1024U * 1024U)

/* Parse a complete P6 PPM image; returns 0 or -1 with a reason in `error`. */
int gfx_image_parse_ppm(const unsigned char *data, size_t length,
                        struct gfx_image *image, char *error, size_t error_size);

int gfx_image_parse_bmp(const unsigned char *data, size_t length, unsigned background,
                        struct gfx_image *image, char *error, size_t error_size);

/* Compacts IDAT chunks into the caller's mutable file buffer. */
int gfx_image_parse_png(unsigned char *data, size_t length, unsigned background,
                        struct gfx_image *image, char *error, size_t error_size);

/* Detect P6 PPM, PNG or BMP by signature. Background is 0xRRGGBB. */
int gfx_image_load(const char *path, unsigned background, struct gfx_image *image,
                   char *error, size_t error_size);

void gfx_image_free(struct gfx_image *image);

/* Copy an RGB bitmap to the surface at (x, y), clipping at the screen edges. */
void gfx_blit_rgb(struct gfx_surface *surface, const struct gfx_image *image,
                  unsigned int x, unsigned int y);

struct image_rect { unsigned x, y, width, height; };

/* Nonempty background strips around a centred, possibly oversized image. */
unsigned gfx_image_margins(const struct gfx_surface *s, unsigned width, unsigned height,
                           struct image_rect out[4]);
struct image_rect gfx_image_rect(const struct gfx_surface *s,
                                 const struct gfx_image *image, unsigned scale);
/* Pan offsets are measured in scaled pixels. Centre axes that fit. */
int gfx_image_crop(struct gfx_surface *s, const struct gfx_image *image,
                   unsigned width, unsigned height, unsigned pan_x, unsigned pan_y);

/* Draw with background margins. Zero means fit, 1..16 integer
 * zoom. Return the destination before clipping, or an empty rect on error. */
struct image_rect gfx_draw_image(struct gfx_surface *surface,
                                 const struct gfx_image *image, unsigned scale);

#endif
