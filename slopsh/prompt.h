#ifndef SLOPSH_PROMPT_H
#define SLOPSH_PROMPT_H

#include <stddef.h>

/*
 * Interactive prompt configuration (Stage 5 #9 follow-up, D-101).
 *
 * The prompt is data, not a script: `.slopsh.conf` templates contain tokens that
 * the shell expands without running commands. This keeps startup fast and gives
 * dynamic values (directory, status, duration) control sequences that cannot
 * move the cursor.
 */

enum {
    SH_PROMPT_TEXT_MAX = 2048,
    SH_PROMPT_RIGHT_MAX = 1024,
    SH_PROMPT_LEFT_CELLS_MAX = 200,
    SH_PROMPT_RIGHT_CELLS_MAX = 120
};

enum sh_prompt_status { SH_PROMPT_STATUS_NONZERO, SH_PROMPT_STATUS_ALWAYS,
                        SH_PROMPT_STATUS_NEVER };
enum sh_prompt_duration { SH_PROMPT_DURATION_ON, SH_PROMPT_DURATION_OFF };
enum sh_prompt_colors { SH_PROMPT_COLORS_AUTO, SH_PROMPT_COLORS_ON,
                        SH_PROMPT_COLORS_OFF };

struct sh_prompt {
    char left[SH_PROMPT_TEXT_MAX];
    char right[SH_PROMPT_RIGHT_MAX];
    size_t left_cells;
    size_t right_cells;
};

struct sh_state;
struct sh_editor_config;

/* Copy the current user's name for the prompt; falls back to the numeric uid. */
void sh_prompt_user(char *out, size_t size);
/* Milliseconds from CLOCK_MONOTONIC, or -1 when the clock is unavailable. */
long sh_prompt_monotonic_ms(void);
/* 0 if every byte is printable or a narrow UTF-8 letter and every token is known. */
int sh_prompt_template_check(const char *text);
/* Build the left and right prompt for one read. Both buffers are NUL-terminated. */
void sh_prompt_build(const struct sh_editor_config *config, const struct sh_state *shell,
                     const char *user, struct sh_prompt *prompt);
/* Screen cells in a prompt string; ANSI SGR sequences count zero. */
size_t sh_prompt_cells(const char *text);

#endif
