#include "editor.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

enum key {
    KEY_NONE = 256, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME, KEY_END, KEY_DELETE
};

struct search {
    char query[257];
    size_t length, match;
    int active;
};

/* The longest prompt the editor draws; longer ones use the plain line reader. */
enum { PROMPT_MAX = 200, MIN_WIDTH = 11, MAX_COLUMNS = 240 };
/* At most MAX_COLUMNS - 1 cells, each rendered as at most 3 bytes (a UTF-8
 * glyph) or as 4 bytes in 4 cells (a \xNN escape). */
enum { ROW_BYTES = 3 * MAX_COLUMNS };

struct display {
    const char *prompt;
    unsigned columns;
    size_t tail_room;                  /* cells left for appending to the visible last line */
    const char *suggestion;            /* suffix shown on this row ... */
    size_t suggestion_length;          /* ... and how many of its bytes are visible */
};

static size_t line_start(const char *text, size_t cursor)
{
    while (cursor != 0 && text[cursor - 1] != '\n')
        cursor--;
    return cursor;
}

static size_t line_end(const char *text, size_t cursor)
{
    const char *end = strchr(text + cursor, '\n');
    return end == NULL ? cursor + strlen(text + cursor) : (size_t)(end - text);
}

static size_t cell_width(unsigned char c)
{
    return c >= ' ' && c < 127 ? 1 : 4;
}

static size_t render_byte(char *out, unsigned char c)
{
    static const char hex[] = "0123456789abcdef";
    if (cell_width(c) == 1) {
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
static size_t glyph_length(const char *text)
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
static size_t glyph(const char *text, size_t *cells)
{
    size_t length = glyph_length(text);
    *cells = length > 1 ? 1 : cell_width((unsigned char)*text);
    return length;
}

/* Start of the glyph that ends at end (end > 0). */
static size_t glyph_before(const char *text, size_t end)
{
    for (size_t back = 2; back <= 3 && back <= end; back++) {
        if (glyph_length(text + end - back) == back)
            return end - back;
    }
    return end - 1;
}

/* An edit may join previously separate bytes across the cursor. Move past
 * the resulting glyph so that the next movement or deletion sees it whole. */
static void keep_glyph_boundary(struct sh_editor *edit)
{
    for (size_t back = 1; back <= 2 && back <= edit->cursor; back++) {
        size_t start = edit->cursor - back;
        size_t length = glyph_length(edit->text + start);
        if (length > back) {
            edit->cursor = start + length;
            break;
        }
    }
}

struct row {
    char bytes[ROW_BYTES];
    unsigned char styles[ROW_BYTES];
    size_t count, cells;               /* bytes used, screen cells they occupy */
};

static void append(struct row *row, const char *text, size_t length, size_t cells,
                   unsigned char style)
{
    size_t bytes = length;
    if (length > 1)
        memcpy(row->bytes + row->count, text, length);
    else
        bytes = render_byte(row->bytes + row->count, (unsigned char)*text);
    memset(row->styles + row->count, style, bytes);
    row->count += bytes;
    row->cells += cells;
}

static const char *history_suffix(const struct sh_editor *edit)
{
    if (!edit->config.suggestions || edit->cursor != edit->length || edit->overflow ||
        edit->history_index != edit->history.count)
        return NULL;
    size_t start = line_start(edit->text, edit->cursor);
    const char *nonblank = edit->text + start;
    while (*nonblank == ' ' || *nonblank == '\t')
        nonblank++;
    if (*nonblank == '\0' || edit->length - start >= SH_LINE_MAX)
        return NULL;
    for (size_t i = edit->history.count; i > 0; i--) {
        const char *entry = edit->history.entries[i - 1];
        if (strncmp(entry, edit->text, edit->length) != 0)
            continue;
        const char *suffix = entry + edit->length;
        if (*suffix != '\0' && strchr(suffix, '\n') == NULL &&
            strlen(suffix) <= SH_LINE_MAX - (edit->length - start))
            return suffix;
    }
    return NULL;
}

static int paint(const char *row, const unsigned char *styles, size_t count)
{
    static const char *const modes[] = {
        [SH_STYLE_PLAIN] = "\033[0m", [SH_STYLE_QUOTE] = "\033[33m",
        [SH_STYLE_OPERATOR] = "\033[36m", [SH_STYLE_DIM] = "\033[2m"
    };
    unsigned char style = SH_STYLE_PLAIN;
    for (size_t i = 0; i < count;) {
        if (styles[i] != style) {
            if (style != SH_STYLE_PLAIN && fputs(modes[SH_STYLE_PLAIN], stderr) == EOF)
                return -1;
            style = styles[i];
            if (style != SH_STYLE_PLAIN && fputs(modes[style], stderr) == EOF)
                return -1;
        }
        size_t end = i + 1;
        while (end < count && styles[end] == style)
            end++;
        if (fwrite(row + i, 1, end - i, stderr) != end - i)
            return -1;
        i = end;
    }
    return style != SH_STYLE_PLAIN && fputs(modes[SH_STYLE_PLAIN], stderr) == EOF ? -1 : 0;
}

/* The editable buffer can be much larger than the screen. Display one physical
 * line at a time in a horizontal window; reserve the last cell to avoid wrapping.
 * Arbitrary bytes (including from history files) never become terminal controls:
 * only narrow-letter UTF-8 glyphs are written as they are. */
static int draw(const struct sh_editor *edit, struct display *display,
                const struct search *search, int show_suggestion)
{
    struct row row = {0};
    unsigned char syntax[ROW_BYTES] = {0};
    char label[32];
    const char *text = edit->text;
    size_t cursor = edit->cursor;
    size_t prompt = strlen(display->prompt);
    size_t width = display->columns - prompt - 1;   /* sh_edit_read: >= MIN_WIDTH */
    const char *suggestion = NULL;
    display->suggestion = NULL;
    display->suggestion_length = 0;
    if (search->active) {
        const char *name = search->match == edit->history.count ? "no match: " : "search: ";
        size_t length = strlen(name);
        size_t limit = width / 2;
        if (length <= limit) {
            memcpy(row.bytes, name, length);
            row.count = row.cells = length;
        }
        /* Keep the tail of a long query visible, reserving room for the preview. */
        size_t start = search->length, query_cells = 0;
        while (start != 0) {
            size_t previous = glyph_before(search->query, start), cells;
            (void)glyph(search->query + previous, &cells);
            if (query_cells + cells >= limit - row.cells)
                break;
            query_cells += cells;
            start = previous;
        }
        while (start < search->length) {
            size_t cells, length = glyph(search->query + start, &cells);
            append(&row, search->query + start, length, cells, SH_STYLE_PLAIN);
            start += length;
        }
        if (row.cells < limit) {
            row.bytes[row.count++] = ' ';
            row.cells++;
        }
        text = search->match == edit->history.count ? "" : edit->history.entries[search->match];
        cursor = 0;
    } else if (text[line_end(text, cursor)] == '\n') {
        size_t number = 1;
        for (size_t i = 0; i < cursor; i++)
            number += text[i] == '\n';
        int n = snprintf(label, sizeof label, "[%zu] ", number);
        if (n > 0 && (size_t)n < width) {
            memcpy(row.bytes, label, (size_t)n);
            row.count = row.cells = (size_t)n;
        }
    } else if (show_suggestion) {
        suggestion = history_suffix(edit);
    }

    size_t input_width = width - row.cells;
    if (suggestion != NULL && input_width >= 16)
        input_width -= input_width / 4;  /* leave a preview visible on long rows */
    size_t start = cursor, before = 0;
    while (start != 0 && text[start - 1] != '\n') {
        size_t previous = glyph_before(text, start), cells;
        (void)glyph(text + previous, &cells);
        if (cells > input_width - before)
            break;
        before += cells;
        start = previous;
    }
    size_t position = row.cells + before;
    size_t end = start, remaining = input_width;
    while (text[end] != '\0' && text[end] != '\n') {
        size_t cells, length = glyph(text + end, &cells);
        if (cells > remaining)
            break;
        remaining -= cells;
        end += length;
    }
    if (edit->config.highlight && !search->active)
        sh_edit_highlight(text, start, end, syntax);
    for (size_t i = start; i < end;) {
        size_t cells, length = glyph(text + i, &cells);
        append(&row, text + i, length, cells, syntax[i - start]);
        i += length;
    }
    if (suggestion != NULL) {
        size_t shown = 0;
        while (suggestion[shown] != '\0') {
            size_t cells, length = glyph(suggestion + shown, &cells);
            if (cells > width - row.cells)
                break;
            append(&row, suggestion + shown, length, cells, SH_STYLE_DIM);
            shown += length;
        }
        if (shown != 0) {
            display->suggestion = suggestion;
            display->suggestion_length = shown;
        }
    }
    if (fprintf(stderr, "\r\033[%zuG\033[K", prompt + 1) < 0 ||
        paint(row.bytes, row.styles, row.count) < 0)
        return -1;
    if (search->active)
        position = row.cells;
    if (position != row.cells && fprintf(stderr, "\033[%zuG", prompt + position + 1) < 0)
        return -1;
    display->tail_room = !search->active && edit->cursor == edit->length ? width - row.cells : 0;
    return 0;
}

static int set_mode(struct termios *saved)
{
    if (tcgetattr(0, saved) < 0)
        return -1;
    struct termios mode = *saved;
    mode.c_iflag &= ~IXON;
    mode.c_lflag &= ~(ICANON | ECHO | ECHONL | IEXTEN);
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    return tcsetattr(0, TCSANOW, &mode);
}

static int restore_mode(const struct termios *saved)
{
    int result;
    do {
        result = tcsetattr(0, TCSANOW, saved);
    } while (result < 0 && errno == EINTR);
    return result;
}

static void replace_text(struct sh_editor *edit, const char *text)
{
    edit->length = strlen(text);
    memcpy(edit->text, text, edit->length + 1);
    edit->cursor = edit->length;
    edit->overflow = 0;
}

void sh_edit_reset(struct sh_editor *edit)
{
    replace_text(edit, "");
    edit->history_index = edit->history.count;
}

static int insert(struct sh_editor *edit, const char *text, size_t size)
{
    if (size > SH_INPUT_MAX - edit->length)
        return -1;
    memmove(edit->text + edit->cursor + size, edit->text + edit->cursor,
            edit->length - edit->cursor + 1);
    memcpy(edit->text + edit->cursor, text, size);
    edit->cursor += size;
    edit->length += size;
    keep_glyph_boundary(edit);
    return 0;
}

int sh_edit_continue(struct sh_editor *edit)
{
    edit->cursor = edit->length;
    return insert(edit, "\n", 1);
}

static void erase(struct sh_editor *edit, size_t from, size_t to)
{
    memmove(edit->text + from, edit->text + to, edit->length - to + 1);
    edit->length -= to - from;
    edit->cursor = from;
    keep_glyph_boundary(edit);
}

static void remember_draft(struct sh_editor *edit)
{
    memcpy(edit->draft, edit->text, edit->length + 1);
    edit->draft_cursor = edit->cursor;
}

static int recall(struct sh_editor *edit, int older)
{
    if ((older && edit->history_index == 0) ||
        (!older && edit->history_index == edit->history.count))
        return -1;
    if (older) {
        if (edit->history_index == edit->history.count)
            remember_draft(edit);
        edit->history_index--;
    } else {
        edit->history_index++;
    }
    if (edit->history_index == edit->history.count) {
        replace_text(edit, edit->draft);
        edit->cursor = edit->draft_cursor;
    } else {
        replace_text(edit, edit->history.entries[edit->history_index]);
    }
    return 0;
}

static int vertical(struct sh_editor *edit, int up)
{
    size_t start = line_start(edit->text, edit->cursor);
    size_t end = line_end(edit->text, edit->cursor);
    size_t column = edit->cursor - start;
    if (up && start != 0) {
        end = start - 1;
        start = line_start(edit->text, end);
    } else if (!up && end < edit->length) {
        start = end + 1;
        end = line_end(edit->text, start);
    } else {
        return recall(edit, up);
    }
    size_t target = column < end - start ? start + column : end;
    edit->cursor = start;                 /* the last glyph boundary at or before target */
    while (edit->cursor < target && edit->cursor + glyph_length(edit->text + edit->cursor) <= target)
        edit->cursor += glyph_length(edit->text + edit->cursor);
    return 0;
}

static void find_history(const struct sh_editor *edit, struct search *search, size_t before)
{
    search->match = edit->history.count;
    while (before != 0) {
        before--;
        if (strstr(edit->history.entries[before], search->query) != NULL) {
            search->match = before;
            break;
        }
    }
}

static int search_key(struct sh_editor *edit, struct search *search, int key)
{
    if (key == 18) {                   /* Ctrl-R */
        size_t before = search->active ? search->match : edit->history.count;
        if (!search->active) {
            search->active = 1;
            search->length = 0;
            search->query[0] = '\0';
        }
        find_history(edit, search, before);
    } else if (key == 7 || key == 27) {
        search->active = 0;
    } else if (key == '\r' || key == '\n') {
        if (search->match == edit->history.count)
            return -1;
        if (edit->history_index == edit->history.count)
            remember_draft(edit);
        edit->history_index = search->match;
        replace_text(edit, edit->history.entries[search->match]);
        search->active = 0;
    } else if (key == 8 || key == 127) {
        if (search->length != 0) {
            search->length = glyph_before(search->query, search->length);
            search->query[search->length] = '\0';
        }
        find_history(edit, search, edit->history.count);
    } else if (key >= ' ' && key <= 255 && search->length < sizeof search->query - 1) {
        search->query[search->length++] = (char)key;
        search->query[search->length] = '\0';
        find_history(edit, search, edit->history.count);
    } else {
        return -1;
    }
    return 0;
}

/* CSI and SS3 keys, consumed across read boundaries. Ignore modified or
 * unfamiliar sequences without inserting their parameter bytes as shell text. */
static int decode(unsigned char byte, unsigned *escape, unsigned *parameter)
{
    if (*escape == 1 && (byte == '[' || byte == 'O')) {
        *escape = 2;
        *parameter = 0;
        return KEY_NONE;
    }
    if (*escape == 2 && byte >= 0x20 && byte < 0x40) {
        *parameter = *parameter == 0 && byte >= '1' && byte <= '9' ? byte - '0' : 10;
        return KEY_NONE;
    }
    if (*escape == 2 && byte >= 0x40 && byte < 0x7f) {
        *escape = 0;
        if (*parameter == 0 && byte >= 'A' && byte <= 'D') {
            static const int arrows[] = {KEY_UP, KEY_DOWN, KEY_RIGHT, KEY_LEFT};
            return arrows[byte - 'A'];
        }
        if ((*parameter == 0 && byte == 'H') || (byte == '~' && (*parameter == 1 || *parameter == 7)))
            return KEY_HOME;
        if ((*parameter == 0 && byte == 'F') || (byte == '~' && (*parameter == 4 || *parameter == 8)))
            return KEY_END;
        return byte == '~' && *parameter == 3 ? KEY_DELETE : KEY_NONE;
    }
    *escape = byte == 27 ? 1 : 0;
    return byte;
}

static int complete_at_cursor(struct sh_editor *edit, const struct sh_state *shell)
{
    char addition[512];
    char after = edit->text[edit->cursor];
    if (!sh_word_end(after))
        return -1;
    edit->text[edit->cursor] = '\0';
    size_t size = sh_complete(shell, edit->text, addition, sizeof addition,
                              after == '\0' || after == '\n');
    edit->text[edit->cursor] = after;
    return size == 0 ? -1 : insert(edit, addition, size);
}

static int edit_key(struct sh_editor *edit, const struct sh_state *shell, int key,
                    const struct display *display)
{
    switch (key) {
    case KEY_LEFT: case 2:
        if (edit->cursor != 0)
            edit->cursor = glyph_before(edit->text, edit->cursor);
        break;
    case KEY_RIGHT: case 6:
        if (edit->cursor < edit->length)
            edit->cursor += glyph_length(edit->text + edit->cursor);
        else if (display->suggestion != NULL)   /* only the part on the screen */
            return insert(edit, display->suggestion, display->suggestion_length);
        break;
    case KEY_HOME: case 1:
        edit->cursor = line_start(edit->text, edit->cursor);
        break;
    case KEY_END: case 5:
        edit->cursor = line_end(edit->text, edit->cursor);
        break;
    case KEY_UP: case KEY_DOWN:
        return vertical(edit, key == KEY_UP);
    case 16: case 14:
        return recall(edit, key == 16);
    case 127: case 8:
        if (edit->cursor != 0)
            erase(edit, glyph_before(edit->text, edit->cursor), edit->cursor);
        break;
    case KEY_DELETE: case 4:
        if (edit->cursor < edit->length)
            erase(edit, edit->cursor, edit->cursor + glyph_length(edit->text + edit->cursor));
        break;
    case 21:
        erase(edit, line_start(edit->text, edit->cursor), edit->cursor);
        break;
    case 11:
        erase(edit, edit->cursor, line_end(edit->text, edit->cursor));
        break;
    case '\t':
        return complete_at_cursor(edit, shell);
    default:
        if (key >= ' ' && key <= 255) {
            char byte = (char)key;
            if (insert(edit, &byte, 1) < 0) {
                edit->overflow = 1;
                return -1;
            }
        }
        break;
    }
    return 0;
}

/* The bytes before the cursor are an unfinished UTF-8 sequence (its lead byte
 * and fewer continuation bytes than it announces), most likely mid-keystroke. */
static int utf8_pending(const struct sh_editor *edit)
{
    size_t continuations = 0;
    while (continuations < 2 && continuations < edit->cursor &&
           ((unsigned char)edit->text[edit->cursor - 1 - continuations] & 0xc0) == 0x80)
        continuations++;
    if (continuations == edit->cursor)
        return 0;
    unsigned char lead = (unsigned char)edit->text[edit->cursor - 1 - continuations];
    size_t length = lead >= 0xc2 && lead <= 0xdf ? 2 : lead >= 0xe0 && lead <= 0xef ? 3 : 0;
    return continuations + 1 < length;
}

static enum line_result finish(struct sh_editor *edit)
{
    if (edit->overflow)
        return LINE_TOO_LONG;
    for (size_t start = 0;;) {
        size_t end = line_end(edit->text, start);
        if (end - start > SH_LINE_MAX)
            return LINE_TOO_LONG;
        if (end == edit->length)
            return LINE_OK;
        start = end + 1;
    }
}

/* A trap runs with the original terminal modes, even if it runs `read`, starts
 * a foreground job, or replaces the shell with `exec`. */
static int prompt_event(struct sh_state *shell, struct termios *saved, int *active,
                        const struct display *display, int *redraw)
{
    unsigned long received = sh_signals_read();
    int trap = sh_signals_trap_pending() != 0;
    if (trap) {
        if (restore_mode(saved) < 0)
            return -1;
        *active = 0;
        if (fputc('\n', stderr) == EOF)
            return -1;
    }
    int action = sh_prompt_signal(shell, received);
    if (action != 1)
        return action;
    if (trap) {
        if (set_mode(saved) < 0)
            return -1;
        *active = 1;
        if (fputc('\n', stderr) == EOF)
            return -1;
    }
    int notified = sh_option(SH_OPT_NOTIFY) && sh_signals_child_changed(received) &&
        sh_jobs_notify(shell, "\n") > 0;
    *redraw = trap || notified;
    if (*redraw && fputs(display->prompt, stderr) == EOF)
        return -1;
    return 1;
}

enum line_result sh_edit_read(struct sh_editor *edit, struct sh_state *shell, const char *prompt)
{
    struct termios saved;
    size_t prompt_length = strlen(prompt);
    if (prompt_length > PROMPT_MAX || set_mode(&saved) < 0)
        return LINE_NO_EDITOR;
    int active = 1;
    int literal = 0;
    int redraw_pending = 0;
    unsigned escape = 0, parameter = 0;
    struct search search = {0};
    struct display display = {.prompt = prompt, .columns = sh_terminal_columns()};
    /* Clamp so a row fits ROW_BYTES and always leaves MIN_WIDTH cells to edit in;
     * on a terminal narrower than that the row wraps, but memory stays in bounds. */
    if (display.columns > MAX_COLUMNS)
        display.columns = MAX_COLUMNS;
    if (display.columns < prompt_length + 1 + MIN_WIDTH)
        display.columns = (unsigned)(prompt_length + 1 + MIN_WIDTH);
    display.tail_room = display.columns - prompt_length - 1;
    int fast_echo = !edit->config.highlight && !edit->config.suggestions;

    enum line_result result = LINE_IO_ERROR;
    if (fputs(prompt, stderr) == EOF)
        goto done;
    for (;;) {
        if (sh_poll_prompt() == SH_PROMPT_SIGNAL) {
            int redraw = 0;
            int action = prompt_event(shell, &saved, &active, &display, &redraw);
            if (action != 1) {
                result = action == 0 ? LINE_EOF :
                    action == SH_INPUT_INTERRUPTED ? LINE_INTERRUPTED : LINE_IO_ERROR;
                break;
            }
            if (redraw) {
                if (draw(edit, &display, &search, 1) < 0)
                    break;
                redraw_pending = 0;
            }
            continue;
        }
        unsigned char byte;
        ssize_t count = read(0, &byte, 1);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            result = count == 0 ? LINE_EOF : LINE_IO_ERROR;
            break;
        }
        int key = decode(byte, &escape, &parameter);
        if (key == KEY_NONE)
            continue;
        /* Finish a multi-byte keystroke without flashing partial escapes.
         * If another key arrives instead, show the bytes already in the draft
         * before echoing it, submitting, or consulting a visible suggestion. */
        if (redraw_pending && (key < 0x80 || key > 0xbf)) {
            if (draw(edit, &display, &search, 1) < 0)
                break;
            redraw_pending = 0;
        }
        int changed = 0;
        if (search.active || key == 18) {
            changed = search_key(edit, &search, key);
        } else if (key == '\r' || key == '\n') {
            if (display.suggestion != NULL && draw(edit, &display, &search, 0) < 0)
                break;
            result = finish(edit);
            if (fputc('\n', stderr) == EOF)
                result = LINE_IO_ERROR;
            break;
        } else if (key == 4 && edit->cursor == edit->length &&
                   (edit->length == 0 || edit->text[edit->length - 1] == '\n')) {
            result = LINE_EOF;
            break;
        } else if (literal && key == '\t') {
            changed = insert(edit, "\t", 1);
            literal = 0;
        } else if (key == 22) {
            literal = 1;              /* Ctrl-V Tab: a literal tab (e.g. <<- bodies) */
            continue;
        } else {
            literal = 0;
            /* Ctrl-Space or Ctrl-@ sends NUL: nothing is inserted, so it must not
             * cause the visible line to be rejected later either. */
            changed = key == 0 ? -1 : edit_key(edit, shell, key, &display);
            if (changed == 0 && key >= 0x80 && key <= 255 && utf8_pending(edit)) {
                redraw_pending = 1;
                continue;
            }
            if (fast_echo && changed == 0 && key >= ' ' && key < 127 &&
                display.tail_room != 0) {
                if (fputc(key, stderr) == EOF)
                    break;
                display.tail_room--;
                continue;
            }
        }
        if (changed < 0 && fputc('\a', stderr) == EOF)
            break;
        if (draw(edit, &display, &search, 1) < 0)
            break;
        redraw_pending = 0;
    }
done:
    if (active) {
        int error = errno;
        if (restore_mode(&saved) < 0)
            return LINE_IO_ERROR;
        errno = error;
    }
    return result;
}
