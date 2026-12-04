/* Bounds-checked byte reader (see cursor.h). */

#include <string.h>

#include "cursor.h"

void cur_init(struct cursor *c, const void *data, size_t len)
{
    c->data = data;
    c->len = len;
    c->pos = 0;
    c->failed = 0;
}

size_t cur_left(const struct cursor *c)
{
    return c->failed || c->pos > c->len ? 0 : c->len - c->pos;
}

static const uint8_t *take(struct cursor *c, size_t n)
{
    const uint8_t *p;

    if (c->failed || n > cur_left(c)) {
        c->failed = 1;
        return NULL;
    }
    p = c->data + c->pos;
    c->pos += n;
    return p;
}

uint8_t cur_u8(struct cursor *c)
{
    const uint8_t *p = take(c, 1);

    return p != NULL ? p[0] : 0;
}

uint16_t cur_be16(struct cursor *c)
{
    const uint8_t *p = take(c, 2);

    return p != NULL ? (uint16_t)((p[0] << 8) | p[1]) : 0;
}

uint32_t cur_be32(struct cursor *c)
{
    const uint8_t *p = take(c, 4);

    return p != NULL ? ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                       ((uint32_t)p[2] << 8) | p[3] : 0;
}

uint16_t cur_ne16(struct cursor *c)
{
    const uint8_t *p = take(c, 2);
    uint16_t v = 0;

    if (p != NULL)
        memcpy(&v, p, 2);
    return v;
}

uint32_t cur_ne32(struct cursor *c)
{
    const uint8_t *p = take(c, 4);
    uint32_t v = 0;

    if (p != NULL)
        memcpy(&v, p, 4);
    return v;
}

void cur_bytes(struct cursor *c, void *out, size_t n)
{
    const uint8_t *p = take(c, n);

    if (p != NULL && n > 0)
        memcpy(out, p, n);
}

void cur_skip(struct cursor *c, size_t n)
{
    (void)take(c, n);
}

void cur_seek(struct cursor *c, size_t pos)
{
    if (c->failed || pos > c->len) {
        c->failed = 1;
        return;
    }
    c->pos = pos;
}

struct cursor cur_sub(struct cursor *c, size_t n)
{
    struct cursor sub;
    const uint8_t *p = take(c, n);

    cur_init(&sub, p, p != NULL ? n : 0);
    sub.failed = p == NULL;
    return sub;
}
