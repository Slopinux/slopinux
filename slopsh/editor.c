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

struct display {
    const char *prompt;
    unsigned columns;
    size_t tail_room;                  /* cells left for appending to the visible last line */
    const char *suggestion;            /* suffix actually shown on this row */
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
 * Arbitrary bytes (including from history files) never become terminal controls. */
static int draw(const struct sh_editor *edit, struct display *display,
                const struct search *search, int show_suggestion)
{
    char row[256];
    unsigned char styles[sizeof row] = {0};
    char label[32];
    const char *text = edit->text;
    size_t cursor = edit->cursor;
    size_t prompt = strlen(display->prompt);
    size_t count = 0;
    size_t query_cells = 0;
    const char *suggestion = NULL;
    display->suggestion = NULL;
    if (search->active) {
        const char *name = search->match == edit->history.count ? "no match: " : "search: ";
        size_t length = strlen(name);
        size_t limit = (display->columns - prompt - 1) / 2;
        if (length <= limit) {
            memcpy(row, name, length);
            count = length;
        }
        /* Keep the tail of a long query visible, reserving room for the preview. */
        size_t start = search->length;
        while (start != 0 && query_cells + cell_width((unsigned char)search->query[start - 1])
               < limit - count) {
            start--;
            query_cells += cell_width((unsigned char)search->query[start]);
        }
        for (size_t i = start; i < search->length; i++)
            count += render_byte(row + count, (unsigned char)search->query[i]);
        if (count < limit)
            row[count++] = ' ';
        text = search->match == edit->history.count ? "" : edit->history.entries[search->match];
        cursor = 0;
    } else if (text[line_end(text, cursor)] == '\n') {
        size_t number = 1;
        for (size_t i = 0; i < cursor; i++)
            number += text[i] == '\n';
        int n = snprintf(label, sizeof label, "[%zu] ", number);
        if (n > 0 && (size_t)n < display->columns - prompt - 1) {
            count = (size_t)n;
            memcpy(row, label, count);
        }
    } else if (show_suggestion) {
        suggestion = history_suffix(edit);
    }

    size_t width = display->columns - prompt - 1;
    size_t input_width = width - count;
    if (suggestion != NULL && input_width >= 16)
        input_width -= input_width / 4;  /* leave a preview visible on long rows */
    size_t start = cursor, before = 0;
    while (start != 0 && text[start - 1] != '\n') {
        size_t cells = cell_width((unsigned char)text[start - 1]);
        if (cells > input_width - before)
            break;
        before += cells;
        start--;
    }
    size_t position = count + before;
    size_t end = start, remaining = input_width;
    while (text[end] != '\0' && text[end] != '\n' &&
           cell_width((unsigned char)text[end]) <= remaining) {
        remaining -= cell_width((unsigned char)text[end]);
        end++;
    }
    unsigned char syntax[sizeof row] = {0};
    if (edit->config.highlight && !search->active)
        sh_edit_highlight(text, start, end, syntax);
    for (size_t i = start; i < end; i++) {
        unsigned char c = (unsigned char)text[i];
        size_t cells = render_byte(row + count, c);
        memset(styles + count, syntax[i - start], cells);
        count += cells;
    }
    if (suggestion != NULL) {
        for (const char *p = suggestion; *p != '\0'; p++) {
            unsigned char c = (unsigned char)*p;
            if (cell_width(c) > width - count)
                break;
            size_t cells = render_byte(row + count, c);
            memset(styles + count, SH_STYLE_DIM, cells);
            count += cells;
            display->suggestion = suggestion;
        }
    }
    if (fprintf(stderr, "\r\033[%zuG\033[K", prompt + 1) < 0 ||
        paint(row, styles, count) < 0)
        return -1;
    if (search->active)
        position = count;
    if (position != count && fprintf(stderr, "\033[%zuG", prompt + position + 1) < 0)
        return -1;
    display->tail_room = !search->active && edit->cursor == edit->length ? width - count : 0;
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
    edit->cursor = column < end - start ? start + column : end;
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
        if (search->length != 0)
            search->query[--search->length] = '\0';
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
                    const char *suggestion)
{
    switch (key) {
    case KEY_LEFT: case 2:
        if (edit->cursor != 0)
            edit->cursor--;
        break;
    case KEY_RIGHT: case 6:
        if (edit->cursor < edit->length)
            edit->cursor++;
        else if (suggestion != NULL)
            return insert(edit, suggestion, strlen(suggestion));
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
            erase(edit, edit->cursor - 1, edit->cursor);
        break;
    case KEY_DELETE: case 4:
        if (edit->cursor < edit->length)
            erase(edit, edit->cursor, edit->cursor + 1);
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
    if (set_mode(&saved) < 0)
        return LINE_NO_EDITOR;
    int active = 1;
    int literal = 0, invalid = 0;
    unsigned escape = 0, parameter = 0;
    struct search search = {0};
    struct display display = {.prompt = prompt, .columns = sh_terminal_columns()};
    if (display.columns > 240)
        display.columns = 240;
    if (display.columns < 12)
        display.columns = 12;
    display.tail_room = display.columns - strlen(prompt) - 1;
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
            if (redraw && draw(edit, &display, &search, 1) < 0)
                break;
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
        int changed = 0;
        if (search.active || key == 18) {
            changed = search_key(edit, &search, key);
        } else if (key == '\r' || key == '\n') {
            if (display.suggestion != NULL && draw(edit, &display, &search, 0) < 0)
                break;
            result = invalid ? LINE_NUL : finish(edit);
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
            invalid |= key == 0;
            changed = edit_key(edit, shell, key, display.suggestion);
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
