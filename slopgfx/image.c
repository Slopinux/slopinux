/* Bounded P6 PPM reader and RGB blit for slopgfx (display phase G2). */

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
    skip_header_space(data, length, &pos, 0, error, error_size);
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
    /* Consume exactly one separator; CRLF is one line ending for a PPM header. */
    if (data[pos] == '\r' && pos + 1 < length && data[pos + 1] == '\n')
        pos += 2;
    else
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

int gfx_image_load_ppm(const char *path, struct gfx_image *image, char *error,
                       size_t error_size)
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
    result = gfx_image_parse_ppm(data, length, image, error, error_size);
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

void gfx_blit_rgb(struct gfx_surface *surface, const struct gfx_image *image,
                  unsigned int x, unsigned int y)
{
    unsigned int width;
    unsigned int height;
    unsigned int row;

    if (surface == NULL || image == NULL || image->rgb == NULL ||
        surface->bits_per_pixel != 32 || x >= surface->width ||
        y >= surface->height)
        return;
    width = image->width;
    height = image->height;
    if (width > surface->width - x)
        width = surface->width - x;
    if (height > surface->height - y)
        height = surface->height - y;
    for (row = 0; row < height; row++) {
        const unsigned char *source = image->rgb + (size_t)row * image->width * 3;
        unsigned int *target = (unsigned int *)(surface->pixels +
                                                (size_t)(y + row) * surface->stride +
                                                (size_t)x * 4);
        unsigned int column;

        for (column = 0; column < width; column++) {
            unsigned int color = ((unsigned int)source[column * 3] << 16) |
                                 ((unsigned int)source[column * 3 + 1] << 8) |
                                 source[column * 3 + 2];

            target[column] = gfx_pack(surface, color);
        }
    }
}
