#include "editor.h"

#include <string.h>

/* Presentation-only lexical colouring. Start at the start of the command so
 * the visible row inherits a quote opened on an earlier physical line. */
void sh_edit_highlight(const char *text, size_t start, size_t end, unsigned char *styles)
{
    char quote = '\0';
    int comment = 0, escaped = 0, word_start = 1;
    for (size_t i = 0; i < end; i++) {
        char c = text[i];
        unsigned char style = SH_STYLE_PLAIN;
        if (comment) {
            if (c == '\n') {
                comment = 0;
                word_start = 1;
            } else {
                style = SH_STYLE_DIM;
            }
        } else if (escaped) {
            escaped = 0;
            if (quote != '\0')
                style = SH_STYLE_QUOTE;
            if (c != '\n')
                word_start = 0;
        } else if (quote != '\0') {
            style = SH_STYLE_QUOTE;
            if (c == quote)
                quote = '\0';
            else if (quote == '"' && c == '\\')
                escaped = 1;
        } else if (c == '\\') {
            escaped = 1;
        } else if (c == '\'' || c == '"') {
            quote = c;
            word_start = 0;
            style = SH_STYLE_QUOTE;
        } else if (c == '#' && word_start) {
            comment = 1;
            style = SH_STYLE_DIM;
        } else {
            word_start = sh_word_end(c);
            if (strchr(";|&<>()", c) != NULL)
                style = SH_STYLE_OPERATOR;
        }
        if (i >= start)
            styles[i - start] = style;
    }
}
