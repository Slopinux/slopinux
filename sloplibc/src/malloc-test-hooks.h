/*
 * Test-only hooks of the heap allocator (D-121): the arena bounds, the largest free
 * block and the whole-heap consistency checker. Included only by malloc.c, and only
 * when it is built with -DSLOP_MALLOC_TEST=1 for the malloc-test programs; never part of
 * a library (scripts/tests/malloc-test.sh checks the libraries with nm).
 */

#ifndef SLOP_MALLOC_TEST_HOOKS_H
#define SLOP_MALLOC_TEST_HOOKS_H

/*
 * Visits of one outermost call: slop_malloc_test_call_last for the latest call,
 * slop_malloc_test_call_max for the largest since the counters were last cleared.
 */
unsigned long slop_malloc_test_call_last;
unsigned long slop_malloc_test_call_max;

#undef malloc
#undef free
#undef calloc
#undef realloc

static unsigned long test_call_start(void)
{
    return slop_malloc_test_visits;
}

static void test_call_end(unsigned long start)
{
    slop_malloc_test_call_last = slop_malloc_test_visits - start;
    if (slop_malloc_test_call_last > slop_malloc_test_call_max)
        slop_malloc_test_call_max = slop_malloc_test_call_last;
}

void *malloc(size_t size)
{
    unsigned long start = test_call_start();
    void *result = heap_malloc(size);

    test_call_end(start);
    return result;
}

void free(void *ptr)
{
    unsigned long start = test_call_start();

    heap_free(ptr);
    test_call_end(start);
}

void *calloc(size_t nmemb, size_t size)
{
    unsigned long start = test_call_start();
    void *result = heap_calloc(nmemb, size);

    test_call_end(start);
    return result;
}

void *realloc(void *ptr, size_t size)
{
    unsigned long start = test_call_start();
    void *result = heap_realloc(ptr, size);

    test_call_end(start);
    return result;
}

/* The arena: from the break at the first allocation to the end of the last block. */
void slop_malloc_test_heap(unsigned long *base, unsigned long *end)
{
    *base = test_brk_base;
    *end = heap_end != 0 ? heap_end : test_brk_base;
}

/* The largest free payload area (debug: canaries included), 0 if none. */
size_t slop_malloc_test_largest_free(void)
{
    size_t largest = 0;
    size_t c;
    block *b;

    for (c = 0; c < NUM_CLASSES; c++) {
        for (b = bins[c]; b != NULL; b = link_get(b, LINK_NEXT)) {
            if (b->size > largest)
                largest = b->size;
        }
    }
    return largest;
}

/*
 * Walks the whole heap and every free list and checks this design's invariants.
 * Returns 0, or the number of the first failed check:
 *  1 a header is malformed or does not fit the arena
 *  2 a boundary tag (prev_size) does not match the block before
 *  3 last_block is not the block that ends the heap
 *  4 two free blocks are adjacent (default build: they must have been merged)
 *  5 a list entry is not a free block of its class, inside the arena
 *  6 a list's back links do not match its forward links
 *  7 a list is longer than the number of free blocks (a cycle or a duplicate)
 *  8 the class bitmap does not match the lists
 *  9 the lists do not hold every free block exactly once
 */
int slop_malloc_test_check(void)
{
    unsigned long a;
    unsigned long free_blocks = 0;
    unsigned long listed = 0;
    size_t prev_size = 0;
    int prev_free = 0;
    block *b;
    block *prev;
    size_t c;

    if (heap_base == 0)
        return 0;
    for (a = heap_base; a < heap_end; a += BLOCK_HEADER + b->size) {
        b = (block *)a;
        if (!arena_holds(a) || !header_sane(b))
            return 1;
        if (b->prev_size != prev_size)
            return 2;
        if (a + BLOCK_HEADER + b->size == heap_end && b != last_block)
            return 3;
#ifndef SLOP_MALLOC_DEBUG
        if (b->free && prev_free)
            return 4;
#else
        (void)prev_free; /* the debug build does not merge free blocks */
#endif
        if (b->free)
            free_blocks++;
        prev_free = b->free != 0;
        prev_size = b->size;
    }
    for (c = 0; c < NUM_CLASSES; c++) {
        if ((bins[c] != NULL) != ((bin_map[c / 64] >> (c % 64)) & 1UL))
            return 8;
        prev = NULL;
        for (b = bins[c]; b != NULL; b = link_get(b, LINK_NEXT)) {
            if (!arena_holds(block_addr(b)) || !header_sane(b) || !b->free ||
                size_class(b->size) != c)
                return 5;
            if (link_get(b, LINK_PREV) != prev)
                return 6;
            if (++listed > free_blocks)
                return 7;
            prev = b;
        }
    }
    if (listed != free_blocks)
        return 9;
    return 0;
}

#endif
