#ifndef SLOP_CURSOR_H
#define SLOP_CURSOR_H

/*
 * Bounds-checked reader over untrusted bytes (D-068). The DNS parser in sloplibc and
 * the netlink and DHCP parsers in slopnet read through a cursor; a read past the end
 * sets `failed` and returns zeros, so a parser checks the flag once after a group of
 * reads instead of before each one.
 */

#include <stddef.h>
#include <stdint.h>

struct slop_cursor {
    const uint8_t *data;
    size_t len;
    size_t pos;
    int failed;
};

void slop_cur_init(struct slop_cursor *c, const void *data, size_t len);
size_t slop_cur_left(const struct slop_cursor *c);
uint8_t slop_cur_u8(struct slop_cursor *c);
uint16_t slop_cur_be16(struct slop_cursor *c);
uint32_t slop_cur_be32(struct slop_cursor *c);
uint16_t slop_cur_ne16(struct slop_cursor *c);
uint32_t slop_cur_ne32(struct slop_cursor *c);
/* Copy n bytes out; on overrun fills nothing and fails. */
void slop_cur_bytes(struct slop_cursor *c, void *out, size_t n);
void slop_cur_skip(struct slop_cursor *c, size_t n);
/* Position a cursor at an absolute offset (fails past the end). */
void slop_cur_seek(struct slop_cursor *c, size_t pos);
/* A cursor over the next n bytes, which are skipped in c. */
struct slop_cursor slop_cur_sub(struct slop_cursor *c, size_t n);

#endif
