#include "shell.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK_BYTES = 16384 };

struct sh_arena_block {
    struct sh_arena_block *next;
    size_t used;
    size_t size;
    _Alignas(16) unsigned char data[];
};

/* Returns zeroed memory that lives until sh_arena_free, or NULL with ENOMEM. */
void *sh_arena_alloc(struct sh_arena *arena, size_t size)
{
    struct sh_arena_block *block = arena->blocks;

    if (size == 0 || size > (size_t)-1 - sizeof *block - BLOCK_BYTES - 15) {
        errno = ENOMEM;
        return NULL;
    }
    size = (size + 15) & ~(size_t)15;
    if (block == NULL || block->size - block->used < size) {
        size_t data = size > BLOCK_BYTES ? size : BLOCK_BYTES;
        block = malloc(sizeof *block + data);
        if (block == NULL)
            return NULL;
        block->next = arena->blocks;
        block->used = 0;
        block->size = data;
        arena->blocks = block;
    }
    void *memory = block->data + block->used;
    block->used += size;
    memset(memory, 0, size);
    return memory;
}

void sh_arena_free(struct sh_arena *arena)
{
    while (arena->blocks != NULL) {
        struct sh_arena_block *next = arena->blocks->next;
        free(arena->blocks);
        arena->blocks = next;
    }
}

struct sh_source *sh_source_new(const char *text, size_t length)
{
    struct sh_source *source = malloc(sizeof *source);
    if (source == NULL)
        return NULL;
    source->text = malloc(length + 1);
    if (source->text == NULL) {
        free(source);
        return NULL;
    }
    memcpy(source->text, text, length);
    source->text[length] = '\0';
    source->arena.blocks = NULL;
    source->references = 1;
    return source;
}

void sh_source_hold(struct sh_source *source)
{
    source->references++;
}

void sh_source_release(struct sh_source *source)
{
    if (source == NULL || --source->references != 0)
        return;
    sh_arena_free(&source->arena);
    free(source->text);
    free(source);
}
