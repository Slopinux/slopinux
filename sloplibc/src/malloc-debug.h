/*
 * Debug-mode checks of the heap allocator (D-013, D-121): guard canaries, poisoning of
 * freed payloads and the per-call re-check of every freed block. Included only by
 * malloc.c, and only when it is built with -DSLOP_MALLOC_DEBUG=1; the functions are
 * static parts of that one translation unit.
 */

#ifndef SLOP_MALLOC_DEBUG_H
#define SLOP_MALLOC_DEBUG_H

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

/*
 * Checks every byte of a freed payload, eight at a time (payload sizes are multiples
 * of 16); __builtin_memcpy makes each load defined whatever the bytes' type.
 */
static void debug_poison_check(block *b)
{
    const unsigned char *payload = block_payload(b);
    unsigned long word;
    size_t i;

#ifdef SLOP_MALLOC_TEST
    slop_malloc_test_poison_bytes += b->size;
#endif
    for (i = 0; i < b->size; i += sizeof word) {
        __builtin_memcpy(&word, payload + i, sizeof word);
        if (word != DEBUG_POISON_WORD)
            heap_fatal("write to freed memory");
    }
}

/* Re-checks the poison of every freed block: walks the free lists, not the heap. */
static void debug_check_free_blocks(void)
{
    size_t c;
    block *prev;
    block *b;

    for (c = first_class_from(0); c < NUM_CLASSES; c = first_class_from(c + 1)) {
        prev = NULL;
        for (b = bins[c]; b != NULL; b = link_get(b, LINK_NEXT)) {
            TEST_VISIT();
            check_listed(b, c, prev);
            if (b->user_size != 0)
                debug_poison_check(b);
            prev = b;
        }
    }
}

#endif
