/*
 * Slopinux single-threaded heap allocator (Stage 2).
 *
 * A first-fit free list over a brk(2)-grown arena. Every block starts with a 32-byte
 * header, so payloads are 16-byte aligned. Blocks are never returned to the kernel;
 * free() coalesces neighbours. This is a small, auditable allocator, not a hardened
 * one: metadata sits next to the payload, so heap overflows are not detected.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "slop_syscall.h"

#define ALIGNMENT       16UL
#define BLOCK_MAGIC     0x534c4f42UL /* "SLOB" */
#define HEAP_CHUNK      (64UL * 1024UL)
#define PAGE_SIZE       4096UL

typedef struct block {
    size_t magic;
    size_t size;           /* payload bytes */
    struct block *next;
    size_t free;
} block;

static block *head;
static block *tail;

static long sys_brk(void *address)
{
    return slop_syscall1(SLOP_SYS_brk, (long)address);
}

static int align_up(size_t size, size_t *out)
{
    if (size > (size_t)-1 - (ALIGNMENT - 1))
        return -1;
    *out = (size + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
    return 0;
}

static void split_block(block *b, size_t need)
{
    block *rest;

    if (b->size < need + sizeof(block) + ALIGNMENT)
        return;

    rest = (block *)((unsigned char *)(b + 1) + need);
    rest->magic = BLOCK_MAGIC;
    rest->size = b->size - need - sizeof(block);
    rest->next = b->next;
    rest->free = 1;

    b->size = need;
    b->next = rest;
    if (tail == b)
        tail = rest;
}

static block *extend_heap(size_t need)
{
    long current;
    long newbrk;
    size_t chunk;
    block *b;

    current = sys_brk(NULL);
    if (slop_syscall_failed(current)) {
        errno = (int)-current;
        return NULL;
    }
    if (need > (size_t)-1 - sizeof(block)) {
        errno = ENOMEM;
        return NULL;
    }

    chunk = need + sizeof(block);
    if (chunk < HEAP_CHUNK)
        chunk = HEAP_CHUNK;
    if (chunk > (size_t)-1 - (PAGE_SIZE - 1)) {
        errno = ENOMEM;
        return NULL;
    }
    chunk = (chunk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    newbrk = sys_brk((void *)(current + (long)chunk));
    if (slop_syscall_failed(newbrk) || newbrk < current + (long)chunk) {
        errno = ENOMEM;
        return NULL;
    }

    b = (block *)current;
    b->magic = BLOCK_MAGIC;
    b->size = (size_t)(newbrk - current) - sizeof(block);
    b->next = NULL;
    b->free = 1;

    if (tail != NULL)
        tail->next = b;
    else
        head = b;
    tail = b;
    return b;
}

static void coalesce(void)
{
    block *b = head;

    while (b != NULL && b->next != NULL) {
        block *next = b->next;

        if (b->free && next->free) {
            b->size += sizeof(block) + next->size;
            b->next = next->next;
            if (tail == next)
                tail = b;
        } else {
            b = next;
        }
    }
}

void *malloc(size_t size)
{
    size_t need;
    block *b;

    if (size == 0)
        return NULL;
    if (align_up(size, &need) != 0) {
        errno = ENOMEM;
        return NULL;
    }

    for (b = head; b != NULL; b = b->next) {
        if (b->free && b->size >= need) {
            split_block(b, need);
            b->free = 0;
            return b + 1;
        }
    }

    b = extend_heap(need);
    if (b == NULL)
        return NULL;
    split_block(b, need);
    b->free = 0;
    return b + 1;
}

void free(void *ptr)
{
    block *b;

    if (ptr == NULL)
        return;

    b = (block *)ptr - 1;
    if (b->magic != BLOCK_MAGIC) {
        errno = EINVAL;
        return;
    }
    b->free = 1;
    coalesce();
}

void *calloc(size_t nmemb, size_t size)
{
    size_t total;
    void *ptr;

    if (nmemb != 0 && size > (size_t)-1 / nmemb) {
        errno = ENOMEM;
        return NULL;
    }
    total = nmemb * size;
    ptr = malloc(total);
    if (ptr != NULL)
        memset(ptr, 0, total);
    return ptr;
}

void *realloc(void *ptr, size_t size)
{
    block *b;
    block *next;
    size_t need;
    void *replacement;
    size_t copy;

    if (ptr == NULL)
        return malloc(size);
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    if (align_up(size, &need) != 0) {
        errno = ENOMEM;
        return NULL;
    }

    b = (block *)ptr - 1;
    if (b->magic != BLOCK_MAGIC) {
        errno = EINVAL;
        return NULL;
    }

    if (b->size >= need) {
        split_block(b, need);
        return ptr;
    }

    next = b->next;
    if (next != NULL && next->free &&
        b->size + sizeof(block) + next->size >= need) {
        b->size += sizeof(block) + next->size;
        b->next = next->next;
        if (tail == next)
            tail = b;
        split_block(b, need);
        return ptr;
    }

    replacement = malloc(size);
    if (replacement == NULL)
        return NULL;
    copy = b->size < size ? b->size : size;
    memcpy(replacement, ptr, copy);
    free(ptr);
    return replacement;
}
