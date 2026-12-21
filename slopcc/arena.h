#ifndef SLOPCC_ARENA_H
#define SLOPCC_ARENA_H

/*
 * slopcc memory: one arena per translation unit (docs/slopcc/README.md, "Memory and limits").
 * Every allocation of the compiler comes from an arena whose total size is capped, so
 * hostile input ends with a diagnostic instead of exhausting the machine. Nothing is
 * freed individually; cc_arena_release() returns everything at once.
 */

#include <stddef.h>

struct cc_chunk;

struct cc_arena {
    struct cc_chunk *head; /* chunk being filled; large blocks are linked after it */
    size_t used;           /* bytes obtained from malloc, headers included */
    size_t limit;          /* cap on `used` */
};

void cc_arena_init(struct cc_arena *arena, size_t limit);

/* 16-byte aligned, uninitialised; NULL when the limit or malloc says no. */
void *cc_arena_alloc(struct cc_arena *arena, size_t size);

/* Frees every block. The arena can be used again afterwards. */
void cc_arena_release(struct cc_arena *arena);

#endif
