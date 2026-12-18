/*
 * Slopinux mutex-protected heap allocator (D-013, D-121, D-157).
 *
 * One arena grown with brk(2). Every block starts with a header holding its payload
 * size and the payload size of the block physically before it (a boundary tag), so
 * free() reaches both neighbours in constant time. Free blocks sit on doubly linked
 * lists, one per size class, with a bitmap of the non-empty lists. malloc() tries a few
 * blocks of the request's own class, then takes the first block of the first non-empty
 * class whose blocks all fit, then a free last block that fits, and otherwise grows the
 * heap. Requests of 64 KiB or more are cut from the top of a free block,
 * smaller ones from its bottom. The default build merges a freed block with its free
 * neighbours at once, so no two free blocks are adjacent. Payloads are 16-byte aligned.
 * Memory is never returned to the kernel.
 *
 * Metadata sits next to the payload, so a heap overflow can reach it. Every header and
 * list link is checked against the arena bounds and its neighbours before it is used to
 * compute an address or written through; an inconsistency prints a diagnostic and
 * exits with status 134 (D-121). A pointer that is not a block (outside the arena,
 * misaligned, wrong magic) and a second free of a block are silent no-ops in the
 * default build, as D-013 specifies.
 *
 * Files: this one; malloc-debug.h, the debug-mode checks; malloc-test-hooks.h, the
 * test-only hooks. Both headers are included only here, so each build is one unit.
 *
 * Build with -DSLOP_MALLOC_DEBUG=1 for the debug mode used by the tests: 16-byte guard
 * canaries surround every payload, freed payloads are poisoned, coalescing is skipped so
 * each freed block keeps its poison, every call re-checks the poison of every freed
 * block, and an invalid free, double free, canary overwrite or write into freed memory
 * prints a diagnostic and exits with status 134.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mutex.h"
#include "slop_syscall.h"

#define ALIGNMENT       16UL
#define BLOCK_MAGIC     0x534c4f42UL /* "SLOB" */
#define HEAP_CHUNK      (64UL * 1024UL)
#define PAGE_SIZE       4096UL
#define USER_ADDR_MAX   0x00007fffffffffffUL /* x86_64 user address space */

/*
 * Size classes: 16..240 bytes one per 16 bytes, then four per power of two. A payload
 * is below 2^47 (USER_ADDR_MAX), so the largest class is 15 + (46 - 8) * 4 + 3 = 170.
 */
#define SMALL_CLASSES   15UL
#define NUM_CLASSES     171UL
#define MAP_WORDS       ((NUM_CLASSES + 63UL) / 64UL)

#ifdef SLOP_MALLOC_DEBUG
#define CANARY_SIZE     16UL
#define BLOCK_HEADER    64UL
#define DEBUG_POISON    0xDDU
#define DEBUG_POISON_WORD 0xDDDDDDDDDDDDDDDDUL
#define DEBUG_CANARY    0xA5U
#else
#define BLOCK_HEADER    32UL
#endif

typedef struct block {
    size_t magic;
    size_t size;           /* payload bytes (debug: canaries included) */
    size_t prev_size;      /* payload bytes of the block just before; 0 for the first */
    size_t free;
#ifdef SLOP_MALLOC_DEBUG
    size_t user_size;      /* aligned user bytes; 0 for a never-used free block */
    size_t requested;      /* exact requested bytes; canary starts here */
    struct block *links[2]; /* free-list links, kept out of the poisoned payload */
#endif
} block;

/*
 * A free block's list links: the next and previous block of its class. The default
 * build keeps them in the first 16 bytes of the free payload (every payload has at
 * least 16 bytes); the debug build keeps them in the header so the poison stays intact.
 * They are read and written with __builtin_memcpy, which is defined whatever the bytes
 * held before (the same payload holds the program's data while the block is in use).
 */
#define LINK_NEXT 0UL
#define LINK_PREV 1UL
#ifdef SLOP_MALLOC_DEBUG
#define LINK_OFFSET offsetof(block, links)
#else
#define LINK_OFFSET BLOCK_HEADER
#endif

/* The payload starts right after the header and must stay 16-byte aligned. */
#ifdef SLOP_MALLOC_DEBUG
_Static_assert(sizeof(block) == 64, "debug block header must be 64 bytes");
#else
_Static_assert(sizeof(block) == 32, "block header must be 32 bytes");
#endif
_Static_assert(sizeof(block) == BLOCK_HEADER, "BLOCK_HEADER must match the header");
_Static_assert(ALIGNMENT % _Alignof(block) == 0, "alignment must suit the header");
_Static_assert(2 * sizeof(block *) <= ALIGNMENT, "links must fit the smallest payload");

static unsigned long heap_base;   /* address of the first block; 0 before the first */
static unsigned long heap_end;    /* end of the last block: the break this heap set */
static block *last_block;         /* the block that ends at heap_end */
static block *bins[NUM_CLASSES];  /* first free block of each class */
static unsigned long bin_map[MAP_WORDS]; /* bit c set: bins[c] is not empty */

#ifdef SLOP_MALLOC_TEST
/*
 * Test-only instrumentation (D-121), compiled only into the malloc-test programs with
 * -DSLOP_MALLOC_TEST=1, never into a library: a count of the block headers, list nodes
 * and class-bitmap words the allocator examines, the freed bytes the debug build
 * re-checks, and a simulated brk limit. The tests declare these themselves; no public
 * header does.
 */
unsigned long slop_malloc_test_visits;
unsigned long slop_malloc_test_poison_bytes;
unsigned long slop_malloc_test_brk_limit;
static unsigned long test_brk_base;
#define TEST_VISIT() (slop_malloc_test_visits++)
unsigned long slop_malloc_test_call_last;
unsigned long slop_malloc_test_call_max;
static unsigned long test_call_start;
#else
#define TEST_VISIT() ((void)0)
#endif

/* Take the non-recursive arena lock once per public call. Measurement also
 * covers the internal allocate/copy/release steps of a moving realloc. */
static void heap_enter(void)
{
    slop_mutex_lock(&slop_heap_mutex);
#ifdef SLOP_MALLOC_TEST
    test_call_start = slop_malloc_test_visits;
#endif
}

static void heap_leave(void)
{
#ifdef SLOP_MALLOC_TEST
    slop_malloc_test_call_last = slop_malloc_test_visits - test_call_start;
    if (slop_malloc_test_call_last > slop_malloc_test_call_max)
        slop_malloc_test_call_max = slop_malloc_test_call_last;
#endif
    slop_mutex_unlock(&slop_heap_mutex);
}

static size_t text_len(const char *text)
{
    size_t length = 0;

    while (text[length] != '\0')
        length++;
    return length;
}

/* Called on detected corruption, in both builds; does not allocate. */
static _Noreturn void heap_fatal(const char *what)
{
    static const char prefix[] = "sloplibc: heap corruption detected: ";
    static const char newline[] = "\n";

    (void)!write(2, prefix, sizeof prefix - 1);
    (void)!write(2, what, text_len(what));
    (void)!write(2, newline, sizeof newline - 1);
    _exit(134);
}

static unsigned char *block_payload(block *b)
{
    return (unsigned char *)b + BLOCK_HEADER;
}

static unsigned long block_addr(const block *b)
{
    return (unsigned long)b;
}

/*
 * Whether a block header (and the 16 bytes of payload every block has) can start at
 * `address`: 16-byte aligned and inside the arena. Addresses are compared as integers,
 * never as pointers into different objects.
 */
static int arena_holds(unsigned long address)
{
    return heap_base != 0 && (address & (ALIGNMENT - 1)) == 0 && address >= heap_base &&
           address < heap_end && heap_end - address >= BLOCK_HEADER + ALIGNMENT;
}

/* Whether b's own header is well-formed: magic, size, and both ends inside the arena. */
static int header_sane(const block *b)
{
    unsigned long a = block_addr(b);

    if (b->magic != BLOCK_MAGIC || b->size < ALIGNMENT || (b->size & (ALIGNMENT - 1)) != 0)
        return 0;
    if (b->size > heap_end - a - BLOCK_HEADER)
        return 0;
    if (a == heap_base)
        return b->prev_size == 0;
    return b->prev_size >= ALIGNMENT && (b->prev_size & (ALIGNMENT - 1)) == 0 &&
           b->prev_size <= a - heap_base - BLOCK_HEADER;
}

/*
 * The block physically after b, or NULL if b is the last. This is where b's size is
 * checked against what follows it: the next block must hold b's size as its previous
 * size, and only last_block may end at heap_end. b's own header must be sane.
 */
static block *next_block(block *b)
{
    unsigned long a = block_addr(b) + BLOCK_HEADER + b->size;
    block *n;

    if (a == heap_end) {
        if (b != last_block)
            heap_fatal("boundary tags do not match");
        return NULL;
    }
    TEST_VISIT();
    if (!arena_holds(a))
        heap_fatal("block size points outside the heap");
    n = (block *)a;
    if (!header_sane(n) || n->prev_size != b->size)
        heap_fatal("boundary tags do not match");
    return n;
}

/* The block physically before b, or NULL if b is the first; checked against b. */
static block *prev_block(block *b)
{
    unsigned long a;
    block *p;

    if (block_addr(b) == heap_base)
        return NULL;
    TEST_VISIT();
    a = block_addr(b) - BLOCK_HEADER - b->prev_size;
    if (!arena_holds(a))
        heap_fatal("previous size points outside the heap");
    p = (block *)a;
    if (!header_sane(p) || p->size != b->prev_size)
        heap_fatal("boundary tags do not match");
    return p;
}

/* Records b's size in the block after it, or b as the last block. */
static void update_following(block *b)
{
    unsigned long a = block_addr(b) + BLOCK_HEADER + b->size;

    if (a == heap_end)
        last_block = b;
    else
        ((block *)a)->prev_size = b->size;
}

/* ---- size classes and free lists -------------------------------------------------- */

static unsigned long floor_log2(size_t size)
{
    return 63UL - (unsigned long)__builtin_clzl(size);
}

/*
 * The class of a payload size. Every caller passes a checked size (a multiple of 16,
 * at least 16, below 2^47); the result is still clamped to the table, so no header
 * value can index outside bins[] or bin_map[].
 */
static size_t size_class(size_t size)
{
    unsigned long k;
    size_t c;

    if (size < 256)
        return size < ALIGNMENT ? 0 : size / ALIGNMENT - 1;
    k = floor_log2(size);
    c = SMALL_CLASSES + (k - 8) * 4 + ((size >> (k - 2)) & 3);
    return c < NUM_CLASSES ? c : NUM_CLASSES - 1;
}

/* Whether every block of size_class(size) holds `size` bytes: size is a class's minimum. */
static int class_fits_all(size_t size)
{
    return size < 256 || (size & ((1UL << (floor_log2(size) - 2)) - 1)) == 0;
}

static block *link_get(block *b, unsigned long which)
{
    block *value;

    __builtin_memcpy(&value, (unsigned char *)b + LINK_OFFSET + which * sizeof value,
                     sizeof value);
    return value;
}

static void link_set(block *b, unsigned long which, block *value)
{
    __builtin_memcpy((unsigned char *)b + LINK_OFFSET + which * sizeof value, &value,
                     sizeof value);
}

/* A list link must be NULL or a free block's header inside the arena. */
static int link_sane(const block *b)
{
    return b == NULL || (arena_holds(block_addr(b)) && b->magic == BLOCK_MAGIC && b->free);
}

static void bin_push(block *b)
{
    size_t c = size_class(b->size);
    block *first = bins[c];

    link_set(b, LINK_NEXT, first);
    link_set(b, LINK_PREV, NULL);
    if (first != NULL)
        link_set(first, LINK_PREV, b);
    bins[c] = b;
    bin_map[c / 64] |= 1UL << (c % 64);
}

/* Unlinks b from its class's list after checking that both neighbours point back. */
static void bin_remove(block *b)
{
    size_t c = size_class(b->size);
    block *next = link_get(b, LINK_NEXT);
    block *prev = link_get(b, LINK_PREV);

    TEST_VISIT();
    if (!link_sane(next) || !link_sane(prev))
        heap_fatal("free list link does not point to a free block");
    if (next != NULL && link_get(next, LINK_PREV) != b)
        heap_fatal("free list links do not match");
    if (prev != NULL ? link_get(prev, LINK_NEXT) != b : bins[c] != b)
        heap_fatal("free list links do not match");
    if (prev != NULL) {
        link_set(prev, LINK_NEXT, next);
    } else {
        bins[c] = next;
        if (next == NULL)
            bin_map[c / 64] &= ~(1UL << (c % 64));
    }
    if (next != NULL)
        link_set(next, LINK_PREV, prev);
}

/* The first non-empty class from c on, or NUM_CLASSES. */
static size_t first_class_from(size_t c)
{
    size_t w = c / 64;
    unsigned long bits;

    if (c >= NUM_CLASSES)
        return NUM_CLASSES;
    bits = bin_map[w] & (~0UL << (c % 64));
    for (;;) {
        TEST_VISIT();
        if (bits != 0)
            return w * 64 + (unsigned long)__builtin_ctzl(bits);
        if (++w == MAP_WORDS)
            return NUM_CLASSES;
        bits = bin_map[w];
    }
}

/*
 * A list entry about to be used: a free, well-formed block of class c whose back link
 * is `prev`, the entry before it (NULL for the first), so a walk cannot loop, and
 * whose size agrees with the block after it, before that size decides a fit.
 */
static void check_listed(block *b, size_t c, block *prev)
{
    if (!arena_holds(block_addr(b)) || !header_sane(b) || !b->free ||
        size_class(b->size) != c)
        heap_fatal("free list entry is not a free block of its class");
    if (link_get(b, LINK_PREV) != prev)
        heap_fatal("free list links do not match");
    (void)next_block(b);
}

/* Whether a class whose blocks all hold `area` bytes has a free block (no list walk). */
static int fits_elsewhere(size_t area)
{
    size_t own = size_class(area);

    return first_class_from(class_fits_all(area) ? own : own + 1) < NUM_CLASSES;
}

/*
 * A free block with at least `area` payload bytes, taken off its list, or NULL. When
 * the request's own class may hold blocks too small for it, its first OWN_PROBES
 * entries are tried, so a fitting block of about the right size is used before a
 * larger one is cut. Then the first block of the first non-empty larger class is
 * taken; every block there fits. Nothing further is searched: a fitting block deeper
 * in the own class is passed over (D-121), so no call examines more than OWN_PROBES
 * list entries; extend_heap still uses the free last block when it fits, and grows the
 * heap otherwise.
 */
#define OWN_PROBES 8UL

static block *take_free(size_t area)
{
    size_t own = size_class(area);
    int all_fit = class_fits_all(area);
    size_t c = first_class_from(all_fit ? own : own + 1);
    unsigned long probes = 0;
    block *prev = NULL;
    block *b;

    if (!all_fit) {
        for (b = bins[own]; b != NULL && probes < OWN_PROBES; b = link_get(b, LINK_NEXT)) {
            TEST_VISIT();
            probes++;
            check_listed(b, own, prev);
            if (b->size >= area) {
                bin_remove(b);
                return b;
            }
            prev = b;
        }
    }
    if (c >= NUM_CLASSES)
        return NULL;
    b = bins[c];
    check_listed(b, c, NULL);
    bin_remove(b);
    return b;
}

/* ---- debug mode ------------------------------------------------------------------- */

#ifdef SLOP_MALLOC_DEBUG
#include "malloc-debug.h"
#endif

/* ---- growing the heap ------------------------------------------------------------- */

static long sys_brk(unsigned long address)
{
#ifdef SLOP_MALLOC_TEST
    long current = slop_syscall1(SLOP_SYS_brk, 0);

    if (slop_syscall_failed(current))
        return current;
    if (test_brk_base == 0)
        test_brk_base = (unsigned long)current;
    /* A refused brk(2) returns the unchanged break, as the kernel does. */
    if (address != 0 && slop_malloc_test_brk_limit != 0 &&
        address > test_brk_base + slop_malloc_test_brk_limit)
        return current;
#endif
    return slop_syscall1(SLOP_SYS_brk, (long)address);
}

/* Moves the break from heap_end to heap_end + grow; 0 on success. */
static int grow_break(unsigned long grow)
{
    long result;

    if (grow > USER_ADDR_MAX - heap_end)
        return -1;
    result = sys_brk(heap_end + grow);
    if (slop_syscall_failed(result) || (unsigned long)result < heap_end + grow)
        return -1;
    return 0;
}

static int page_round(unsigned long size, unsigned long *out)
{
    if (size > USER_ADDR_MAX)
        return -1;
    *out = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    return 0;
}

/*
 * Moves the break up by at least `need` bytes: by 64 KiB or more (page-rounded), and by
 * just `need` rounded up to a page when that fails. Returns the bytes added, or 0 with
 * errno set; heap_end is left to the caller. Sets the arena up on first use and refuses
 * to grow when something else has moved the break (the arena must stay contiguous).
 */
static unsigned long grow_heap(unsigned long need)
{
    long current;
    unsigned long minimum;
    unsigned long chunk;

    current = sys_brk(0);
    if (slop_syscall_failed(current)) {
        errno = (int)-current;
        return 0;
    }
    if (heap_base == 0) {
        if (((unsigned long)current & (ALIGNMENT - 1)) != 0) {
            errno = ENOMEM;
            return 0;
        }
        heap_base = (unsigned long)current;
        heap_end = heap_base;
    } else if ((unsigned long)current != heap_end) {
        errno = ENOMEM;
        return 0;
    }
    if (page_round(need, &minimum) != 0) {
        errno = ENOMEM;
        return 0;
    }
    chunk = minimum < HEAP_CHUNK ? HEAP_CHUNK : minimum;
    if (grow_break(chunk) != 0) {
        chunk = minimum;
        if (chunk == HEAP_CHUNK || grow_break(chunk) != 0) {
            errno = ENOMEM;
            return 0;
        }
    }
    return chunk;
}

/*
 * Returns a free block of at least `area` payload bytes at the end of the heap, not on
 * any list, after take_free found none. A free last block that already fits is used as
 * it is: take_free's bounded search can pass over it when smaller blocks of its class
 * come first on its list (the PR #128 review). Otherwise the heap grows; the default
 * build extends a free last block instead of starting a new one.
 */
static block *extend_heap(size_t area)
{
    unsigned long chunk;
    block *b;
    int extend_last = 0;

    /* The last block's size is about to be used: it must end exactly at heap_end. */
    if (last_block != NULL &&
        (!header_sane(last_block) ||
         block_addr(last_block) + BLOCK_HEADER + last_block->size != heap_end))
        heap_fatal("last block header overwritten");
    if (last_block != NULL && last_block->free && last_block->size >= area) {
        bin_remove(last_block);
        return last_block;
    }
#ifndef SLOP_MALLOC_DEBUG
    if (last_block != NULL && last_block->free)
        extend_last = 1;
#endif
    /*
     * area <= USER_ADDR_MAX (size_to_area), so neither sum overflows, and a free last
     * block is smaller than area here, so the difference does not wrap.
     */
    chunk = grow_heap(extend_last ? area - last_block->size : area + BLOCK_HEADER);
    if (chunk == 0)
        return NULL;

    if (extend_last) {
        b = last_block;
        bin_remove(b);
        b->size += chunk;
    } else {
        b = (block *)heap_end;
        b->magic = BLOCK_MAGIC;
        b->size = chunk - BLOCK_HEADER;
        b->prev_size = last_block != NULL ? last_block->size : 0;
        b->free = 1;
#ifdef SLOP_MALLOC_DEBUG
        b->user_size = 0;
        b->requested = 0;
#endif
    }
    heap_end += chunk;
    last_block = b;
    return b;
}

/*
 * Grows b in place to at least `area` payload bytes by moving the break, when b ends
 * the heap or only the free last block `next` follows it (checked by the caller): no
 * copy, and no hole left behind. 0 on success; -1 with errno set and nothing changed
 * when the heap cannot grow.
 */
static int grow_at_end(block *b, block *next, size_t area)
{
    unsigned long have = b->size + (next != NULL ? BLOCK_HEADER + next->size : 0);
    unsigned long chunk = grow_heap(area - have);

    if (chunk == 0)
        return -1;
    if (next != NULL) {
        bin_remove(next);
        next->magic = 0;
    }
    b->size = have + chunk;
    heap_end += chunk;
    last_block = b;
    return 0;
}

/* ---- block operations ------------------------------------------------------------- */

static int size_to_area(size_t size, size_t *user, size_t *area)
{
    if (size > USER_ADDR_MAX)
        return -1;
    *user = (size + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
#ifdef SLOP_MALLOC_DEBUG
    *area = *user + 2 * CANARY_SIZE;
#else
    *area = *user;
#endif
    return 0;
}

#ifndef SLOP_MALLOC_DEBUG
/*
 * Merges b's free physical successor n into b; n's header is wiped. n's size is
 * checked against the block after n before it is added to b's.
 */
static void absorb_next(block *b, block *n)
{
    (void)next_block(n);
    bin_remove(n);
    b->size += BLOCK_HEADER + n->size;
    n->magic = 0;
    update_following(b);
}
#endif

/*
 * Cuts b (in use) down to `need` payload bytes when the rest can hold a block; the rest
 * becomes a free block, merged with a free successor in the default build.
 */
static void split_block(block *b, size_t need)
{
    block *rest;
    block *after;

    if (b->size - need < BLOCK_HEADER + ALIGNMENT)
        return;
    after = next_block(b);
    rest = (block *)(block_payload(b) + need);
    rest->magic = BLOCK_MAGIC;
    rest->size = b->size - need - BLOCK_HEADER;
    rest->prev_size = need;
    rest->free = 1;
#ifdef SLOP_MALLOC_DEBUG
    rest->user_size = 0;
    rest->requested = 0;
#endif
    b->size = need;
    update_following(rest);
#ifndef SLOP_MALLOC_DEBUG
    if (after != NULL && after->free)
        absorb_next(rest, after);
#else
    (void)after;
#endif
    bin_push(rest);
}

/*
 * Places a request of `need` bytes at the top of the free block b, which keeps the
 * bottom part and goes back on its list, when that part can hold a block. Returns the
 * block to use. Used for malloc requests of HEAP_CHUNK or more, so long-lived small
 * blocks (cut from the bottom) do not end up between large ones and keep them from
 * merging, and for a block realloc moves into the last block, so that a block growing
 * step by step ends the heap and grows there in place, instead of having the next
 * small request placed right behind it (D-121).
 */
static block *cut_top(block *b, size_t need)
{
    block *top;

    if (b->size - need < BLOCK_HEADER + ALIGNMENT)
        return b;
    b->size -= need + BLOCK_HEADER;
    top = (block *)(block_payload(b) + b->size);
    top->magic = BLOCK_MAGIC;
    top->size = need;
    top->prev_size = b->size;
    top->free = 1;
#ifdef SLOP_MALLOC_DEBUG
    top->user_size = 0;
    top->requested = 0;
#endif
    update_following(top);
    bin_push(b);
    return top;
}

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

/*
 * The block of a pointer the program passes in, or NULL if it cannot be one of ours:
 * outside the arena, misaligned or without the magic. Integer arithmetic, so a foreign
 * pointer never forms an out-of-bounds pointer.
 */
static block *block_from_user(void *ptr)
{
#ifdef SLOP_MALLOC_DEBUG
    unsigned long a = (unsigned long)ptr - BLOCK_HEADER - CANARY_SIZE;
#else
    unsigned long a = (unsigned long)ptr - BLOCK_HEADER;
#endif

    if (!arena_holds(a) || ((block *)a)->magic != BLOCK_MAGIC)
        return NULL;
    return (block *)a;
}

static block *obtain_block(size_t area)
{
    block *b;

#ifdef SLOP_MALLOC_DEBUG
    debug_check_free_blocks();
#endif
    b = take_free(area);
    return b != NULL ? b : extend_heap(area);
}

/*
 * malloc, with a payload of at least `reserve` bytes when that is more than `size`
 * needs. For realloc (`moving` set), the block is cut from the top only when it comes
 * from the last block, so it ends the heap and can later grow there in place; from any
 * other free block it is cut from the bottom.
 */
static void *allocate(size_t size, size_t reserve, int moving)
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
    if (reserve > area)
        area = reserve;

    b = obtain_block(area);
    if (b == NULL)
        return NULL;
    if (moving ? b == last_block : area >= HEAP_CHUNK)
        b = cut_top(b, area);
    b->free = 0;
    split_block(b, area);
    return take_block(b, size, user);
}

void *malloc(size_t size)
{
    heap_enter();
    void *p = allocate(size, 0, 0);
    heap_leave();
    return p;
}

/* Leave a usable free block before the aligned block. Both pieces retain
 * ordinary boundary tags, so free needs no special pointer decoding. */
static void *allocate_aligned(size_t alignment, size_t size)
{
    size_t user;
    size_t area;
    size_t prefix = BLOCK_HEADER + ALIGNMENT;
    unsigned long address;
    block *b;

    if (alignment <= ALIGNMENT)
        return allocate(size, 0, 0);
    /* Each term is bounded by the 47-bit arena before adding them. */
    if (alignment > USER_ADDR_MAX || size_to_area(size, &user, &area) != 0 ||
        area + prefix + alignment > USER_ADDR_MAX)
        return NULL;
    b = obtain_block(area + prefix + alignment - ALIGNMENT);
    if (b == NULL)
        return NULL;
    address = (unsigned long)block_payload(b) + prefix;
#ifdef SLOP_MALLOC_DEBUG
    address += CANARY_SIZE;
#endif
    /* address is already 16-byte aligned, so padding is at most alignment - 16. */
    prefix += -address & (alignment - 1);
    b = cut_top(b, b->size - prefix);
    b->free = 0;
    split_block(b, area);
    return take_block(b, size, user);
}

int posix_memalign(void **out, size_t alignment, size_t size)
{
    int saved = errno;
    void *p;

    if (out == NULL || alignment < sizeof(void *) || (alignment & (alignment - 1)) != 0)
        return EINVAL;
    heap_enter();
    p = size == 0 ? NULL : allocate_aligned(alignment, size);
    heap_leave();
    errno = saved;
    if (p == NULL && size != 0)
        return ENOMEM;
    *out = p;
    return 0;
}

/*
 * The capacity realloc gives a block it has to grow: the request plus an eighth, so a
 * block grown in small steps moves or grows only once per eighth of its size and is
 * never pinned by the next small block placed behind it (D-121). At most 2^47 + 2^44.
 */
static size_t headroom(size_t area)
{
    return (area + (area >> 3) + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
}

/* The end of a successful realloc that kept the block in place. */
static void *resized(block *b, void *ptr, size_t size, size_t user)
{
#ifdef SLOP_MALLOC_DEBUG
    b->user_size = user;
    b->requested = size;
    debug_canary_init(b);
#else
    (void)b;
    (void)size;
    (void)user;
#endif
    return ptr;
}

static void release_block(void *ptr)
{
    block *b;
#ifndef SLOP_MALLOC_DEBUG
    block *n;
    block *p;
#endif

    if (ptr == NULL)
        return;

#ifdef SLOP_MALLOC_DEBUG
    debug_check_free_blocks();
#endif

    b = block_from_user(ptr);
    if (b == NULL) {
#ifdef SLOP_MALLOC_DEBUG
        heap_fatal("invalid free");
#else
        return; /* undefined behaviour; stay silent like a normal free() */
#endif
    }
    if (b->free) {
#ifdef SLOP_MALLOC_DEBUG
        heap_fatal("double free");
#else
        return; /* undefined behaviour; D-013 leaves it silent */
#endif
    }
    if (!header_sane(b))
        heap_fatal("block header overwritten");
#ifdef SLOP_MALLOC_DEBUG
    debug_canary_check(b);
    (void)next_block(b); /* checks the boundary tags on both sides */
    (void)prev_block(b);
    debug_poison(b);
    b->free = 1;
    bin_push(b);
#else
    n = next_block(b);
    p = prev_block(b);
    b->free = 1;
    if (n != NULL && n->free)
        absorb_next(b, n);
    if (p != NULL && p->free) {
        bin_remove(p);
        p->size += BLOCK_HEADER + b->size;
        b->magic = 0;
        update_following(p);
        b = p;
    }
    bin_push(b);
#endif
}

void free(void *ptr)
{
    heap_enter();
    release_block(ptr);
    heap_leave();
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

static void *resize_block(void *ptr, size_t size)
{
    block *b;
    block *next;
    size_t user;
    size_t area;
    size_t old_user;
    void *replacement;
    size_t copy;
    size_t room;

    if (ptr == NULL)
        return allocate(size, 0, 0);
    if (size == 0) {
        release_block(ptr);
        return NULL;
    }
    if (size_to_area(size, &user, &area) != 0) {
        errno = ENOMEM;
        return NULL;
    }

    b = block_from_user(ptr);
    if (b == NULL) {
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
#endif
    if (!header_sane(b))
        heap_fatal("block header overwritten");
    next = next_block(b);  /* b's size against the block after it */
    (void)prev_block(b);   /* b's previous size against the block before it */
#ifndef SLOP_MALLOC_DEBUG
    /*
     * A block whose checked header says it is free: realloc of freed memory, treated as
     * corruption (D-121, the owner's decision of 2026-12-07). A freed block merged into
     * the block before it has lost its magic and is "not a block" (EINVAL) above.
     */
    if (b->free)
        heap_fatal("realloc of freed memory");
#endif
#ifdef SLOP_MALLOC_DEBUG
    debug_canary_check(b);
    old_user = b->requested;
#else
    old_user = b->size;
#endif

    room = headroom(area);
    if (b->size >= area) {
        /* It fits: give back the rest only when it is more than the headroom. */
        if (b->size > room)
            split_block(b, area);
        return resized(b, ptr, size, user);
    }

    if (next != NULL && next->free)
        (void)next_block(next); /* next's size against the block after it */
    if (next != NULL && next->free && next->size <= (size_t)-1 - BLOCK_HEADER - b->size &&
        b->size + BLOCK_HEADER + next->size >= area) {
#ifdef SLOP_MALLOC_DEBUG
        if (next->user_size != 0)
            debug_poison_check(next);
#endif
        bin_remove(next);
        b->size += BLOCK_HEADER + next->size;
        next->magic = 0;
        update_following(b);
        split_block(b, b->size >= room ? room : b->size);
        return resized(b, ptr, size, user);
    }

    /*
     * b ends the heap, or only a free last block too small to help follows it: unless a
     * free block elsewhere fits (then b moves there and the heap does not grow), grow the
     * heap under b instead of moving it (the debug build only when nothing follows, so no
     * poisoned block is merged unchecked). If the heap cannot grow, try a move.
     */
#ifdef SLOP_MALLOC_DEBUG
    if (next == NULL && !fits_elsewhere(area) &&
        (grow_at_end(b, NULL, room) == 0 || grow_at_end(b, NULL, area) == 0)) {
#else
    if ((next == NULL || (next->free && next == last_block)) && !fits_elsewhere(area) &&
        (grow_at_end(b, next, room) == 0 || grow_at_end(b, next, area) == 0)) {
#endif
        split_block(b, b->size >= room ? room : b->size);
        return resized(b, ptr, size, user);
    }

    replacement = allocate(size, room, 1);
    if (replacement == NULL)
        replacement = allocate(size, 0, 1);
    if (replacement == NULL)
        return NULL;
    copy = old_user < size ? old_user : size;
    memcpy(replacement, ptr, copy);
    release_block(ptr);
    return replacement;
}

void *realloc(void *ptr, size_t size)
{
    heap_enter();
    void *p = resize_block(ptr, size);
    heap_leave();
    return p;
}

#ifdef SLOP_MALLOC_TEST
#include "malloc-test-hooks.h"
#endif
