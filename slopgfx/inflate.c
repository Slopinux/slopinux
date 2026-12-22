/* RFC 1950/1951 for PNG. Fixed scratch space, no recursion or output growth. */
#include <string.h>

#include "inflate.h"

struct stream {
    const unsigned char *data;
    size_t bits, pos;
    unsigned window;
    int failed;
};

static unsigned take(struct stream *s, unsigned n)
{
    if (n > s->bits-s->pos) {
        s->failed = 1;
        return 0;
    }
    unsigned value = 0;
    for (unsigned i = 0; i < n; i++, s->pos++)
        value |= ((s->data[s->pos/8] >> (s->pos%8)) & 1u) << i;
    return value;
}

struct tree {
    unsigned count[16], symbol[288];
};

/* Canonical codes ordered by length then symbol. Only distance trees may
 * be empty; the literal tree is separately required to contain EOB. */
static int build(struct tree *t, const unsigned char *lengths, unsigned n, int complete)
{
    unsigned start[16] = {0}, free_codes = 1;
    memset(t->count, 0, sizeof t->count);
    for (unsigned i = 0; i < n; i++)
        if (lengths[i])
            t->count[lengths[i]]++;
    for (unsigned i = 1; i <= 15; i++) {
        if (t->count[i] > 2*free_codes)
            return -1;
        free_codes = 2*free_codes-t->count[i];
        start[i] = start[i-1]+t->count[i-1];
    }
    if (free_codes && (complete || start[15]+t->count[15] != t->count[1]))
        return -1;
    for (unsigned i = 0; i < n; i++)
        if (lengths[i])
            t->symbol[start[lengths[i]]++] = i;
    return 0;
}

static unsigned symbol(struct stream *s, const struct tree *t)
{
    unsigned index = 0, code = 0;
    for (unsigned i = 1; i <= 15; i++) {
        code = 2*code + take(s, 1);
        if (s->failed)
            break;
        if (code < t->count[i])
            return t->symbol[index+code];
        code -= t->count[i];
        index += t->count[i];
    }
    s->failed = 1;
    return 999;
}

static int trees(struct stream *s, unsigned type, struct tree *lit, struct tree *dist)
{
    unsigned char lengths[320];
    if (type == 1) {
        memset(lengths, 8, 144);
        memset(lengths+144, 9, 112);
        memset(lengths+256, 7, 24);
        memset(lengths+280, 8, 8);
        memset(lengths+288, 5, 32);
        return build(lit, lengths, 288, 0) || build(dist, lengths+288, 32, 0);
    }
    static const unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    unsigned nl = 257+take(s, 5);
    unsigned nd = 1+take(s, 5);
    unsigned nc = 4+take(s, 4);
    unsigned char codes[19] = {0};
    struct tree meta;
    for (unsigned i = 0; i < nc; i++)
        codes[order[i]] = take(s, 3);
    if (s->failed || nl > 286 || build(&meta, codes, 19, 1))
        return -1;
    for (unsigned i = 0; i < nl+nd;) {
        unsigned value = symbol(s, &meta), repeat = 1;
        if (value == 16 && i) {
            value = lengths[i-1];
            repeat = 3+take(s, 2);
        } else if (value == 17 || value == 18) {
            repeat = value == 17 ? 3+take(s, 3) : 11+take(s, 7);
            value = 0;
        }
        if (s->failed || value > 15 || repeat > nl+nd-i)
            return -1;
        memset(lengths+i, value, repeat);
        i += repeat;
    }
    return !lengths[256] || build(lit, lengths, nl, 0) || build(dist, lengths+nl, nd, 0);
}

static int compressed(struct stream *s, unsigned type, unsigned char *out,
                      size_t size, size_t *used)
{
    static const unsigned base[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                                    35,43,51,59,67,83,99,115,131,163,195,227,258};
    struct tree lit, dist;
    if (trees(s, type, &lit, &dist))
        return -1;
    for (;;) {
        unsigned c = symbol(s, &lit);
        if (c == 256)
            return 0;
        if (c > 285 || *used == size)
            return -1;
        if (c < 256) {
            out[(*used)++] = c;
            continue;
        }
        unsigned i = c-257, extra = i < 8 || i == 28 ? 0 : i/4-1;
        unsigned length = base[i]+take(s, extra);
        unsigned d = symbol(s, &dist);
        if (d >= 30)
            return -1;
        unsigned bits = d < 4 ? 0 : d/2-1;
        unsigned distance = d < 4 ? d+1 : 1+((2+(d&1)) << bits)+take(s, bits);
        if (s->failed || distance > *used || distance > s->window || length > size-*used)
            return -1;
        for (unsigned j = 0; j < length; j++) {
            out[*used] = out[*used-distance];
            (*used)++;
        }
    }
}

int gfx_inflate(const unsigned char *data, size_t length, unsigned char *out, size_t size)
{
    if (!data || !out || length < 8 || length > 64u*1024*1024 ||
        (data[0]&15) != 8 || data[0] > 0x78 || (data[1]&32) ||
        (256*data[0]+data[1])%31)
        return -1;
    struct stream s = {data+2, (length-6)*8, 0, 256u << (data[0]>>4), 0};
    size_t used = 0;
    unsigned last, blocks = 0;
    do {
        last = take(&s, 1);
        unsigned type = take(&s, 2);
        if (s.failed || type == 3 || ++blocks > 65536)
            return -1;
        if (!type) {
            s.pos = (s.pos+7)/8*8;
            unsigned n = take(&s, 16);
            if (take(&s, 16) != (n ^ 65535u) || s.failed ||
                n > size-used || n*8 > s.bits-s.pos)
                return -1;
            memcpy(out+used, s.data+s.pos/8, n);
            used += n;
            s.pos += n*8;
        } else if (compressed(&s, type, out, size, &used))
            return -1;
    } while (!last);
    if (used != size || (s.pos+7)/8 != length-6)
        return -1;
    unsigned a = 1, b = 0;
    for (size_t i = 0; i < size; i++) {
        a = (a+out[i])%65521;
        b = (b+a)%65521;
    }
    const unsigned char *sum = data+length-4;
    return (b == 256u*sum[0]+sum[1] && a == 256u*sum[2]+sum[3]) ? 0 : -1;
}
