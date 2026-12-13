#ifndef SLOPSH_EDITOR_H
#define SLOPSH_EDITOR_H

#include "shell.h"
#include "prompt.h"

enum line_result {
    LINE_OK, LINE_EOF, LINE_IO_ERROR, LINE_TOO_LONG, LINE_NUL, LINE_INTERRUPTED,
    LINE_NO_EDITOR
};

enum { SH_HISTORY_MAX = 100 };
/* A single visible editing row, with its final column left unused. */
enum { SH_EDIT_MIN_WIDTH = 11, SH_EDIT_MAX_COLUMNS = 240 };

enum sh_edit_style {
    SH_STYLE_PLAIN, SH_STYLE_QUOTE, SH_STYLE_OPERATOR, SH_STYLE_DIM
};

struct sh_editor_config {
    int highlight;
    int suggestions;
    char prompt[SH_PROMPT_TEXT_MAX];
    char prompt_right[SH_PROMPT_RIGHT_MAX];
    enum sh_prompt_status prompt_status;
    enum sh_prompt_duration prompt_duration;
    enum sh_prompt_colors prompt_colors;
    unsigned long prompt_duration_min_ms;
};

struct sh_history {
    char *entries[SH_HISTORY_MAX];
    size_t count;
    char path[4096];
};

struct sh_editor {
    char text[SH_INPUT_MAX + 1];
    char draft[SH_INPUT_MAX + 1];
    size_t length, cursor;
    size_t draft_cursor, history_index;
    int overflow;
    char user[64];
    struct sh_editor_config config;
    struct sh_history history;
};

/* A trusted absolute HOME, or NULL when editor files cannot be used. */
const char *sh_editor_home(const struct sh_state *shell);
void sh_editor_config_load(struct sh_editor_config *config, const char *home);
void sh_edit_highlight(const char *text, size_t start, size_t end,
                       unsigned char *styles);
void sh_history_init(struct sh_history *history, const char *home);
void sh_history_add(struct sh_history *history, const char *text);
void sh_history_free(struct sh_history *history);
enum line_result sh_edit_read(struct sh_editor *edit, struct sh_state *shell,
                              const char *prompt, const char *right);
void sh_edit_reset(struct sh_editor *edit);
/* Append a parser-requested physical newline. Returns -1 if already at the bound. */
int sh_edit_continue(struct sh_editor *edit);

/* Returns the number of literal input bytes to insert, zero for no extension. */
size_t sh_complete(struct sh_state *shell, const char *text, char *out,
                   size_t capacity, int add_space);
/* The completion hook (complete-hook.c, D-137): at most SH_HOOK_WORDS words
 * after the command word, the last being the word completed. */
enum { SH_HOOK_WORDS = 64 };
/* Whether the literal command word `name` (`length` bytes) has a helper. */
int sh_complete_hook_wanted(const struct sh_state *shell, const char *name, size_t length);
/* Runs the helper with the NULL-terminated `words` and calls `found` for each
 * valid candidate; returns how many there were. */
int sh_complete_hook(struct sh_state *shell, char **words,
                     void (*found)(void *context, const char *name), void *context);
unsigned sh_terminal_columns(void);

#endif
