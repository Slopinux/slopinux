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
#define USER_ADDR_MAX   0x00007fffffffffffUL /* x86_64 user address space */

typedef struct block {
    size_t magic;
    size_t size;           /* payload bytes */
    struct block *next;
    size_t free;
} block;

/* The payload starts right after the header and must stay 16-byte aligned. */
_Static_assert(sizeof(block) == 32, "block header must be 32 bytes");
_Static_assert(ALIGNMENT % _Alignof(block) == 0, "alignment must suit the header");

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

    if (need > (size_t)-1 - sizeof(block) - ALIGNMENT)
        return;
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
    unsigned long current_u;
    unsigned long chunk;
    unsigned long wanted;
    unsigned long got;
    long newbrk;
    block *b;

    current = sys_brk(NULL);
    if (slop_syscall_failed(current)) {
        errno = (int)-current;
        return NULL;
    }
    current_u = (unsigned long)current;
    if ((current_u & (ALIGNMENT - 1)) != 0) {
        errno = ENOMEM;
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

    /* Use unsigned address arithmetic: (long)chunk can overflow for huge requests. */
    if (current_u > USER_ADDR_MAX || chunk > USER_ADDR_MAX - current_u) {
        errno = ENOMEM;
        return NULL;
    }
    wanted = current_u + chunk;

    newbrk = sys_brk((void *)wanted);
    if (slop_syscall_failed(newbrk)) {
        errno = ENOMEM;
        return NULL;
    }
    got = (unsigned long)newbrk;
    if (got < current_u + sizeof(block) + need) {
        errno = ENOMEM;
        return NULL;
    }
    if (got > wanted)
        got = wanted;

    b = (block *)current_u;
    b->magic = BLOCK_MAGIC;
    b->size = got - current_u - sizeof(block);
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
        next->size <= (size_t)-1 - sizeof(block) - b->size &&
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
