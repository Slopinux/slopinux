/* Bounds-checked byte reader (see slopcursor.h). */

#include <string.h>

#include <slopcursor.h>

void slop_cur_init(struct slop_cursor *c, const void *data, size_t len)
{
    c->data = data;
    c->len = len;
    c->pos = 0;
    c->failed = 0;
}

size_t slop_cur_left(const struct slop_cursor *c)
{
    return c->failed || c->pos > c->len ? 0 : c->len - c->pos;
}

static const uint8_t *take(struct slop_cursor *c, size_t n)
{
    const uint8_t *p;

    if (c->failed || n > slop_cur_left(c)) {
        c->failed = 1;
        return NULL;
    }
    p = c->data + c->pos;
    c->pos += n;
    return p;
}

uint8_t slop_cur_u8(struct slop_cursor *c)
{
    const uint8_t *p = take(c, 1);

    return p != NULL ? p[0] : 0;
}

uint16_t slop_cur_be16(struct slop_cursor *c)
{
    const uint8_t *p = take(c, 2);

    return p != NULL ? (uint16_t)((p[0] << 8) | p[1]) : 0;
}

uint32_t slop_cur_be32(struct slop_cursor *c)
{
    const uint8_t *p = take(c, 4);

    return p != NULL ? ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                       ((uint32_t)p[2] << 8) | p[3] : 0;
}

uint16_t slop_cur_ne16(struct slop_cursor *c)
{
    const uint8_t *p = take(c, 2);
    uint16_t v = 0;

    if (p != NULL)
        memcpy(&v, p, 2);
    return v;
}

uint32_t slop_cur_ne32(struct slop_cursor *c)
{
    const uint8_t *p = take(c, 4);
    uint32_t v = 0;

    if (p != NULL)
        memcpy(&v, p, 4);
    return v;
}

void slop_cur_bytes(struct slop_cursor *c, void *out, size_t n)
{
    const uint8_t *p = take(c, n);

    if (p != NULL && n > 0)
        memcpy(out, p, n);
}

void slop_cur_skip(struct slop_cursor *c, size_t n)
{
    (void)take(c, n);
}

void slop_cur_seek(struct slop_cursor *c, size_t pos)
{
    if (c->failed || pos > c->len) {
        c->failed = 1;
        return;
    }
    c->pos = pos;
}

struct slop_cursor slop_cur_sub(struct slop_cursor *c, size_t n)
{
    struct slop_cursor sub;
    const uint8_t *p = take(c, n);

    slop_cur_init(&sub, p, p != NULL ? n : 0);
    sub.failed = p == NULL;
    return sub;
}
