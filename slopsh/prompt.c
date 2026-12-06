#include "prompt.h"
#include "editor.h"

#include "display.h"

#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SGR_RESET "\033[0m"
#define SGR_BOLD "\033[1m"
#define SGR_DIM "\033[2m"
#define SGR_RED "\033[31m"
#define SGR_GREEN "\033[32m"
#define SGR_YELLOW "\033[33m"
#define SGR_BLUE "\033[34m"
#define SGR_MAGENTA "\033[35m"
#define SGR_CYAN "\033[36m"

struct prompt_out {
    char *text;
    size_t capacity;
    size_t length;
    size_t cells;
    size_t max_cells;
};

struct prompt_context {
    const struct sh_editor_config *config;
    const struct sh_state *shell;
    const char *user;
    const char *home;
    char cwd[4096];
    int colors;
};

struct style {
    const char *name;
    const char *sgr;
};

static const struct style styles[] = {
    {"bold", SGR_BOLD}, {"dim", SGR_DIM}, {"red", SGR_RED},
    {"green", SGR_GREEN}, {"yellow", SGR_YELLOW}, {"blue", SGR_BLUE},
    {"magenta", SGR_MAGENTA}, {"cyan", SGR_CYAN}, {"reset", SGR_RESET},
};

static const char *style_for(const char *name, size_t length)
{
    for (size_t i = 0; i < sizeof styles / sizeof styles[0]; i++) {
        if (strlen(styles[i].name) == length && memcmp(styles[i].name, name, length) == 0)
            return styles[i].sgr;
    }
    return NULL;
}

static int token_known(const char *name, size_t length)
{
    if (length == 4 && memcmp(name, "user", 4) == 0)
        return 1;
    if (length == 3 && memcmp(name, "cwd", 3) == 0)
        return 1;
    if (length == 4 && memcmp(name, "mark", 4) == 0)
        return 1;
    if (length == 6 && memcmp(name, "status", 6) == 0)
        return 1;
    if (length == 8 && memcmp(name, "duration", 8) == 0)
        return 1;
    return style_for(name, length) != NULL;
}

int sh_prompt_template_check(const char *text)
{
    for (const char *p = text; *p != '\0';) {
        unsigned char c = (unsigned char)*p;
        if (c < ' ' || c == 0x7f)
            return -1;
        if (c == '{') {
            if (p[1] == '{') {
                p += 2;
                continue;
            }
            const char *end = strchr(p + 1, '}');
            if (end == NULL || !token_known(p + 1, (size_t)(end - p - 1)))
                return -1;
            p = end + 1;
        } else if (c == '}') {
            if (p[1] != '}')
                return -1;
            p += 2;
        } else if (c >= 0x80) {
            size_t length = sh_glyph_length(p);
            if (length <= 1)
                return -1;
            p += length;
        } else {
            p++;
        }
    }
    return 0;
}

static int out_bytes(struct prompt_out *out, const char *text, size_t length)
{
    if (length > out->capacity - out->length - 1)
        return 0;
    memcpy(out->text + out->length, text, length);
    out->length += length;
    out->text[out->length] = '\0';
    return 1;
}

static int out_raw_byte(struct prompt_out *out, char byte)
{
    return out_bytes(out, &byte, 1);
}

/* Append one screen cell from a glyph: printable ASCII and narrow UTF-8 keep
 * their bytes; any other byte becomes '?', so control bytes can never reach the
 * terminal from a directory or user name. */
static void out_cell(struct prompt_out *out, const char *text, size_t length)
{
    if (out->cells >= out->max_cells || out->capacity - out->length - 1 < length)
        return;
    int written = 1;
    if (length == 1 && ((unsigned char)text[0] < ' ' || (unsigned char)text[0] >= 127))
        written = out_raw_byte(out, '?');
    else
        for (size_t i = 0; i < length; i++)
            written &= out_raw_byte(out, text[i]);
    if (written)
        out->cells++;
}

/* Copy dynamic text (a directory or user name) cell by cell. The bytes are
 * written one at a time, so a string that ends after a glyph never makes the
 * renderer read uninitialized bytes beyond its terminator. */
static void out_dynamic(struct prompt_out *out, const char *text)
{
    while (*text != '\0' && out->cells < out->max_cells) {
        size_t length = sh_glyph_length(text);
        if (length > 1) {
            if (out->capacity - out->length - 1 < length)
                return;
            int written = 1;
            for (size_t i = 0; i < length; i++)
                written &= out_raw_byte(out, text[i]);
            if (written)
                out->cells++;
            text += length;
        } else {
            unsigned char byte = (unsigned char)*text++;
            if (byte >= ' ' && byte < 127) {
                if (out_raw_byte(out, (char)byte))
                    out->cells++;
            } else {
                if (out_raw_byte(out, '?'))
                    out->cells++;
            }
        }
    }
}

/* Keep the end of a long directory path, with a leading "...". */
static void out_tail(struct prompt_out *out, const char *text, size_t max_cells)
{
    if (max_cells == 0)
        return;
    size_t end = strlen(text);
    size_t cursor = end;
    size_t glyphs = 0;
    while (cursor > 0 && glyphs < max_cells) {
        cursor = sh_glyph_before(text, cursor);
        glyphs++;
    }
    if (cursor == 0) {
        out_dynamic(out, text);
        return;
    }
    if (max_cells <= 3) {
        out_dynamic(out, text);
        return;
    }
    size_t keep = max_cells - 3;
    size_t start = end;
    size_t kept = 0;
    while (start > 0 && kept < keep) {
        start = sh_glyph_before(text, start);
        kept++;
    }
    for (size_t i = start; i < end; i++) {
        if (text[i] == '/') {
            start = i + 1;
            break;
        }
    }
    if (!out_bytes(out, "...", 3))
        return;
    out->cells += 3;
    out_dynamic(out, text + start);
}

static void out_number(struct prompt_out *out, const char *format, long value)
{
    char buffer[32];
    int length = snprintf(buffer, sizeof buffer, format, value);
    if (length <= 0 || (size_t)length >= sizeof buffer ||
        out->cells + (size_t)length > out->max_cells)
        return;
    if (out_bytes(out, buffer, (size_t)length))
        out->cells += (size_t)length;
}

static void out_style(struct prompt_out *out, const struct prompt_context *context,
                      const char *sgr)
{
    if (context->colors && out->cells < out->max_cells)
        (void)out_bytes(out, sgr, strlen(sgr));
}

static void append_cwd(struct prompt_out *out, const struct prompt_context *context)
{
    char text[4096] = {0};
    const char *home = context->home;
    size_t length = strlen(context->cwd);
    if (home != NULL && home[0] == '/' && strlen(home) > 1) {
        size_t home_length = strlen(home);
        if (strcmp(context->cwd, home) == 0) {
            text[0] = '~';
            text[1] = '\0';
        } else if (length > home_length && context->cwd[home_length] == '/' &&
                   memcmp(context->cwd, home, home_length) == 0) {
            snprintf(text, sizeof text, "~%s", context->cwd + home_length);
        } else {
            snprintf(text, sizeof text, "%s", context->cwd);
        }
    } else {
        snprintf(text, sizeof text, "%s", context->cwd);
    }
    size_t available = out->max_cells - out->cells;
    out_tail(out, text, available);
}

static void append_duration(struct prompt_out *out, unsigned long milliseconds)
{
    char buffer[32];
    if (milliseconds < 1000) {
        snprintf(buffer, sizeof buffer, "%lums", milliseconds);
    } else if (milliseconds < 60000) {
        snprintf(buffer, sizeof buffer, "%lu.%lus", milliseconds / 1000,
                 (milliseconds % 1000) / 100);
    } else {
        snprintf(buffer, sizeof buffer, "%lum%02lus", milliseconds / 60000,
                 (milliseconds / 1000) % 60);
    }
    size_t length = strlen(buffer);
    if (out->cells + length > out->max_cells)
        return;
    if (out_bytes(out, buffer, length))
        out->cells += length;
}

static void expand_token(const char *name, size_t length, struct prompt_out *out,
                         const struct prompt_context *context, int *has_semantic,
                         int *shown_semantic)
{
    const struct sh_state *shell = context->shell;
    const struct sh_editor_config *config = context->config;
    if (length == 4 && memcmp(name, "user", 4) == 0) {
        out_style(out, context, SGR_BOLD);
        out_dynamic(out, context->user);
        out_style(out, context, SGR_RESET);
    } else if (length == 3 && memcmp(name, "cwd", 3) == 0) {
        out_style(out, context, SGR_BLUE);
        append_cwd(out, context);
        out_style(out, context, SGR_RESET);
    } else if (length == 4 && memcmp(name, "mark", 4) == 0) {
        int root = geteuid() == 0;
        out_style(out, context, root ? SGR_RED : SGR_GREEN);
        out_cell(out, root ? "#" : "$", 1);
        out_style(out, context, SGR_RESET);
    } else if (length == 6 && memcmp(name, "status", 6) == 0) {
        *has_semantic = 1;
        int visible = config->prompt_status == SH_PROMPT_STATUS_ALWAYS ||
            (config->prompt_status == SH_PROMPT_STATUS_NONZERO && shell->status != 0);
        if (visible) {
            *shown_semantic = 1;
            out_style(out, context, shell->status == 0 ? SGR_GREEN : SGR_RED);
            out_number(out, "%ld", (long)shell->status);
            out_style(out, context, SGR_RESET);
        }
    } else if (length == 8 && memcmp(name, "duration", 8) == 0) {
        *has_semantic = 1;
        int visible = config->prompt_duration == SH_PROMPT_DURATION_ON &&
            shell->last_duration_ms >= config->prompt_duration_min_ms;
        if (visible) {
            *shown_semantic = 1;
            out_style(out, context, SGR_YELLOW);
            append_duration(out, shell->last_duration_ms);
            out_style(out, context, SGR_RESET);
        }
    } else {
        const char *sgr = style_for(name, length);
        if (sgr != NULL)
            out_style(out, context, sgr);
    }
}

static void build_text(const char *template, struct prompt_out *out,
                       const struct prompt_context *context, int *has_semantic,
                       int *shown_semantic)
{
    for (const char *p = template; *p != '\0';) {
        if (*p == '{') {
            if (p[1] == '{') {
                out_cell(out, "{", 1);
                p += 2;
                continue;
            }
            const char *end = strchr(p + 1, '}');
            if (end == NULL)
                break;
            expand_token(p + 1, (size_t)(end - p - 1), out, context, has_semantic,
                         shown_semantic);
            p = end + 1;
        } else if (*p == '}') {
            out_cell(out, "}", 1);
            p += p[1] == '}' ? 2 : 1;
        } else {
            size_t length = sh_glyph_length(p);
            out_cell(out, p, length);
            p += length;
        }
    }
}

static int colors_enabled(const struct sh_editor_config *config,
                          const struct sh_state *shell)
{
    if (config->prompt_colors == SH_PROMPT_COLORS_OFF)
        return 0;
    if (config->prompt_colors == SH_PROMPT_COLORS_ON)
        return 1;
    const char *term = sh_getvar(shell, "TERM");
    if (term != NULL && strcmp(term, "dumb") == 0)
        return 0;
    return sh_getvar(shell, "NO_COLOR") == NULL;
}

void sh_prompt_user(char *out, size_t size)
{
    struct passwd *entry = getpwuid(getuid());
    if (entry != NULL && entry->pw_name != NULL && entry->pw_name[0] != '\0')
        snprintf(out, size, "%s", entry->pw_name);
    else
        snprintf(out, size, "%u", (unsigned)getuid());
}

long sh_prompt_monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return -1;
    if (now.tv_sec < 0 || now.tv_sec > 1000000000L)
        return -1;
    return (long)now.tv_sec * 1000L + (long)(now.tv_nsec / 1000000L);
}

static void trim_spaces(char *text)
{
    char *start = text;
    while (*start == ' ')
        start++;
    if (start != text)
        memmove(text, start, strlen(start) + 1);
    size_t length = strlen(text);
    while (length != 0 && text[length - 1] == ' ')
        text[--length] = '\0';
}

void sh_prompt_build(const struct sh_editor_config *config, const struct sh_state *shell,
                     const char *user, struct sh_prompt *prompt)
{
    struct prompt_context context = {.config = config, .shell = shell, .user = user};
    memset(prompt, 0, sizeof *prompt);
    if (getcwd(context.cwd, sizeof context.cwd) == NULL)
        snprintf(context.cwd, sizeof context.cwd, "?");
    context.home = sh_getvar(shell, "HOME");
    context.colors = colors_enabled(config, shell);

    struct prompt_out left = {
        .text = prompt->left, .capacity = sizeof prompt->left,
        .max_cells = SH_PROMPT_LEFT_CELLS_MAX
    };
    unsigned columns = sh_terminal_columns();
    if (columns > SH_EDIT_MAX_COLUMNS)
        columns = SH_EDIT_MAX_COLUMNS;
    size_t available = columns > SH_EDIT_MIN_WIDTH + 1 ?
        columns - SH_EDIT_MIN_WIDTH - 1 : 0;
    if (left.max_cells > available)
        left.max_cells = available;
    int has_semantic = 0, shown_semantic = 0;
    build_text(config->prompt, &left, &context, &has_semantic, &shown_semantic);
    if (context.colors && left.length != 0)
        (void)out_bytes(&left, SGR_RESET, strlen(SGR_RESET));
    prompt->left_cells = sh_prompt_cells(prompt->left);

    if (config->prompt_right[0] == '\0')
        return;
    struct prompt_out right = {
        .text = prompt->right, .capacity = sizeof prompt->right,
        .max_cells = SH_PROMPT_RIGHT_CELLS_MAX
    };
    has_semantic = 0;
    shown_semantic = 0;
    build_text(config->prompt_right, &right, &context, &has_semantic, &shown_semantic);
    if (has_semantic && !shown_semantic) {
        prompt->right[0] = '\0';
        return;
    }
    trim_spaces(prompt->right);
    right.length = strlen(prompt->right);
    if (context.colors && right.length != 0)
        (void)out_bytes(&right, SGR_RESET, strlen(SGR_RESET));
    prompt->right_cells = sh_prompt_cells(prompt->right);
    if (prompt->right_cells > SH_PROMPT_RIGHT_CELLS_MAX) {
        prompt->right[0] = '\0';
        prompt->right_cells = 0;
    }
}

size_t sh_prompt_cells(const char *text)
{
    size_t cells = 0;
    for (const char *p = text; *p != '\0';) {
        if ((unsigned char)p[0] == 0x1b && p[1] == '[') {
            const char *end = p + 2;
            while ((*end >= '0' && *end <= '9') || *end == ';')
                end++;
            if (*end == 'm') {
                p = end + 1;
                continue;
            }
        }
        size_t glyph_cells;
        size_t length = sh_glyph(p, &glyph_cells);
        cells += glyph_cells;
        p += length;
    }
    return cells;
}
