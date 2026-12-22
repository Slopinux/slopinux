/* Bounded image reader, P6 PPM decoder and RGB blit for slopgfx. */

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "image.h"

static void set_error(char *error, size_t size, const char *format, ...)
{
    va_list ap;

    if (error == NULL || size == 0)
        return;
    va_start(ap, format);
    (void)vsnprintf(error, size, format, ap);
    va_end(ap);
}

static int is_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
           c == '\v';
}

/* PPM comments run from '#' to the end of the line and may appear wherever header
 * whitespace is allowed. */
static int skip_header_space(const unsigned char *data, size_t length, size_t *pos,
                             int required, char *error, size_t error_size)
{
    int saw_space = 0;

    for (;;) {
        if (*pos < length && is_space(data[*pos])) {
            saw_space = 1;
            (*pos)++;
        } else if (*pos < length && data[*pos] == '#') {
            saw_space = 1;
            while (*pos < length && data[*pos] != '\n')
                (*pos)++;
        } else {
            break;
        }
    }
    if (required && !saw_space) {
        set_error(error, error_size, "missing whitespace after a header field");
        return -1;
    }
    return 0;
}

static int parse_number(const unsigned char *data, size_t length, size_t *pos,
                        unsigned int *value)
{
    unsigned long long number = 0;
    size_t start = *pos;

    while (*pos < length && data[*pos] >= '0' && data[*pos] <= '9') {
        unsigned int digit = (unsigned int)(data[*pos] - '0');

        if (number > (0xffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10 + digit;
        (*pos)++;
    }
    if (*pos == start)
        return -1;
    *value = (unsigned int)number;
    return 0;
}

int gfx_image_parse_ppm(const unsigned char *data, size_t length,
                        struct gfx_image *image, char *error, size_t error_size)
{
    size_t pos = 0;
    unsigned int width;
    unsigned int height;
    unsigned int maxval;
    size_t pixels;
    size_t needed;
    unsigned char *rgb = NULL;
    size_t i;

    if (image == NULL || data == NULL) {
        set_error(error, error_size, "missing image buffer");
        return -1;
    }
    memset(image, 0, sizeof *image);
    if (pos + 2 > length || data[pos] != 'P' || data[pos + 1] != '6') {
        set_error(error, error_size, "not a P6 PPM image");
        return -1;
    }
    pos += 2;
    if (skip_header_space(data, length, &pos, 1, error, error_size) != 0 ||
        parse_number(data, length, &pos, &width) != 0 ||
        skip_header_space(data, length, &pos, 1, error, error_size) != 0 ||
        parse_number(data, length, &pos, &height) != 0 ||
        skip_header_space(data, length, &pos, 1, error, error_size) != 0 ||
        parse_number(data, length, &pos, &maxval) != 0) {
        set_error(error, error_size, "malformed PPM header");
        return -1;
    }
    if (width == 0 || height == 0 || width > GFX_IMAGE_MAX_PIXELS ||
        height > GFX_IMAGE_MAX_PIXELS ||
        (unsigned long long)width * height > GFX_IMAGE_MAX_PIXELS) {
        set_error(error, error_size, "PPM dimensions out of range");
        return -1;
    }
    if (maxval == 0 || maxval > 255) {
        set_error(error, error_size, "PPM maxval must be 1..255");
        return -1;
    }
    if (pos >= length || !is_space(data[pos])) {
        set_error(error, error_size, "missing whitespace before PPM pixels");
        return -1;
    }
    /* The PPM spec allows exactly one whitespace character after maxval. */
    pos++;

    pixels = (size_t)width * height;
    needed = pixels * 3;
    if (needed > length - pos) {
        set_error(error, error_size, "truncated PPM pixel data");
        return -1;
    }
    rgb = malloc(needed);
    if (rgb == NULL) {
        set_error(error, error_size, "out of memory for %ux%u PPM", width, height);
        return -1;
    }
    if (maxval == 255) {
        memcpy(rgb, data + pos, needed);
    } else {
        for (i = 0; i < needed; i++) {
            unsigned int sample = data[pos + i];

            if (sample > maxval) {
                free(rgb);
                set_error(error, error_size,
                          "PPM sample exceeds maxval at byte %zu", i);
                return -1;
            }
            rgb[i] = (unsigned char)((sample * 255U + maxval / 2U) / maxval);
        }
    }
    pos += needed;
    while (pos < length && is_space(data[pos]))
        pos++;
    if (pos != length) {
        free(rgb);
        set_error(error, error_size, "trailing data after PPM pixels");
        return -1;
    }
    image->width = width;
    image->height = height;
    image->rgb = rgb;
    image->length = needed;
    return 0;
}

int gfx_image_load(const char *path, unsigned background, struct gfx_image *image,
                   char *error, size_t error_size)
{
    struct stat st;
    unsigned char *data;
    size_t length;
    size_t done = 0;
    int fd;
    int result = -1;

    if (path == NULL || image == NULL) {
        set_error(error, error_size, "missing path or image");
        return -1;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        set_error(error, error_size, "%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        (unsigned long long)st.st_size > GFX_IMAGE_MAX_BYTES) {
        set_error(error, error_size, "%s: not a bounded regular file", path);
        goto fail;
    }
    length = (size_t)st.st_size;
    data = malloc(length);
    if (data == NULL) {
        set_error(error, error_size, "%s: out of memory", path);
        goto fail;
    }
    while (done < length) {
        ssize_t n = read(fd, data + done, length - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            set_error(error, error_size, "%s: read: %s", path, strerror(errno));
            free(data);
            goto fail;
        }
        if (n == 0) {
            set_error(error, error_size, "%s: truncated file", path);
            free(data);
            goto fail;
        }
        done += (size_t)n;
    }
    if (length >= 8 && !memcmp(data, "\211PNG\r\n\032\n", 8)) {
        result = gfx_image_parse_png(data, length, background, image, error, error_size);
    } else if (length >= 2 && data[0] == 'B' && data[1] == 'M') {
        result = gfx_image_parse_bmp(data, length, background, image, error, error_size);
    } else if (length >= 2 && data[0] == 'P' && data[1] == '6') {
        result = gfx_image_parse_ppm(data, length, image, error, error_size);
        if (!result)
            image->background = background;
    } else {
        set_error(error, error_size, "expected a P6 PPM, PNG or BMP image");
    }
    free(data);
fail:
    (void)close(fd);
    return result;
}

void gfx_image_free(struct gfx_image *image)
{
    if (image == NULL)
        return;
    free(image->rgb);
    memset(image, 0, sizeof *image);
}

static int drawable(const struct gfx_surface *s, const struct gfx_image *image)
{
    return s && s->pixels && !((uintptr_t)s->pixels % 4) && s->width && s->height &&
           s->bits_per_pixel == 32 && !(s->stride % 4) && s->width <= s->stride/4 &&
           image && image->rgb && image->width && image->height &&
           image->width <= GFX_IMAGE_MAX_PIXELS/image->height &&
           image->length >= (size_t)image->width * image->height * 3;
}

static void blit(struct gfx_surface *surface, const struct gfx_image *image,
                 struct image_rect dest, unsigned pan_x, unsigned pan_y)
{
    unsigned width = dest.width, height = dest.height;
    if (dest.x >= surface->width || dest.y >= surface->height)
        return;
    if (width > surface->width - dest.x)
        width = surface->width - dest.x;
    if (height > surface->height - dest.y)
        height = surface->height - dest.y;
    /* Sample pixel centres relative to the original, unclipped rectangle.
     * The decoder caps each source dimension at 2^24, so products fit u64. */
    for (unsigned row = 0; row < height; row++) {
        size_t sy = ((uint64_t)(row+pan_y) * image->height + image->height/2) / dest.height;
        const unsigned char *source = image->rgb + sy * image->width * 3;
        unsigned *target = (unsigned *)(surface->pixels +
                            (size_t)(dest.y + row) * surface->stride) + dest.x;
        for (unsigned col = 0; col < width; col++) {
            size_t sx = ((uint64_t)(col+pan_x) * image->width + image->width/2) / dest.width;
            const unsigned char *p = source + sx*3;
            target[col] = gfx_pack(surface, (p[0] << 16) | (p[1] << 8) | p[2]);
        }
    }
}

void gfx_blit_rgb(struct gfx_surface *surface, const struct gfx_image *image,
                  unsigned int x, unsigned int y)
{
    if (drawable(surface, image))
        blit(surface, image, (struct image_rect){x, y, image->width, image->height}, 0, 0);
}

static struct image_rect centred(const struct gfx_surface *s, unsigned w, unsigned h)
{
    return (struct image_rect){w < s->width ? (s->width-w)/2 : 0,
                               h < s->height ? (s->height-h)/2 : 0, w, h};
}

struct image_rect gfx_image_rect(const struct gfx_surface *s, const struct gfx_image *image,
                                 unsigned scale)
{
    if (!drawable(s, image) || scale > 16)
        return (struct image_rect){0};
    unsigned w = image->width * scale, h = image->height * scale;
    if (!scale) {
        uint64_t by_width = (uint64_t)s->width * image->height;
        uint64_t by_height = (uint64_t)s->height * image->width;
        if (by_width <= by_height) {
            w = s->width;
            h = by_width / image->width;
        } else {
            h = s->height;
            w = by_height / image->height;
        }
        if (!w) w = 1;
        if (!h) h = 1;
    }
    return centred(s, w, h);
}

unsigned gfx_image_margins(const struct gfx_surface *s, unsigned width, unsigned height,
                           struct image_rect out[4])
{
    struct image_rect d = centred(s, width, height);
    unsigned right = width < s->width ? d.x + width : s->width;
    unsigned bottom = height < s->height ? d.y + height : s->height;
    unsigned n = 0;
    /* Top and bottom own the corners. Limit the sides to visible rows. */
    if (d.y)
        out[n++] = (struct image_rect){0, 0, s->width, d.y};
    if (bottom < s->height)
        out[n++] = (struct image_rect){0, bottom, s->width, s->height-bottom};
    if (d.x && bottom > d.y)
        out[n++] = (struct image_rect){0, d.y, d.x, bottom-d.y};
    if (right < s->width && bottom > d.y)
        out[n++] = (struct image_rect){right, d.y, s->width-right, bottom-d.y};
    return n;
}

int gfx_image_crop(struct gfx_surface *s, const struct gfx_image *image,
                   unsigned width, unsigned height, unsigned pan_x, unsigned pan_y)
{
    if (!drawable(s, image) || !width || !height ||
        pan_x > (width > s->width ? width-s->width : 0) ||
        pan_y > (height > s->height ? height-s->height : 0))
        return -1;
    struct image_rect margins[4];
    unsigned count = gfx_image_margins(s, width, height, margins);
    unsigned color = gfx_pack(s, image->background);
    for (unsigned i = 0; i < count; i++) {
        struct image_rect r = margins[i];
        gfx_fill_rect(s, r.x, r.y, r.width, r.height, color);
    }
    blit(s, image, centred(s, width, height), pan_x, pan_y);
    return 0;
}

struct image_rect gfx_draw_image(struct gfx_surface *s, const struct gfx_image *image,
                                 unsigned scale)
{
    struct image_rect dest = gfx_image_rect(s, image, scale);
    if (dest.width && gfx_image_crop(s, image, dest.width, dest.height, 0, 0))
        return (struct image_rect){0};
    return dest;
}
