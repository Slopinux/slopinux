#ifndef SLOPSH_DISPLAY_H
#define SLOPSH_DISPLAY_H

#include <stddef.h>

/*
 * Screen-cell accounting shared by the editor and the prompt (Stage 5 #9 and the
 * prompt configuration). Only a small set of narrow UTF-8 letters is shown as
 * itself; every other byte is shown as a \xNN escape. The prompt builder uses the
 * same rules, so a coloured or UTF-8 prompt keeps the cursor aligned.
 */

size_t sh_cell_width(unsigned char c);
size_t sh_glyph_length(const char *text);
size_t sh_glyph(const char *text, size_t *cells);
size_t sh_glyph_before(const char *text, size_t end);
size_t sh_render_byte(char *out, unsigned char c);

#endif
