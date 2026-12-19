/*
 * The capped arena of arena.h. Small requests are carved from 64 KiB chunks; a
 * request larger than a quarter chunk gets a block of its own, so a large file or
 * output buffer does not waste the rest of a chunk.
 */

#include <stdlib.h>

#include "arena.h"

#define CHUNK_DATA 65536u
#define ALIGNMENT 16u

struct cc_chunk {
    struct cc_chunk *next;
    size_t size; /* usable bytes after the header */
    size_t off;  /* bytes handed out */
};

static size_t header_size(void)
{
    return (sizeof(struct cc_chunk) + ALIGNMENT - 1u) & ~(size_t)(ALIGNMENT - 1u);
}

void cc_arena_init(struct cc_arena *arena, size_t limit)
{
    arena->head = NULL;
    arena->used = 0;
    arena->limit = limit;
}

static struct cc_chunk *new_chunk(struct cc_arena *arena, size_t size)
{
    struct cc_chunk *chunk;
    size_t total;

    if (size > (size_t)-1 - header_size())
        return NULL;
    total = header_size() + size;
    if (arena->used > arena->limit || total > arena->limit - arena->used)
        return NULL;
    chunk = malloc(total);
    if (chunk == NULL)
        return NULL;
    arena->used += total;
    chunk->next = NULL;
    chunk->size = size;
    chunk->off = 0;
    return chunk;
}

void *cc_arena_alloc(struct cc_arena *arena, size_t size)
{
    struct cc_chunk *chunk = arena->head;
    size_t need;
    char *p;

    if (size == 0)
        size = 1;
    if (size > (size_t)-1 - (ALIGNMENT - 1u))
        return NULL;
    need = (size + ALIGNMENT - 1u) & ~(size_t)(ALIGNMENT - 1u);
    if (chunk == NULL || chunk->size - chunk->off < need) {
        if (need > CHUNK_DATA / 4u) {
            struct cc_chunk *block = new_chunk(arena, need);

            if (block == NULL)
                return NULL;
            block->off = need;
            if (chunk != NULL) {
                block->next = chunk->next;
                chunk->next = block;
            } else {
                arena->head = block;
            }
            return (char *)block + header_size();
        }
        chunk = new_chunk(arena, CHUNK_DATA);
        if (chunk == NULL)
            return NULL;
        chunk->next = arena->head;
        arena->head = chunk;
    }
    p = (char *)chunk + header_size() + chunk->off;
    chunk->off += need;
    return p;
}

void cc_arena_release(struct cc_arena *arena)
{
    struct cc_chunk *chunk = arena->head;

    while (chunk != NULL) {
        struct cc_chunk *next = chunk->next;

        free(chunk);
        chunk = next;
    }
    arena->head = NULL;
    arena->used = 0;
}
