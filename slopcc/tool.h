#ifndef SLOPCC_TOOL_H
#define SLOPCC_TOOL_H

/*
 * What slopld and sloparc share (docs/slopcc/README.md §10): diagnostics, the capped
 * arena every allocation comes from, a growing byte buffer, and reading and writing
 * whole files. Both tools read untrusted input; every size computed from it goes
 * through the overflow-checked helpers here.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "arena.h"

/* Errors after which a tool stops. */
#define TOOL_MAX_ERRORS 20u
/* The arena cap of the commands (the fuzz drivers pass a smaller one). */
#define TOOL_ARENA_LIMIT ((size_t)256 << 20)
/* Largest input file (object or archive). */
#define TOOL_MAX_FILE ((size_t)64 << 20)

struct tool {
    const char *name;      /* "slopld" or "sloparc", the prefix of every diagnostic */
    FILE *diag;            /* where diagnostics go; NULL counts them only */
    struct cc_arena arena;
    unsigned errors;       /* diagnostics given */
    int fatal;             /* the memory limit or the error limit was reached */
};

void tool_init(struct tool *t, const char *name, FILE *diag, size_t arena_limit);
void tool_release(struct tool *t);

/* `NAME: error: MESSAGE`, with control bytes of MESSAGE written as \xNN. After TOOL_MAX_ERRORS errors a last line says so and
   t->fatal is set; later errors are counted but not printed. */
void tool_error(struct tool *t, const char *fmt, ...);
/* Writes `s` with its control bytes as \xNN: names come from input files and the
   command line, and must neither end a diagnostic's line nor drive the terminal. */
void tool_put_escaped(FILE *f, const char *s);
void tool_verror(struct tool *t, const char *fmt, va_list ap);

/* Allocation from the arena; NULL after reporting the memory limit (once). Arrays are
   checked for overflow of n * size. tool_zalloc clears the memory. */
void *tool_alloc(struct tool *t, size_t size);
void *tool_zalloc(struct tool *t, size_t size);
void *tool_array(struct tool *t, size_t n, size_t size);
char *tool_strdup(struct tool *t, const char *s);

/* Overflow-checked arithmetic: 0 on overflow, else 1 and *out set. */
int size_add(size_t a, size_t b, size_t *out);
int u64_add(uint64_t a, uint64_t b, uint64_t *out);
/* Round v up to a multiple of align (a power of two); 0 on overflow. */
int u64_align(uint64_t v, uint64_t align, uint64_t *out);
int is_pow2(uint64_t v);

/* Reads a whole regular file of at most `max` bytes into the arena. On failure gives
   the diagnostic `cannot read PATH: REASON` and returns 0. */
int tool_read_file(struct tool *t, const char *path, size_t max,
                   unsigned char **data, size_t *size);

/* What writing to a path would replace: the file it names now (following symbolic
   links), and the directory entry (its directory's identity and the last component). */
struct tool_target {
    int has_file, has_entry;
    unsigned long long dev, ino;          /* the file, if has_file */
    unsigned long long dir_dev, dir_ino;  /* its directory, if has_entry */
    const char *base;                     /* the last component, if has_entry */
};

/* Fills `x` for `path` (stat(2) of the path and of its directory; a path that does not
   exist yet has no file part). 0 only when the memory limit was reached. */
int tool_target_of(struct tool *t, const char *path, struct tool_target *x);
/* 1 if the two name the same file or the same directory entry. */
int tool_same_target(const struct tool_target *a, const struct tool_target *b);

/* Writes `size` bytes to a new file `path`, created with `mode` (less the umask). With
   `replace` an existing `path` is unlinked first; without it an existing `path` is an
   error. On failure gives a diagnostic, removes what was written and returns 0. */
int tool_write_file(struct tool *t, const char *path, const void *data, size_t size,
                    unsigned mode, int replace);

/* A growing byte buffer in the arena. After a failed allocation `failed` is set and
   further writes are ignored. */
struct buf {
    struct tool *t;
    unsigned char *data;
    size_t len, cap;
    int failed;
};

void buf_init(struct buf *b, struct tool *t);
void buf_put(struct buf *b, const void *p, size_t n);
void buf_puts(struct buf *b, const char *s);
void buf_printf(struct buf *b, const char *fmt, ...);
/* Appends zero bytes until len is a multiple of align. */
void buf_pad(struct buf *b, size_t align);

#endif
