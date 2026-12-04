#ifndef SLOPNET_CURSOR_H
#define SLOPNET_CURSOR_H

/*
 * Bounds-checked reader over untrusted bytes (D-051). Every parser in slopnet reads
 * through a cursor; a read past the end sets `failed` and returns zeros, so a parser
 * checks the flag once after a group of reads instead of before each one.
 */

#include <stddef.h>
#include <stdint.h>

struct cursor {
    const uint8_t *data;
    size_t len;
    size_t pos;
    int failed;
};

void cur_init(struct cursor *c, const void *data, size_t len);
size_t cur_left(const struct cursor *c);
uint8_t cur_u8(struct cursor *c);
uint16_t cur_be16(struct cursor *c);
uint32_t cur_be32(struct cursor *c);
uint16_t cur_ne16(struct cursor *c);
uint32_t cur_ne32(struct cursor *c);
/* Copy n bytes out; on overrun fills nothing and fails. */
void cur_bytes(struct cursor *c, void *out, size_t n);
void cur_skip(struct cursor *c, size_t n);
/* Position a cursor at an absolute offset (fails past the end). */
void cur_seek(struct cursor *c, size_t pos);
/* A cursor over the next n bytes, which are skipped in c. */
struct cursor cur_sub(struct cursor *c, size_t n);

#endif
