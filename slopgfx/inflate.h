#ifndef SLOPGFX_INFLATE_H
#define SLOPGFX_INFLATE_H

#include <stddef.h>

/* Exactly one RFC 1950 stream and exactly `size` inflated bytes. */
int gfx_inflate(const unsigned char *data, size_t length, unsigned char *out, size_t size);

#endif
