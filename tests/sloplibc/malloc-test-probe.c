/*
 * Allocator misuse and heap-corruption probes (D-121), default builds only.
 *
 *   malloc-test probe MODE [ARG...]
 *
 * Each probe starts from a fresh heap, lays out a few blocks, then does what a heap
 * overflow, a write after free or a misuse of the API would do, and calls the allocator.
 * scripts/tests/malloc-test.sh checks the outcome:
 *
 * - silent probes (invalid-free, double-free, calloc) must return 0 and print
 *   "malloc-test: probe MODE returned" with the heap consistent;
 * - corruption probes must end in the allocator's diagnostic with status 134; when the
 *   allocator returns instead, the probe exits 3 if it handed out memory that overlaps a
 *   live block ("VIOLATION") and 6 if it noticed nothing;
 * - characterisation probes (ovf, uaf-links, forge-small, forge-large, uaf-forge) record
 *   what an attacker gets: exit 0 (no overlap), 3 (an overlapping block inside the
 *   arena) or 134 (detected); exit 7 (a block outside the arena) is never acceptable.
 *
 * The default build's header (D-121) is 32 bytes: magic, size, previous block's size,
 * free flag; a free block's list links (next, previous) start its payload. Offsets
 * below are relative to the blocks the probe allocated itself; no probe needs an
 * absolute address except uaf-forge, which models an attacker who knows them.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "malloc-test.h"

#ifdef SLOP_MALLOC_DEBUG
int malloc_test_probe(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 2; /* the debug build has its own probes (malloc-debug) */
}
#else

/*
 * Deliberate misuse, exempt from two -fanalyzer checks for this file only: every probe
 * writes over heap headers past the end of its own block (a heap overflow is what it
 * models), and the probes stop without freeing their blocks, because a heap they have
 * corrupted must not be used again.
 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-out-of-bounds"
#pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"

#define MAGIC   0x534c4f42UL
#define HDR     32UL
#define H_MAGIC 0
#define H_SIZE  8
#define H_PREV  16
#define H_FREE  24

static unsigned long probe_target;

static void put_word(unsigned char *at, unsigned long value)
{
    memcpy(at, &value, sizeof value);
}

/* A whole header at `at`: what a consistent forger writes. */
static void put_header(unsigned char *at, unsigned long size, unsigned long prev,
                       unsigned long is_free)
{
    put_word(at + H_MAGIC, MAGIC);
    put_word(at + H_SIZE, size);
    put_word(at + H_PREV, prev);
    put_word(at + H_FREE, is_free);
}

static unsigned long parse(const char *s)
{
    unsigned long n = 0;

    while (*s >= '0' && *s <= '9')
        n = n * 10 + (unsigned long)(*s++ - '0');
    return n;
}

static int overlaps(const void *a, size_t as, const void *b, size_t bs)
{
    unsigned long x = (unsigned long)a;
    unsigned long y = (unsigned long)b;

    return x < y + bs && y < x + as;
}

static int inside_arena(const void *p, size_t size)
{
    unsigned long base;
    unsigned long end;
    unsigned long a = (unsigned long)p;

    slop_malloc_test_heap(&base, &end);
    return a >= base && a <= end && size <= end - a;
}

/* After a corruption probe's allocation returned: 3 on overlap, 6 if nothing noticed. */
static int undetected(const char *mode, const void *got, size_t size, const void *live,
                      size_t live_size)
{
    out("malloc-test: probe ");
    out(mode);
    if (got != NULL && overlaps(got, size, live, live_size)) {
        out(": VIOLATION: the new block overlaps a live block\n");
        return 3;
    }
    out(": corruption not detected\n");
    return 6;
}

/* For characterisation probes: classify a block the allocator handed out. */
static int classify(const char *mode, const void *got, size_t size, const void *live,
                    size_t live_size)
{
    out("malloc-test: probe ");
    out(mode);
    if (got != NULL && !inside_arena(got, size)) {
        out(": a block outside the arena\n");
        return 7;
    }
    if (got != NULL && overlaps(got, size, live, live_size)) {
        out(": an overlapping block inside the arena\n");
        return 3;
    }
    out(": no overlap\n");
    return 0;
}

static int returned(const char *mode)
{
    if (slop_malloc_test_check() != 0)
        return 5;
    out("malloc-test: probe ");
    out(mode);
    out(" returned\n");
    return 0;
}

/* calloc(n, m) shapes, the overflow boundary on both sides, and a recycled block. */
static int probe_calloc(void)
{
    static const size_t shapes[][2] = {
        { 3, 5 }, { 7, 13 }, { 1, 1000 }, { 1000, 1 }, { 16, 16 }, { 4097, 3 }, { 2, 65536 }
    };
    unsigned char *p;
    size_t i;
    size_t j;

    for (i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        p = calloc(shapes[i][0], shapes[i][1]);
        if (p == NULL || ((unsigned long)p & 15UL) != 0)
            return 4;
        for (j = 0; j < shapes[i][0] * shapes[i][1]; j++) {
            if (p[j] != 0)
                return 4;
        }
        memset(p, 0xff, shapes[i][0] * shapes[i][1]);
        free(p);
    }
    /* A recycled block whose old bytes, list links included, were not zero. */
    p = malloc(256);
    if (p == NULL)
        return 4;
    memset(p, 0xa5, 256);
    free(p);              /* writes the list links into its first 16 bytes */
    p = calloc(32, 8);
    if (p == NULL)
        return 4;
    for (j = 0; j < 256; j++) {
        if (p[j] != 0)
            return 4;
    }
    free(p);
    /* The product just fits (and is far too large), or just overflows: ENOMEM both. */
    errno = 0;
    if (calloc((size_t)-1 / 8, 8) != NULL || errno != ENOMEM)
        return 4;
    errno = 0;
    if (calloc((size_t)-1 / 8 + 1, 8) != NULL || errno != ENOMEM)
        return 4;
    errno = 0;
    if (calloc(1UL << 32, 1UL << 32) != NULL || errno != ENOMEM)
        return 4;
    /* A zero count or size is malloc(0): NULL. */
    if (calloc(0, 16) != NULL || calloc(16, 0) != NULL)
        return 4;
    return returned("calloc");
}

/* Five 64-byte blocks back to back from a fresh heap: p q r t v. */
static int five(unsigned char **b)
{
    int i;

    for (i = 0; i < 5; i++) {
        b[i] = malloc(64);
        if (b[i] == NULL || (i > 0 && b[i] != b[i - 1] + 64 + HDR))
            return -1;
    }
    return 0;
}

/* p(64) q(1024) r(1024) t(64) and a guard, back to back. */
static int big_four(unsigned char **b)
{
    static const size_t size[5] = { 64, 1024, 1024, 64, 64 };
    int i;

    for (i = 0; i < 5; i++) {
        b[i] = malloc(size[i]);
        if (b[i] == NULL || (i > 0 && b[i] != b[i - 1] + size[i - 1] + HDR))
            return -1;
    }
    return 0;
}

static int probe_small(const char *mode)
{
    unsigned char *b[5];
    unsigned char *p;
    unsigned char *q;
    unsigned char *r;
    unsigned char *t;
    unsigned char *u;
    unsigned long base;
    unsigned long end;
    int stack_byte = 0;

    if (five(b) != 0)
        return 9;
    p = b[0];
    q = b[1];
    r = b[2];
    t = b[3];
    slop_malloc_test_heap(&base, &end);
    if (strcmp(mode, "invalid-free") == 0) {
        free(&stack_byte);           /* outside the arena */
        free(&probe_target);         /* outside the arena */
        free(q + 16);                /* inside a block */
        free(r - HDR + 8);           /* in the middle of r's header */
        errno = 0;
        /* realloc of a pointer that is not a block: EINVAL, nothing changed. */
        if (realloc(q + 16, 10) != NULL || errno != EINVAL)
            return 4;
        return returned(mode);
    }
    if (strcmp(mode, "double-free") == 0) {
        free(q);
        free(q);
        free(r);                     /* merges into q: r's header is wiped */
        free(r);
        free(q);
        return returned(mode);
    }
    if (strcmp(mode, "realloc-freed") == 0) {
        free(q);
        errno = 0;
        u = realloc(q, 32);          /* use after free: corruption since D-121 */
        out("malloc-test: probe realloc-freed: realloc returned\n");
        return u == NULL && errno == EINVAL ? 6 : 3;
    }
    if (strcmp(mode, "size-outside") == 0) {
        put_word(q - HDR + H_SIZE, 1UL << 40);         /* past the arena */
        free(q);
    } else if (strcmp(mode, "size-inside") == 0) {
        put_word(q - HDR + H_SIZE, 128);               /* ends inside r's payload */
        free(q);
    } else if (strcmp(mode, "prev-size") == 0) {
        put_word(r - HDR + H_PREV, 32);                /* into q's payload */
        free(r);
    } else if (strcmp(mode, "size-past-end16") == 0 || strcmp(mode, "size-past-end32") == 0) {
        /* q's size just past the end of the arena: by 16 or by a header's 32 bytes. */
        put_word(q - HDR + H_SIZE, end - ((unsigned long)q - HDR) - HDR +
                 (mode[13] == '1' ? 16 : 32));
        free(q);
    } else if (strcmp(mode, "prev-past-start") == 0) {
        /* r's previous size reaching 16 bytes before the arena. */
        put_word(r - HDR + H_PREV, (unsigned long)r - HDR - base - HDR + 16);
        free(r);
    } else if (strcmp(mode, "size-skip") == 0) {
        /* q's size made to end exactly at t's header: magic intact everywhere, only the
         * boundary tags (t's previous size, 64) disagree. */
        put_word(q - HDR + H_SIZE, 64 + HDR + 64);
        free(q);
    } else if (strcmp(mode, "prev-skip") == 0) {
        /* r's previous size made to reach p's header, a real one: p's size disagrees. */
        put_word(r - HDR + H_PREV, 64 + HDR + 64);
        free(r);
    } else if (strcmp(mode, "end-size") == 0) {
        /* q's size made to end exactly at the end of the arena; magic intact. */
        put_word(q - HDR + H_SIZE, end - ((unsigned long)q - HDR) - HDR);
        free(q);
        u = malloc(1000);
        return undetected(mode, u, 1000, r, 64);
    } else if (strcmp(mode, "link-outside") == 0) {
        free(q);
        put_word(q, (unsigned long)&probe_target);     /* q's next link */
        u = malloc(64);
        free(u);
    } else if (strcmp(mode, "link-inside") == 0) {
        free(q);
        free(t);                                       /* t first on the list */
        put_word(t, (unsigned long)(r - HDR));          /* next link to r, in use */
        u = malloc(64);
        free(u);
    } else {
        return 2;
    }
    (void)p;
    out("malloc-test: probe ");
    out(mode);
    out(": corruption not detected\n");
    return 6;
}

static int probe_big(const char *mode)
{
    unsigned char *b[5];
    unsigned char *p;
    unsigned char *q;
    unsigned char *r;
    unsigned char *s;

    if (big_four(b) != 0)
        return 9;
    p = b[0];
    q = b[1];
    r = b[2];
    free(q);                                       /* q free, class [1024, 1280) */
    if (strcmp(mode, "free-grow") == 0) {
        /* 16-byte overflow from p: magic and a larger size of the same class. */
        put_word(p + 64 + H_MAGIC, MAGIC);
        put_word(p + 64 + H_SIZE, 1264);
        s = malloc(1264);
        return undetected(mode, s, 1264, r, 1024);
    }
    if (strcmp(mode, "nosplit-exact") == 0 || strcmp(mode, "nosplit-near") == 0) {
        /* Only q's size is forged (1,200: same class, magic intact); the request fits it
         * exactly, or leaves a remainder too small to split off (32 bytes), so no block
         * is split. Either way the block handed out reaches into r's payload. */
        size_t want = mode[8] == 'e' ? 1200 : 1168;

        put_word(p + 64 + H_SIZE, 1200);
        s = malloc(want);
        return undetected(mode, s, want, r, 1024);
    }
    if (strcmp(mode, "realloc-merge") == 0) {
        /* p overflows into its free successor q's size; realloc grows p into q. */
        put_word(p + 64 + H_MAGIC, MAGIC);
        put_word(p + 64 + H_SIZE, 1264);
        s = realloc(p, 64 + HDR + 1264);
        return undetected(mode, s, 64 + HDR + 1264, r, 1024);
    }
    return 2;
}

/* The free rest of the first 64 KiB chunk is the last block; its size is forged. */
static int probe_last(const char *mode)
{
    unsigned char *p = malloc(100);   /* 112 bytes; the rest of the chunk is free */
    unsigned char *q;
    unsigned char *r;
    unsigned long base;
    unsigned long end;
    unsigned long real;

    if (p == NULL)
        return 9;
    slop_malloc_test_heap(&base, &end);
    real = end - ((unsigned long)p + 112) - HDR;   /* 65,360 */
    if (strcmp(mode, "last-shrink") == 0) {
        put_word(p + 112 + H_MAGIC, MAGIC);
        put_word(p + 112 + H_SIZE, real - 4016);   /* smaller, same class */
        q = malloc(131072);
        if (q == NULL)
            return 9;
        r = malloc(65536);
        return undetected(mode, r, 65536, q, 131072);
    }
    if (strcmp(mode, "last-grow") == 0) {
        put_word(p + 112 + H_MAGIC, MAGIC);
        put_word(p + 112 + H_SIZE, real + 160);    /* past the break, same class */
        q = malloc(131072);
        return undetected(mode, q, 131072, p, 100);
    }
    return 2;
}

/* k bytes of `fill` written past p's payload into q's header (q in use or free). */
static int probe_ovf(int argc, char **argv)
{
    unsigned char *b[5];
    unsigned long k;
    int fill;
    int victim_free;
    unsigned char *u;
    unsigned char *s;
    int code;

    if (argc != 6)
        return 2;
    k = parse(argv[3]);
    fill = (int)parse(argv[4]);
    victim_free = argv[5][0] == 'f';
    if (k == 0 || k > 64 || five(b) != 0)
        return 9;
    if (victim_free)
        free(b[1]);
    memset(b[0] + 64, fill, k);
    if (!victim_free)
        free(b[1]);
    free(b[0]);
    u = malloc(64);
    s = malloc(200);
    code = classify("ovf (64)", u, 64, b[2], 64 + HDR + 64);
    if (code == 0)
        code = classify("ovf (200)", s, 200, b[2], 64 + HDR + 64);
    return code;
}

/* A write after free over q's list links with `fill`, no addresses known. */
static int probe_uaf_links(int argc, char **argv)
{
    unsigned char *b[5];
    unsigned char *u;
    unsigned char *s;

    if (argc != 4 || five(b) != 0)
        return argc != 4 ? 2 : 9;
    free(b[1]);
    memset(b[1], (int)parse(argv[3]), 16);
    u = malloc(64);
    s = malloc(64);
    if (classify("uaf-links (first)", u, 64, b[2], 64) != 0)
        return 3;
    return classify("uaf-links (second)", s, 64, b[2], 64);
}

/*
 * A consistent forger overflowing from p. forge-small: q's header rewritten with a
 * smaller size and a matching successor header inside q's own payload (32 + 64 bytes
 * written). forge-large: q's size made to cover r, with t's previous size rewritten to
 * match (32 + 64 + 32 + 64 + 24 bytes written); no addresses needed.
 */
static int probe_forge(const char *mode)
{
    unsigned char *b[5];
    unsigned char *u;

    if (five(b) != 0)
        return 9;
    if (strcmp(mode, "forge-small") == 0) {
        put_header(b[1] - HDR, 16, 64, 0);
        put_header(b[1] + 16, 16, 16, 0);  /* ends at r's header */
        free(b[1]);
        u = malloc(16);
        return classify(mode, u, 16, b[2], 64);
    }
    put_header(b[1] - HDR, 64 + HDR + 64, 64, 0);
    put_header(b[2] - HDR, 64, 64, 0);     /* r's header, as it was */
    put_word(b[3] - HDR + H_PREV, 64 + HDR + 64);
    free(b[1]);
    u = malloc(64 + HDR + 64);
    return classify(mode, u, 64 + HDR + 64, b[2], 64);
}

/*
 * A write after free by an attacker who knows heap addresses and controls the contents
 * of two live blocks s1 and s2 on either side of a victim block: q's next link is
 * pointed at a fake free block F forged at the end of s1, whose size reaches into s2,
 * where F's successor header is forged. Two malloc(1024) calls take q, then F.
 */
static int probe_uaf_forge(void)
{
    unsigned char *q = malloc(1024);
    unsigned char *s1 = malloc(64);
    unsigned char *victim = malloc(800);
    unsigned char *s2 = malloc(512);
    unsigned char *guard = malloc(64);
    unsigned char *f;
    unsigned char *u;
    unsigned char *w;

    if (q == NULL || s1 == NULL || victim == NULL || s2 == NULL || guard == NULL)
        return 9;
    f = s1 + 32;                                   /* F's header: s1's last 32 bytes */
    free(q);
    put_word(q, (unsigned long)f);                 /* q's next link */
    put_header(f, 1024, 16, 1);
    put_word(f + 32, 0);                           /* F's links: next NULL, prev q */
    put_word(f + 40, (unsigned long)(q - HDR));
    put_header(f + HDR + 1024, 16, 1024, 0);       /* F's successor, inside s2 */
    if (f + HDR + 1024 < s2 || f + HDR + 1024 + HDR > s2 + 512)
        return 9;
    u = malloc(1024);                              /* q */
    w = malloc(1024);                              /* F, if accepted */
    (void)u;
    return classify("uaf-forge", w, 1024, victim, 800);
}

int malloc_test_probe(int argc, char **argv)
{
    const char *mode = argv[2];
    int code;

    if (argc < 3)
        return 2;
    if (strcmp(mode, "calloc") == 0)
        return probe_calloc();
    if (strcmp(mode, "ovf") == 0)
        return probe_ovf(argc, argv);
    if (strcmp(mode, "uaf-links") == 0)
        return probe_uaf_links(argc, argv);
    if (strcmp(mode, "forge-small") == 0 || strcmp(mode, "forge-large") == 0)
        return probe_forge(mode);
    if (strcmp(mode, "uaf-forge") == 0)
        return probe_uaf_forge();
    if (strcmp(mode, "last-shrink") == 0 || strcmp(mode, "last-grow") == 0)
        return probe_last(mode);
    code = probe_big(mode);
    if (code != 2)
        return code;
    return probe_small(mode);
}
#pragma GCC diagnostic pop
#endif
