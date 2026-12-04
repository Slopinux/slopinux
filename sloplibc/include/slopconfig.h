#ifndef SLOP_CONFIG_H
#define SLOP_CONFIG_H

#include <stddef.h>

/*
 * Shared `key = value` configuration parser (Stage 6 #6, D-048).
 *
 * Syntax:
 *   - one entry per line, `key = value`; the first '=' separates them;
 *   - spaces, tabs and a trailing CR around the key and value are trimmed;
 *   - a line whose first non-blank character is '#' is a comment, as is a blank line;
 *   - '#' elsewhere and quotes have no special meaning: values are verbatim text;
 *   - repeated keys are delivered in file order; the parser does not merge or reject
 *     them (a consumer that accepts one occurrence must enforce that itself);
 *   - embedded NUL bytes, an empty key and a line without '=' are errors.
 *
 * Limits: a file is at most SLOP_CONFIG_MAX_FILE bytes and a line (without its newline)
 * is at most SLOP_CONFIG_MAX_LINE bytes. The whole regular file is read into a bounded
 * heap buffer. Symlinks are followed; a FIFO, device or directory is rejected without
 * blocking. The parser has no static state.
 *
 * The callback receives pointers into parser-owned storage that are valid only for the
 * duration of the call. It returns 0 to continue, or non-zero to stop; the parser then
 * returns 1 without touching `error`, because the callback owns that diagnostic.
 *
 * `slop_config_parse_file` and `slop_config_parse_buffer` return 0 when every line was
 * delivered, 1 when the callback stopped the parse, or -1 with `errno` set on a read or
 * syntax error. On -1, `error` (when non-NULL and `error_size` > 0) holds a
 * `path[:line]: message` diagnostic, truncated if necessary to fit.
 */

#define SLOP_CONFIG_MAX_FILE 65535UL
#define SLOP_CONFIG_MAX_LINE 4096UL

struct slop_config_entry {
    const char *path;
    size_t line;
    char *key;
    char *value;
};

typedef int (*slop_config_callback)(void *context,
                                    const struct slop_config_entry *entry);

int slop_config_parse_file(const char *path, slop_config_callback callback,
                           void *context, char *error, size_t error_size);

/* Parse `size` bytes from `buffer`; `path` is used for diagnostics only. */
int slop_config_parse_buffer(const char *path, const char *buffer, size_t size,
                             slop_config_callback callback, void *context,
                             char *error, size_t error_size);

#endif
