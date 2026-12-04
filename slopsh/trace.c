#include "shell.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * `set -x` trace lines (D-036). A line is collected in memory and written with a
 * single write(2), so lines from pipeline stages tracing at the same time do not
 * interleave (PR #33 review). If memory runs out the line is dropped: tracing is
 * a diagnostic and must not make the command fail.
 */

static void add(struct sh_trace *trace, const char *text, size_t length)
{
    if (trace->failed)
        return;
    if (trace->length + length > trace->capacity) {
        size_t capacity = trace->capacity == 0 ? 128 : trace->capacity;
        while (capacity < trace->length + length && capacity < ((size_t)-1) / 2)
            capacity *= 2;
        if (capacity < trace->length + length) {
            trace->failed = 1;
            return;
        }
        char *text_copy = realloc(trace->text, capacity);
        if (text_copy == NULL) {
            trace->failed = 1;
            return;
        }
        trace->text = text_copy;
        trace->capacity = capacity;
    }
    memcpy(trace->text + trace->length, text, length);
    trace->length += length;
}

void sh_trace_start(struct sh_trace *trace, const struct sh_state *shell)
{
    const char *prompt = sh_getvar(shell, "PS4");
    *trace = (struct sh_trace){0};
    if (prompt == NULL)
        prompt = "+ ";
    add(trace, prompt, strlen(prompt));
}

void sh_trace_text(struct sh_trace *trace, const char *text)
{
    add(trace, text, strlen(text));
}

/* A word, quoted when the shell would read it differently, after `before` (if
 * not NUL). */
void sh_trace_word(struct sh_trace *trace, const char *word, char before)
{
    int plain = *word != '\0';
    for (const char *c = word; plain && *c != '\0'; c++)
        plain = strchr("_-./:=,+@%^", *c) != NULL ||
            (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
    if (before != '\0')
        add(trace, &before, 1);
    if (plain) {
        add(trace, word, strlen(word));
        return;
    }
    add(trace, "'", 1);
    for (const char *c = word; *c != '\0'; c++) {
        if (*c == '\'')
            add(trace, "'\\''", 4);
        else
            add(trace, c, 1);
    }
    add(trace, "'", 1);
}

/* Ends the line and writes it; the caller still calls sh_trace_discard. */
void sh_trace_finish(struct sh_trace *trace)
{
    add(trace, "\n", 1);
    for (size_t offset = 0; !trace->failed && offset < trace->length;) {
        ssize_t written = write(2, trace->text + offset, trace->length - offset);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        offset += (size_t)written;
    }
}

void sh_trace_discard(struct sh_trace *trace)
{
    free(trace->text);
    *trace = (struct sh_trace){0};
}
