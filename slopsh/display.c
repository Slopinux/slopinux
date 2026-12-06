#include "display.h"

#include <string.h>

size_t sh_cell_width(unsigned char c)
{
    return c >= ' ' && c < 127 ? 1 : 4;
}

size_t sh_render_byte(char *out, unsigned char c)
{
    static const char hex[] = "0123456789abcdef";
    if (sh_cell_width(c) == 1) {
        out[0] = (char)c;
        return 1;
    }
    out[0] = '\\';
    out[1] = 'x';
    out[2] = hex[c >> 4];
    out[3] = hex[c & 15];
    return 4;
}

/* Code points shown as themselves: narrow letters and signs (Latin, IPA, Greek,
 * Cyrillic, currency). Everything else, including combining marks, zero-width
 * and bidirectional controls and C1 controls, stays a visible \xNN escape. */
static int narrow_letter(unsigned long point)
{
    if (point == 0x00ad || (point >= 0x0483 && point <= 0x0489))
        return 0;                      /* soft hyphen and Cyrillic combining marks */
    return (point >= 0xa0 && point <= 0x2ff) || (point >= 0x370 && point <= 0x52f) ||
        (point >= 0x1e00 && point <= 0x1eff) || (point >= 0x20a0 && point <= 0x20bf);
}

/* Bytes in the glyph that starts at text: a complete, shortest-form UTF-8
 * sequence for a narrow letter, otherwise a single byte. Valid glyphs cannot
 * overlap (they start with a lead byte and continue with continuation bytes),
 * so scanning forwards or backwards splits a line the same way. */
size_t sh_glyph_length(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    size_t length;
    unsigned long point;
    if (p[0] >= 0xc2 && p[0] <= 0xdf) {
        length = 2;
        point = p[0] & 0x1f;
    } else if (p[0] >= 0xe0 && p[0] <= 0xef) {
        length = 3;
        point = p[0] & 0x0f;
    } else {
        return 1;
    }
    for (size_t i = 1; i < length; i++) {
        if ((p[i] & 0xc0) != 0x80)
            return 1;
        point = point << 6 | (p[i] & 0x3f);
    }
    if (length == 3 && point < 0x800)
        return 1;                      /* overlong */
    return narrow_letter(point) ? length : 1;
}

/* The glyph at text: returns its bytes and stores the cells it occupies. */
size_t sh_glyph(const char *text, size_t *cells)
{
    size_t length = sh_glyph_length(text);
    *cells = length > 1 ? 1 : sh_cell_width((unsigned char)*text);
    return length;
}

/* Start of the glyph that ends at end (end > 0). */
size_t sh_glyph_before(const char *text, size_t end)
{
    for (size_t back = 2; back <= 3 && back <= end; back++) {
        if (sh_glyph_length(text + end - back) == back)
            return end - back;
    }
    return end - 1;
}
