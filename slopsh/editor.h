#ifndef SLOPSH_EDITOR_H
#define SLOPSH_EDITOR_H

#include "shell.h"

enum line_result {
    LINE_OK, LINE_EOF, LINE_IO_ERROR, LINE_TOO_LONG, LINE_NUL, LINE_INTERRUPTED,
    LINE_NO_EDITOR
};

enum { SH_HISTORY_MAX = 100 };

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
    struct sh_history history;
};

void sh_history_init(struct sh_history *history, const struct sh_state *shell);
void sh_history_add(struct sh_history *history, const char *text);
void sh_history_free(struct sh_history *history);
enum line_result sh_edit_read(struct sh_editor *edit, struct sh_state *shell,
                              const char *prompt);
void sh_edit_reset(struct sh_editor *edit);
/* Append a parser-requested physical newline. Returns -1 if already at the bound. */
int sh_edit_continue(struct sh_editor *edit);

/* Returns the number of literal input bytes to insert, zero for no extension. */
size_t sh_complete(const struct sh_state *shell, const char *text, char *out,
                   size_t capacity, int add_space);
unsigned sh_terminal_columns(void);

#endif
