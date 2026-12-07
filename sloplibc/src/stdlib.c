/*
 * Slopinux single-threaded heap allocator (Stage 2).
 *
 * A first-fit free list over a brk(2)-grown arena. Every block starts with a header,
 * so payloads are 16-byte aligned. Blocks are never returned to the kernel; the default
 * build coalesces neighbours. This is a small, auditable allocator, not a hardened one:
 * metadata sits next to the payload, so heap overflows are not detected in the default
 * build.
 *
 * Build with -DSLOP_MALLOC_DEBUG=1 for the debug mode used by the tests: 16-byte guard
 * canaries surround every payload, freed payloads are poisoned, coalescing is skipped so
 * each freed block keeps its poison, and an invalid free, double free, canary overwrite
 * or write into freed memory prints a diagnostic and exits with status 134.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "slop_syscall.h"

#define ALIGNMENT       16UL
#define BLOCK_MAGIC     0x534c4f42UL /* "SLOB" */
#define HEAP_CHUNK      (64UL * 1024UL)
#define PAGE_SIZE       4096UL
#define USER_ADDR_MAX   0x00007fffffffffffUL /* x86_64 user address space */

#ifdef SLOP_MALLOC_DEBUG
#define CANARY_SIZE     16UL
#define BLOCK_HEADER    48UL
#define DEBUG_POISON    0xDDU
#define DEBUG_CANARY    0xA5U
#else
#define BLOCK_HEADER    32UL
#endif

typedef struct block {
    size_t magic;
    size_t size;           /* payload area bytes (debug: canaries included) */
    struct block *next;
    size_t free;
#ifdef SLOP_MALLOC_DEBUG
    size_t user_size;      /* aligned user bytes; 0 for a never-used free block */
    size_t requested;      /* exact requested bytes; canary starts here */
#endif
} block;

/* The payload starts right after the header and must stay 16-byte aligned. */
#ifdef SLOP_MALLOC_DEBUG
_Static_assert(sizeof(block) == 48, "debug block header must be 48 bytes");
#else
_Static_assert(sizeof(block) == 32, "block header must be 32 bytes");
#endif
_Static_assert(ALIGNMENT % _Alignof(block) == 0, "alignment must suit the header");

static block *head;
static block *tail;

#ifdef SLOP_MALLOC_TEST
/*
 * Test-only instrumentation (D-121), compiled only into the malloc-test programs with
 * -DSLOP_MALLOC_TEST=1, never into a library: a count of the block headers the
 * allocator examines, the freed bytes the debug build re-checks, and a simulated brk
 * limit. The tests declare these themselves; no public header does.
 */
unsigned long slop_malloc_test_visits;
unsigned long slop_malloc_test_poison_bytes;
unsigned long slop_malloc_test_brk_limit;
static unsigned long test_brk_base;
#define TEST_VISIT() (slop_malloc_test_visits++)
#else
#define TEST_VISIT() ((void)0)
#endif

#ifdef SLOP_MALLOC_DEBUG
static size_t text_len(const char *text)
{
    size_t length = 0;

    while (text[length] != '\0')
        length++;
    return length;
}

/* Called from the allocator on detected corruption; does not allocate. */
static void heap_fatal(const char *what)
{
    static const char prefix[] = "sloplibc: heap corruption detected: ";
    static const char newline[] = "\n";

    (void)!write(2, prefix, sizeof prefix - 1);
    (void)!write(2, what, text_len(what));
    (void)!write(2, newline, sizeof newline - 1);
    _exit(134);
}
#endif

static unsigned char *block_payload(block *b)
{
    return (unsigned char *)b + BLOCK_HEADER;
}

static block *block_from_user(void *ptr)
{
#ifdef SLOP_MALLOC_DEBUG
    return (block *)((unsigned char *)ptr - BLOCK_HEADER - CANARY_SIZE);
#else
    return (block *)((unsigned char *)ptr - BLOCK_HEADER);
#endif
}

#ifdef SLOP_MALLOC_DEBUG
static void debug_canary_init(block *b)
{
    memset(block_payload(b), DEBUG_CANARY, CANARY_SIZE);
    memset(block_payload(b) + CANARY_SIZE + b->requested, DEBUG_CANARY,
           b->size - CANARY_SIZE - b->requested);
}

static void debug_canary_check(block *b)
{
    const unsigned char *before = block_payload(b);
    const unsigned char *after = block_payload(b) + CANARY_SIZE + b->requested;
    size_t after_len = b->size - CANARY_SIZE - b->requested;
    size_t i;

    for (i = 0; i < CANARY_SIZE; i++) {
        if (before[i] != DEBUG_CANARY)
            heap_fatal("guard canary overwritten");
    }
    for (i = 0; i < after_len; i++) {
        if (after[i] != DEBUG_CANARY)
            heap_fatal("guard canary overwritten");
    }
}

static void debug_poison(block *b)
{
    memset(block_payload(b), DEBUG_POISON, b->size);
}

static void debug_poison_check(block *b)
{
    const unsigned char *payload = block_payload(b);
    size_t i;

#ifdef SLOP_MALLOC_TEST
    slop_malloc_test_poison_bytes += b->size;
#endif
    for (i = 0; i < b->size; i++) {
        if (payload[i] != DEBUG_POISON)
            heap_fatal("write to freed memory");
    }
}

static void debug_check_free_blocks(void)
{
    block *b;

    for (b = head; b != NULL; b = b->next) {
        TEST_VISIT();
        if (b->free && b->user_size != 0)
            debug_poison_check(b);
    }
}
#endif

static long sys_brk(void *address)
{
#ifdef SLOP_MALLOC_TEST
    long current = slop_syscall1(SLOP_SYS_brk, 0);

    if (slop_syscall_failed(current))
        return current;
    if (test_brk_base == 0)
        test_brk_base = (unsigned long)current;
    /* A refused brk(2) returns the unchanged break, as the kernel does. */
    if (address != NULL && slop_malloc_test_brk_limit != 0 &&
        (unsigned long)address > test_brk_base + slop_malloc_test_brk_limit)
        return current;
#endif
    return slop_syscall1(SLOP_SYS_brk, (long)address);
}

static int align_up(size_t size, size_t *out)
{
    if (size > (size_t)-1 - (ALIGNMENT - 1))
        return -1;
    *out = (size + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
    return 0;
}

static int size_to_area(size_t size, size_t *user, size_t *area)
{
    if (align_up(size, user) != 0)
        return -1;
#ifdef SLOP_MALLOC_DEBUG
    if (*user > (size_t)-1 - 2 * CANARY_SIZE)
        return -1;
    *area = *user + 2 * CANARY_SIZE;
#else
    *area = *user;
#endif
    return 0;
}

static void split_block(block *b, size_t need)
{
    block *rest;

    if (need > (size_t)-1 - BLOCK_HEADER - ALIGNMENT)
        return;
    if (b->size < need + BLOCK_HEADER + ALIGNMENT)
        return;

    rest = (block *)((unsigned char *)b + BLOCK_HEADER + need);
    rest->magic = BLOCK_MAGIC;
    rest->size = b->size - need - BLOCK_HEADER;
    rest->next = b->next;
    rest->free = 1;
#ifdef SLOP_MALLOC_DEBUG
    rest->user_size = 0;
    rest->requested = 0;
#endif

    b->size = need;
    b->next = rest;
    if (tail == b)
        tail = rest;
}

static block *extend_heap(size_t area)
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
    if (area > (size_t)-1 - BLOCK_HEADER) {
        errno = ENOMEM;
        return NULL;
    }

    chunk = area + BLOCK_HEADER;
    if (chunk < HEAP_CHUNK)
        chunk = HEAP_CHUNK;
    if (chunk > (size_t)-1 - (PAGE_SIZE - 1)) {
        errno = ENOMEM;
        return NULL;
    }
    chunk = (chunk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    /* Unsigned address arithmetic: (long)chunk can overflow for huge requests. */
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
    if (got < current_u + BLOCK_HEADER + area) {
        errno = ENOMEM;
        return NULL;
    }
    if (got > wanted)
        got = wanted;

    b = (block *)current_u;
    b->magic = BLOCK_MAGIC;
    b->size = got - current_u - BLOCK_HEADER;
    b->next = NULL;
    b->free = 1;
#ifdef SLOP_MALLOC_DEBUG
    b->user_size = 0;
    b->requested = 0;
#endif

    if (tail != NULL)
        tail->next = b;
    else
        head = b;
    tail = b;
    return b;
}

#ifndef SLOP_MALLOC_DEBUG
static void coalesce(void)
{
    block *b = head;

    while (b != NULL && b->next != NULL) {
        block *next = b->next;

        TEST_VISIT();
        if (b->free && next->free) {
            b->size += BLOCK_HEADER + next->size;
            b->next = next->next;
            if (tail == next)
                tail = b;
        } else {
            b = next;
        }
    }
}
#endif

static void *take_block(block *b, size_t requested, size_t user)
{
#ifdef SLOP_MALLOC_DEBUG
    b->user_size = user;
    b->requested = requested;
    debug_canary_init(b);
    return block_payload(b) + CANARY_SIZE;
#else
    (void)requested;
    (void)user;
    return block_payload(b);
#endif
}

void *malloc(size_t size)
{
    size_t user;
    size_t area;
    block *b;

    if (size == 0)
        return NULL;
    if (size_to_area(size, &user, &area) != 0) {
        errno = ENOMEM;
        return NULL;
    }

#ifdef SLOP_MALLOC_DEBUG
    debug_check_free_blocks();
#endif

    for (b = head; b != NULL; b = b->next) {
        TEST_VISIT();
        if (b->free && b->size >= area) {
#ifdef SLOP_MALLOC_DEBUG
            if (b->user_size != 0)
                debug_poison_check(b);
#endif
            split_block(b, area);
            b->free = 0;
            return take_block(b, size, user);
        }
    }

    b = extend_heap(area);
    if (b == NULL)
        return NULL;
    split_block(b, area);
    b->free = 0;
    return take_block(b, size, user);
}

void free(void *ptr)
{
    block *b;

    if (ptr == NULL)
        return;

#ifdef SLOP_MALLOC_DEBUG
    debug_check_free_blocks();
#endif

    b = block_from_user(ptr);
    if (b->magic != BLOCK_MAGIC) {
#ifdef SLOP_MALLOC_DEBUG
        heap_fatal("invalid free");
#else
        return; /* undefined behaviour; stay silent like a normal free() */
#endif
    }
#ifdef SLOP_MALLOC_DEBUG
    if (b->free)
        heap_fatal("double free");
    debug_canary_check(b);
    debug_poison(b);
#endif
    b->free = 1;
#ifndef SLOP_MALLOC_DEBUG
    coalesce();
#endif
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
    size_t user;
    size_t area;
    size_t old_user;
    void *replacement;
    size_t copy;

    if (ptr == NULL)
        return malloc(size);
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    if (size_to_area(size, &user, &area) != 0) {
        errno = ENOMEM;
        return NULL;
    }

    b = block_from_user(ptr);
    if (b->magic != BLOCK_MAGIC) {
#ifdef SLOP_MALLOC_DEBUG
        heap_fatal("invalid realloc");
#else
        errno = EINVAL;
        return NULL;
#endif
    }
#ifdef SLOP_MALLOC_DEBUG
    debug_check_free_blocks();
    if (b->free)
        heap_fatal("realloc of freed memory");
    debug_canary_check(b);
    old_user = b->requested;
#else
    old_user = b->size;
#endif

    if (b->size >= area) {
        split_block(b, area);
#ifdef SLOP_MALLOC_DEBUG
        b->user_size = user;
        b->requested = size;
        debug_canary_init(b);
#endif
        return ptr;
    }

    next = b->next;
    if (next != NULL && next->free &&
        next->size <= (size_t)-1 - BLOCK_HEADER - b->size &&
        b->size + BLOCK_HEADER + next->size >= area) {
#ifdef SLOP_MALLOC_DEBUG
        if (next->user_size != 0)
            debug_poison_check(next);
#endif
        b->size += BLOCK_HEADER + next->size;
        b->next = next->next;
        if (tail == next)
            tail = b;
        split_block(b, area);
#ifdef SLOP_MALLOC_DEBUG
        b->user_size = user;
        b->requested = size;
        debug_canary_init(b);
#endif
        return ptr;
    }

    replacement = malloc(size);
    if (replacement == NULL)
        return NULL;
    copy = old_user < size ? old_user : size;
    memcpy(replacement, ptr, copy);
    free(ptr);
    return replacement;
}

#ifdef SLOP_MALLOC_TEST
/* The arena: from the break at the first allocation to the end of the last block. */
void slop_malloc_test_heap(unsigned long *base, unsigned long *end)
{
    *base = test_brk_base;
    *end = tail != NULL ? (unsigned long)block_payload(tail) + tail->size : test_brk_base;
}

/* The largest free payload area (debug: canaries included), 0 if none. */
size_t slop_malloc_test_largest_free(void)
{
    size_t largest = 0;
    block *b;

    for (b = head; b != NULL; b = b->next) {
        if (b->free && b->size > largest)
            largest = b->size;
    }
    return largest;
}

/*
 * Walks every block and checks the invariants of this design: valid magic, sizes that
 * are positive multiples of 16, blocks laid out back to back from the first to the last
 * and the tail pointer. Returns 0, or the number of the first failed check.
 */
int slop_malloc_test_check(void)
{
    block *b;

    for (b = head; b != NULL; b = b->next) {
        if (b->magic != BLOCK_MAGIC)
            return 1;
        if (b->size == 0 || (b->size & (ALIGNMENT - 1)) != 0)
            return 2;
        if (b->next != NULL && (unsigned char *)b->next != block_payload(b) + b->size)
            return 3;
        if (b->next == NULL && b != tail)
            return 4;
    }
    return 0;
}
#endif
