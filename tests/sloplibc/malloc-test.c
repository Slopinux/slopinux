/*
 * Allocator scaling and differential tests (D-121).
 *
 * Linked against sloplibc's allocator compiled with -DSLOP_MALLOC_TEST=1, which counts
 * the block headers, list nodes and class words it examines (slop_malloc_test_visits),
 * the freed bytes the debug build re-checks, and can refuse brk(2) above a limit.
 *
 *   malloc-test scale WORKLOAD N [BUDGET]
 *       Runs one workload of size N in a fresh heap, checks every block's contents and
 *       prints one line: calls, visits, the most visits of any single call, re-checked
 *       bytes, final heap size and peak live bytes. With BUDGET, fails as soon as one
 *       call (malloc, free, calloc or realloc, counted once with the calls it makes
 *       inside) has examined more than BUDGET headers. scripts/tests/malloc-test.sh
 *       runs each workload at two or three sizes and bounds the visits per call, their
 *       growth and the heap.
 *   malloc-test diff SEED OPS MAXSIZE LIMIT SLOTS
 *       A pseudo-random trace of malloc/calloc/realloc/free (sizes 1..MAXSIZE, at most
 *       SLOTS live blocks, brk limited to LIMIT bytes of heap, 0 for none) checked
 *       against a model of every live block: alignment, inside the arena, no overlap,
 *       contents preserved, calloc zeroed, ENOMEM only when no free block fits and the
 *       heap cannot grow, and the allocator's own consistency check every 512 calls.
 *   malloc-test tail unlimited|pinned
 *       A free block that ends the heap and fits, hidden behind eight smaller free
 *       blocks of its class (the PR #128 review), must be used without growing the
 *       heap, with an unrestricted break and with the break pinned at the heap end.
 *   malloc-test probe MODE [ARG...]   (default builds)
 *       Misuse and heap-corruption probes: malloc-test-probe.c.
 *
 * Output goes through write(2) only, so the test itself allocates nothing but the
 * blocks it measures. Exit status 0 means every check passed.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "malloc-test.h"

#ifdef SLOP_MALLOC_DEBUG
#define AREA_EXTRA   32UL   /* guard canaries */
#else
#define AREA_EXTRA   0UL
#endif
#define HEADER_MAX   64UL   /* largest block header of any build */
#define PAGE         4096UL
#define DENSE_LIMIT  65536UL
#define SPARSE_STEP  4096UL

static int failures;
static unsigned long ops;
static unsigned long budget; /* scale: most visits allowed in one call, 0 for none */
static unsigned long grew;   /* scan: heap growth while serving the fitting requests */
static unsigned long peak_live;
static unsigned long live_bytes;

/* ---- output ------------------------------------------------------------------ */

void out(const char *s)
{
    (void)!write(1, s, strlen(s));
}

void out_num(unsigned long v)
{
    char buf[24];
    size_t i = sizeof buf;

    buf[--i] = '\0';
    do {
        buf[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    out(buf + i);
}

static void fail(const char *what, unsigned long detail)
{
    if (failures < 20) {
        out("malloc-test: FAIL: ");
        out(what);
        out(" (");
        out_num(detail);
        out(")\n");
    }
    failures++;
}

static int parse_num(const char *s, unsigned long *v)
{
    unsigned long n = 0;

    if (*s == '\0')
        return -1;
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9' || n > ((unsigned long)-1 - 9) / 10)
            return -1;
        n = n * 10 + (unsigned long)(*s - '0');
    }
    *v = n;
    return 0;
}

/* ---- deterministic pseudo-random numbers (xorshift64*) -------------------------- */

static unsigned long rng_state = 0x9e3779b97f4a7c15UL;

static unsigned long rng(void)
{
    unsigned long x = rng_state;

    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545f4914f6cdd1dUL;
}

static unsigned long between(unsigned long lo, unsigned long hi)
{
    return lo + rng() % (hi - lo + 1);
}

/* ---- block contents --------------------------------------------------------------- */

static unsigned char pattern(unsigned long seed, size_t i)
{
    return (unsigned char)(seed + i * 7 + (i >> 8));
}

/* Next filled offset after i: every byte of a small block; for a large one the first
 * and last 4 KiB and one byte per 4 KiB in between. */
static size_t next_pos(size_t size, size_t i)
{
    if (size <= DENSE_LIMIT || i + 1 < SPARSE_STEP || i + 1 >= size - SPARSE_STEP)
        return i + 1;
    if (i + SPARSE_STEP >= size - SPARSE_STEP)
        return size - SPARSE_STEP;
    return i + SPARSE_STEP;
}

static void fill(unsigned char *p, size_t size, unsigned long seed)
{
    size_t i;

    for (i = 0; i < size; i = next_pos(size, i))
        p[i] = pattern(seed, i);
}

/* Checks the bytes fill(p, size, seed) wrote below `limit`. */
static int intact(const unsigned char *p, size_t size, size_t limit, unsigned long seed)
{
    size_t i;

    for (i = 0; i < size && i < limit; i = next_pos(size, i)) {
        if (p[i] != pattern(seed, i))
            return 0;
    }
    return 1;
}

static int zeroed(const unsigned char *p, size_t size)
{
    size_t i;

    for (i = 0; i < size; i = next_pos(size, i)) {
        if (p[i] != 0)
            return 0;
    }
    return 1;
}

/* ---- checked wrappers for the scaling workloads ------------------------------------ */

/*
 * Called after every allocator call of a workload: ends the run as soon as any single
 * call so far has examined more than `budget` headers, list entries and class words,
 * so a linear-per-call allocator fails at once instead of running for hours.
 */
static void check_budget(void)
{
    if (budget != 0 && slop_malloc_test_call_max > budget) {
        out("malloc-test: FAIL: per-call budget exceeded: one call examined ");
        out_num(slop_malloc_test_call_max);
        out(" headers after ");
        out_num(ops);
        out(" calls, budget ");
        out_num(budget);
        out("\n");
        _exit(1);
    }
}

static unsigned long heap_size(void)
{
    unsigned long base;
    unsigned long end;

    slop_malloc_test_heap(&base, &end);
    return end - base;
}

static unsigned char *t_malloc(size_t size, unsigned long seed)
{
    unsigned char *p = malloc(size);

    ops++;
    check_budget();
    if (p == NULL) {
        fail("malloc returned NULL", size);
        return NULL;
    }
    if (((unsigned long)p & 15UL) != 0)
        fail("misaligned block", (unsigned long)p);
    fill(p, size, seed);
    live_bytes += size;
    if (live_bytes > peak_live)
        peak_live = live_bytes;
    return p;
}

static void t_free(unsigned char *p, size_t size, unsigned long seed)
{
    if (p == NULL)
        return;
    if (!intact(p, size, size, seed))
        fail("block contents changed", size);
    free(p);
    ops++;
    check_budget();
    live_bytes -= size;
}

static unsigned char *t_realloc(unsigned char *p, size_t old, size_t size,
                                unsigned long seed)
{
    unsigned char *q = realloc(p, size);

    ops++;
    check_budget();
    if (q == NULL) {
        fail("realloc returned NULL", size);
        return p;
    }
    if (((unsigned long)q & 15UL) != 0)
        fail("misaligned block", (unsigned long)q);
    if (!intact(q, old, size, seed))
        fail("realloc lost contents", size);
    fill(q, size, seed);
    live_bytes = live_bytes - old + size;
    if (live_bytes > peak_live)
        peak_live = live_bytes;
    return q;
}

/* ---- scaling workloads -------------------------------------------------------------- */

struct item {
    unsigned char *p;
    size_t size;
};

static struct item *items_new(unsigned long n)
{
    struct item *items = calloc(n, sizeof *items);

    ops++;
    check_budget();
    if (items == NULL)
        fail("cannot allocate the item table", n);
    return items;
}

static void items_free(struct item *items, unsigned long n)
{
    unsigned long i;

    for (i = 0; i < n; i++)
        t_free(items[i].p, items[i].size, i);
    free(items);
    ops++;
    check_budget();
}

/* N small blocks kept live, then freed in allocation order, reverse or shuffled. */
static void w_small(unsigned long n, int order)
{
    struct item *items = items_new(n);
    unsigned long *perm;
    unsigned long i;

    if (items == NULL)
        return;
    for (i = 0; i < n; i++) {
        items[i].size = between(8, 128);
        items[i].p = t_malloc(items[i].size, i);
    }
    if (order == 0) {
        for (i = 0; i < n; i++)
            t_free(items[i].p, items[i].size, i);
    } else if (order == 1) {
        for (i = n; i-- > 0;)
            t_free(items[i].p, items[i].size, i);
    } else {
        perm = malloc(n * sizeof *perm);
        ops++;
        if (perm == NULL) {
            fail("cannot allocate the permutation", n);
            return;
        }
        for (i = 0; i < n; i++)
            perm[i] = i;
        for (i = n; i > 1; i--) {
            unsigned long j = rng() % i;
            unsigned long t = perm[i - 1];

            perm[i - 1] = perm[j];
            perm[j] = t;
        }
        for (i = 0; i < n; i++)
            t_free(items[perm[i]].p, items[perm[i]].size, perm[i]);
        free(perm);
        ops++;
    }
    free(items);
    ops++;
}

/*
 * The package manager's metadata pattern: a vector of records grown by realloc
 * doubling, each record pointing to a string, plus a short-lived line buffer per entry.
 */
static void w_vector(unsigned long n)
{
    unsigned char **vec = NULL;
    size_t *rec_size;
    size_t *str_size;
    unsigned long cap = 0;
    unsigned long i;

    rec_size = malloc(n * sizeof *rec_size);
    str_size = malloc(n * sizeof *str_size);
    ops += 2;
    if (rec_size == NULL || str_size == NULL) {
        fail("cannot allocate the size tables", n);
        return;
    }
    for (i = 0; i < n; i++) {
        size_t line_size = between(32, 512);
        unsigned char *line = t_malloc(line_size, i + 1000);
        unsigned char *str;
        unsigned char *rec;

        /* Strings grow like a Rust String: allocated short, then extended. */
        str_size[i] = between(8, 200);
        str = t_malloc(str_size[i] / 2, i * 3);
        if (str != NULL)
            str = t_realloc(str, str_size[i] / 2, str_size[i], i * 3);
        rec_size[i] = between(48, 256);
        rec = t_malloc(rec_size[i], i * 5);
        t_free(line, line_size, i + 1000);
        if (str == NULL || rec == NULL)
            return;
        /* The record holds its string's address in its first bytes. */
        memcpy(rec, &str, sizeof str);
        if (i == cap) {
            unsigned long newcap = cap == 0 ? 4 : cap * 2;
            unsigned char **grown = realloc(vec, newcap * sizeof *vec);

            ops++;
            if (grown == NULL) {
                fail("cannot grow the vector", newcap);
                return;
            }
            if (((unsigned long)grown & 15UL) != 0)
                fail("misaligned block", (unsigned long)grown);
            vec = grown;
            cap = newcap;
        }
        vec[i] = rec;
    }
    for (i = 0; i < n; i++) {
        unsigned char *str;

        memcpy(&str, vec[i], sizeof str);
        fill(vec[i], sizeof str, i * 5); /* restore the pattern under the address */
        t_free(str, str_size[i], i * 3);
        t_free(vec[i], rec_size[i], i * 5);
    }
    free(vec);
    free(rec_size);
    free(str_size);
    ops += 3;
}

/* Alternating allocate/free of mixed sizes with a bounded live set of 1024 blocks. */
static void w_steady(unsigned long n)
{
    enum { SLOTS = 1024 };
    struct item *items = items_new(SLOTS);
    unsigned long i;

    if (items == NULL)
        return;
    for (i = 0; i < n; i++) {
        unsigned long k = rng() % SLOTS;
        unsigned long r = rng() % 100;

        t_free(items[k].p, items[k].size, k);
        if (r < 70)
            items[k].size = between(16, 256);
        else if (r < 95)
            items[k].size = between(257, 4096);
        else
            items[k].size = between(4097, 65536);
        items[k].p = t_malloc(items[k].size, k);
    }
    items_free(items, SLOTS);
}

/* Free every second of N 64-byte blocks, then allocate N/4 blocks of 256 bytes. */
static void w_frag(unsigned long n)
{
    struct item *items = items_new(n);
    struct item *big;
    unsigned long i;

    if (items == NULL)
        return;
    for (i = 0; i < n; i++) {
        items[i].size = 64;
        items[i].p = t_malloc(64, i);
    }
    for (i = 1; i < n; i += 2) {
        t_free(items[i].p, 64, i);
        items[i].p = NULL;
    }
    big = items_new(n / 4);
    if (big == NULL)
        return;
    for (i = 0; i < n / 4; i++) {
        big[i].size = 256;
        big[i].p = t_malloc(256, i + n);
    }
    for (i = 0; i < n / 4; i++)
        t_free(big[i].p, 256, i + n);
    free(big);
    ops++;
    items_free(items, n);
}

/* Small blocks with a large one (1 to 4 MiB) every 256 allocations, at most 4 live. */
static void w_large(unsigned long n)
{
    struct item *items = items_new(n);
    struct item large[4];
    unsigned long large_seed[4];
    unsigned long i;
    unsigned long k = 0;

    if (items == NULL)
        return;
    memset(large, 0, sizeof large);
    memset(large_seed, 0, sizeof large_seed);
    for (i = 0; i < n; i++) {
        if (i % 256 == 0) {
            t_free(large[k].p, large[k].size, large_seed[k]);
            large[k].size = between(1UL << 20, 4UL << 20);
            large_seed[k] = i + 7;
            large[k].p = t_malloc(large[k].size, large_seed[k]);
            k = (k + 1) % 4;
        }
        items[i].size = between(16, 160);
        items[i].p = t_malloc(items[i].size, i);
    }
    for (k = 0; k < 4; k++)
        t_free(large[k].p, large[k].size, large_seed[k]);
    items_free(items, n);
}

/*
 * Adversarial (the PR #128 review): n blocks of 1,264 bytes freed first, then n of 1,024
 * on top of them, all in the class [1024, 1280) and kept apart by live 16-byte blocks;
 * every larger free block used up; then n requests of 1,264. An allocator that scans a
 * class's list examines the n too-small blocks on every request. `grew` records how
 * much the heap grew while serving them.
 */
static void w_scan(unsigned long n)
{
    struct item *fit = items_new(n);
    struct item *small = items_new(n);
    struct item *sep = items_new(2 * n);
    struct item *rest = items_new(n);
    unsigned long used = 0;
    unsigned long before;
    unsigned long i;
    size_t largest;

    if (fit == NULL || small == NULL || sep == NULL || rest == NULL)
        return;
    for (i = 0; i < n; i++) {
        fit[i].size = 1264;
        fit[i].p = t_malloc(1264, i);
        sep[i].size = 16;
        sep[i].p = t_malloc(16, i);
    }
    for (i = 0; i < n; i++) {
        small[i].size = 1024;
        small[i].p = t_malloc(1024, 2 * n + i);
        sep[n + i].size = 16;
        sep[n + i].p = t_malloc(16, n + i);
    }
    for (i = 0; i < n; i++) {
        t_free(fit[i].p, 1264, i);
        fit[i].p = NULL;
    }
    for (i = 0; i < n; i++) {
        t_free(small[i].p, 1024, 2 * n + i);
        small[i].p = NULL;
    }
    while ((largest = slop_malloc_test_largest_free()) >= 1280) {
        if (used == n) {
            fail("too many large free blocks to use up", used);
            return;
        }
        rest[used].size = largest;
        rest[used].p = t_malloc(largest, used);
        used++;
    }
    before = heap_size();
    for (i = 0; i < n; i++)
        fit[i].p = t_malloc(1264, 3 * n + i);
    grew = heap_size() - before;
    for (i = 0; i < n; i++)
        t_free(fit[i].p, 1264, 3 * n + i);
    while (used-- > 0)
        t_free(rest[used].p, rest[used].size, used);
    free(fit);
    free(small);
    free(rest);
    ops += 3;
    items_free(sep, 2 * n);
}

/*
 * A bounded live set (`slots` blocks) replaced at random by `size_of(step)` bytes:
 * straddle alternates 1,024 and 1,264 (one class, half the requests larger than half
 * the free blocks), creep asks for 64 KiB to 128 KiB creeping up by 16 bytes.
 */
static void w_ring(unsigned long n, unsigned long slots, int creep)
{
    struct item *items = items_new(slots);
    unsigned long i;

    if (items == NULL)
        return;
    for (i = 0; i < n; i++) {
        unsigned long k = rng() % slots;

        t_free(items[k].p, items[k].size, k);
        if (creep)
            items[k].size = 65536 + 16 * (i % 4096);
        else
            items[k].size = (i & 1) ? 1264 : 1024;
        items[k].p = t_malloc(items[k].size, k);
    }
    items_free(items, slots);
}

/* One block grown by realloc in 16-byte steps while 16-byte blockers come and go. */
static void w_ladder(unsigned long n)
{
    struct item *blockers = items_new(1024);
    unsigned char *p;
    unsigned long i;
    unsigned long j;

    if (blockers == NULL)
        return;
    p = t_malloc(16, 0);
    for (i = 1; i < n && p != NULL; i++) {
        p = t_realloc(p, 16 * i, 16 * (i + 1), 0);
        blockers[i % 1024].size = 16;
        blockers[i % 1024].p = t_malloc(16, 0);
        if (i % 1024 == 1023) {
            for (j = 0; j < 1024; j++) {
                t_free(blockers[j].p, 16, 0);
                blockers[j].p = NULL;
            }
        }
    }
    t_free(p, 16 * i, 0);
    for (j = 0; j < 1024; j++)
        t_free(blockers[j].p, 16, 0);
    free(blockers);
    ops++;
}

static int scale(const char *workload, unsigned long n)
{
    unsigned long base;
    unsigned long end;

    rng_state = 0x9e3779b97f4a7c15UL ^ n;
    slop_malloc_test_visits = 0;
    slop_malloc_test_poison_bytes = 0;
    slop_malloc_test_call_max = 0;
    if (strcmp(workload, "fifo") == 0)
        w_small(n, 0);
    else if (strcmp(workload, "lifo") == 0)
        w_small(n, 1);
    else if (strcmp(workload, "random") == 0)
        w_small(n, 2);
    else if (strcmp(workload, "vector") == 0)
        w_vector(n);
    else if (strcmp(workload, "steady") == 0)
        w_steady(n);
    else if (strcmp(workload, "frag") == 0)
        w_frag(n);
    else if (strcmp(workload, "large") == 0)
        w_large(n);
    else if (strcmp(workload, "scan") == 0)
        w_scan(n);
    else if (strcmp(workload, "straddle") == 0)
        w_ring(n, 1024, 0);
    else if (strcmp(workload, "creep") == 0)
        w_ring(n, 64, 1);
    else if (strcmp(workload, "ladder") == 0)
        w_ladder(n);
    else
        return 2;
    check_budget();
    if (slop_malloc_test_check() != 0)
        fail("heap consistency check", (unsigned long)slop_malloc_test_check());
    slop_malloc_test_heap(&base, &end);
    out("malloc-test: scale ");
    out(workload);
    out(" n=");
    out_num(n);
    out(" ops=");
    out_num(ops);
    out(" visits=");
    out_num(slop_malloc_test_visits);
    out(" maxcall=");
    out_num(slop_malloc_test_call_max);
    out(" grew=");
    out_num(grew);
    out(" rechecked=");
    out_num(slop_malloc_test_poison_bytes);
    out(" heap=");
    out_num(end - base);
    out(" peak=");
    out_num(peak_live);
    out("\n");
    return failures == 0 ? 0 : 1;
}

/* ---- a fitting free last block behind the bounded search (PR #128 review) ---------- */

/*
 * The heap ends in a free block with a 1,264-byte area; eight free blocks of 1,024
 * bytes, in the same class [1024, 1280), sit in front of it on that class's list, kept
 * apart by live 16-byte blocks; no larger free block exists. A request with an area of
 * 1,104 bytes probes the eight smaller blocks, finds no larger class, and only the free
 * last block fits. It must be used without growing the heap: "unlimited" leaves the
 * break unrestricted, "pinned" refuses any brk(2) above the current heap end. Before
 * the fix the default build computed the growth as 1,104 - 1,264, which wrapped, and
 * returned ENOMEM in both modes; the debug build appended a new block ("unlimited") or
 * returned ENOMEM ("pinned").
 */
#ifdef SLOP_MALLOC_DEBUG
#define BLOCK_HDR    64UL
#else
#define BLOCK_HDR    32UL
#endif
#define TAIL_AREA    1264UL
#define TAIL_SMALL   1024UL
#define TAIL_WANT    1104UL
#define TAIL_SMALLS  8

static int tail(const char *mode)
{
    unsigned char *small[TAIL_SMALLS];
    unsigned char *sep[TAIL_SMALLS];
    unsigned char *filler;
    unsigned char *p;
    size_t filler_size;
    size_t largest;
    unsigned long base;
    unsigned long end;
    unsigned long before;
    unsigned long call;
    unsigned long grew_by;
    int saved_errno;
    int got_errno;
    int pinned;
    int i;

    if (strcmp(mode, "unlimited") == 0)
        pinned = 0;
    else if (strcmp(mode, "pinned") == 0)
        pinned = 1;
    else
        return 2;
    for (i = 0; i < TAIL_SMALLS; i++) {
        small[i] = t_malloc(TAIL_SMALL - AREA_EXTRA, (unsigned long)i);
        sep[i] = t_malloc(16, 100UL + (unsigned long)i);
        if (small[i] == NULL || sep[i] == NULL)
            return 1;
    }
    /* The only free block is the rest of the first chunk; cut it down to TAIL_AREA. */
    largest = slop_malloc_test_largest_free();
    if (largest < TAIL_AREA + BLOCK_HDR + 1024) {
        fail("first chunk too small for the layout", largest);
        return 1;
    }
    filler_size = largest - BLOCK_HDR - TAIL_AREA - AREA_EXTRA;
    filler = t_malloc(filler_size, 200);
    if (filler == NULL)
        return 1;
    for (i = 0; i < TAIL_SMALLS; i++)
        t_free(small[i], TAIL_SMALL - AREA_EXTRA, (unsigned long)i);
    if (slop_malloc_test_largest_free() != TAIL_AREA) {
        fail("layout: the largest free block is not the 1,264-byte last block",
             slop_malloc_test_largest_free());
        return 1;
    }
    if (slop_malloc_test_check() != 0) {
        fail("layout: heap consistency check", (unsigned long)slop_malloc_test_check());
        return 1;
    }

    slop_malloc_test_heap(&base, &end);
    before = end - base;
    if (pinned)
        slop_malloc_test_brk_limit = before;
    errno = 0;
    p = malloc(TAIL_WANT - AREA_EXTRA);
    saved_errno = errno;
    call = slop_malloc_test_call_last;
    slop_malloc_test_heap(&base, &end);
    grew_by = end - base - before;
    got_errno = p == NULL ? saved_errno : 0;
    if (p == NULL) {
        fail("allocation failed although the free last block fits (errno)",
             (unsigned long)saved_errno);
    } else {
        if (grew_by != 0)
            fail("heap grew although the free last block fits (bytes)", grew_by);
        if ((unsigned long)p < base || (unsigned long)p + TAIL_WANT - AREA_EXTRA > end)
            fail("block outside the arena", (unsigned long)p);
        fill(p, TAIL_WANT - AREA_EXTRA, 300);
    }
    if (slop_malloc_test_check() != 0)
        fail("heap consistency check", (unsigned long)slop_malloc_test_check());

    slop_malloc_test_brk_limit = 0;
    if (p != NULL) {
        if (!intact(p, TAIL_WANT - AREA_EXTRA, TAIL_WANT - AREA_EXTRA, 300))
            fail("block contents changed", TAIL_WANT);
        free(p);
    }
    t_free(filler, filler_size, 200);
    for (i = 0; i < TAIL_SMALLS; i++)
        t_free(sep[i], 16, 100UL + (unsigned long)i);
    if (slop_malloc_test_check() != 0)
        fail("final heap consistency check", (unsigned long)slop_malloc_test_check());

    out("malloc-test: tail ");
    out(mode);
    out(" heap=");
    out_num(before);
    out(" grew=");
    out_num(grew_by);
    out(" call=");
    out_num(call);
    out(" errno=");
    out_num((unsigned long)got_errno);
    out(failures == 0 ? " ok\n" : " FAILED\n");
    return failures == 0 ? 0 : 1;
}

/* ---- differential test ----------------------------------------------------------- */

struct slot {
    unsigned char *p;
    size_t size;
    size_t align;
    unsigned long seed;
};

static struct slot *slots;
static unsigned long nslots;
static unsigned long d_enomem;
static unsigned long d_calls;
static unsigned long d_aligned;

static size_t pick_align(void)
{
    static const size_t aligns[] = {8, 16, 32, 64, 128, 256, 512, 1024, 4096};

    return aligns[rng() % (sizeof aligns / sizeof aligns[0])];
}

static size_t pick_size(unsigned long maxsize)
{
    unsigned long r = rng() % 1000;
    unsigned long hi;

    if (r < 700)
        hi = 256;
    else if (r < 950)
        hi = 16384;
    else if (r < 995)
        hi = 262144;
    else
        hi = maxsize;
    if (hi > maxsize)
        hi = maxsize;
    return between(1, hi);
}

static unsigned long area_of(size_t size)
{
    return ((size + 15) & ~15UL) + AREA_EXTRA;
}

/*
 * The smallest free block that must satisfy a request of `area` bytes (D-121): any
 * block of the request's class when every block of that class fits (classes below 256
 * bytes, and requests at a class's lower bound), otherwise any block of a higher
 * class. A block of the request's own class that fits but lies beyond the probe window
 * may be passed over; that bounds every call at a constant number of steps.
 */
static unsigned long must_fit(unsigned long area)
{
    unsigned long step;
    unsigned long k = 0;

    if (area < 256)
        return area;
    while ((area >> (k + 1)) != 0)
        k++;
    step = 1UL << (k - 2);
    if ((area & (step - 1)) == 0)
        return area;
    return (area & ~(step - 1)) + step;
}

/* A failed allocation of `size` is acceptable only if no free block that must fit
 * exists and the heap cannot grow by the request plus one header and one page within
 * the limit. */
static void check_enomem(size_t size)
{
    unsigned long base;
    unsigned long end;

    d_enomem++;
    if (errno != ENOMEM)
        fail("allocation failed without ENOMEM", size);
    if (slop_malloc_test_largest_free() >= must_fit(area_of(size)))
        fail("allocation failed although a free block fits", size);
    slop_malloc_test_heap(&base, &end);
    if (slop_malloc_test_brk_limit == 0)
        fail("allocation failed without a brk limit", size);
    else if (end - base + area_of(size) + HEADER_MAX + PAGE <= slop_malloc_test_brk_limit)
        fail("allocation failed although the heap could grow", size);
}

static void check_new(const unsigned char *p, size_t size, unsigned long self,
                      size_t align)
{
    unsigned long base;
    unsigned long end;
    unsigned long a = (unsigned long)p;
    unsigned long i;

    if (align < 16)
        align = 16;
    if ((a & (align - 1)) != 0)
        fail("misaligned block", a);
    slop_malloc_test_heap(&base, &end);
    if (a < base || a > end || size > end - a)
        fail("block outside the arena", a);
    for (i = 0; i < nslots; i++) {
        unsigned long b = (unsigned long)slots[i].p;

        if (slots[i].p == NULL || i == self)
            continue;
        if (a < b + slots[i].size && b < a + size)
            fail("blocks overlap", a);
    }
}

static void d_free(unsigned long k)
{
    struct slot *s = &slots[k];

    if (!intact(s->p, s->size, s->size, s->seed))
        fail("contents changed before free", s->size);
    free(s->p);
    d_calls++;
    s->p = NULL;
}

static void d_alloc(unsigned long k, unsigned long maxsize, int zero)
{
    struct slot *s = &slots[k];
    size_t size = pick_size(maxsize);
    unsigned char *p;

    errno = 0;
    if (zero) {
        /* calloc(count, unit) with a unit of 1 to 64 bytes; the size is rounded up. */
        size_t unit = (size_t)1 << (rng() % 7);
        size_t count = (size + unit - 1) / unit;

        size = count * unit;
        p = calloc(count, unit);
    } else {
        p = malloc(size);
    }
    d_calls++;
    if (p == NULL) {
        check_enomem(size);
        return;
    }
    check_new(p, size, k, 16);
    if (zero && !zeroed(p, size))
        fail("calloc did not zero", size);
    s->p = p;
    s->size = size;
    s->align = 16;
    s->seed = rng();
    fill(p, size, s->seed);
}

/* A failed posix_memalign returns ENOMEM and leaves errno and *out unchanged. */
static void check_enomem_aligned(size_t size, size_t align)
{
    unsigned long base;
    unsigned long end;
    unsigned long need = area_of(size);

    if (align > 16)
        need += BLOCK_HDR + align;
    d_enomem++;
    if (slop_malloc_test_largest_free() >= must_fit(need))
        fail("aligned allocation failed although a free block fits", size);
    slop_malloc_test_heap(&base, &end);
    if (slop_malloc_test_brk_limit == 0)
        fail("aligned allocation failed without a brk limit", size);
    else if (end - base + need + HEADER_MAX + PAGE <= slop_malloc_test_brk_limit)
        fail("aligned allocation failed although the heap could grow", size);
}

static void d_alloc_aligned(unsigned long k, unsigned long maxsize)
{
    struct slot *s = &slots[k];
    size_t align = pick_align();
    size_t size = pick_size(maxsize);
    void *p = (void *)1;
    int rc;

    errno = 0;
    rc = posix_memalign(&p, align, size);
    d_calls++;
    d_aligned++;
    if (rc != 0) {
        if (rc != ENOMEM)
            fail("posix_memalign returned an unexpected error", (unsigned long)rc);
        if (errno != 0)
            fail("posix_memalign changed errno", (unsigned long)errno);
        if (p != (void *)1)
            fail("failed posix_memalign changed the output", (unsigned long)p);
        check_enomem_aligned(size, align);
        return;
    }
    if (p == NULL || (unsigned long)p % align != 0) {
        fail("posix_memalign returned an unaligned or null block", (unsigned long)p);
        return;
    }
    check_new(p, size, k, align);
    s->p = p;
    s->size = size;
    s->align = align;
    s->seed = rng();
    fill(p, size, s->seed);
}

static void d_realloc(unsigned long k, unsigned long maxsize)
{
    struct slot *s = &slots[k];
    size_t size = pick_size(maxsize);
    unsigned char *p;

    errno = 0;
    p = realloc(s->p, size);
    d_calls++;
    if (p == NULL) {
        check_enomem(size);
        if (!intact(s->p, s->size, s->size, s->seed))
            fail("failed realloc changed the old block", size);
        return;
    }
    check_new(p, size, k, 16);
    if (!intact(p, s->size, size, s->seed))
        fail("realloc lost contents", size);
    s->p = p;
    s->size = size;
    s->align = 16;
    s->seed = rng();
    fill(p, size, s->seed);
}

static int diff(unsigned long seed, unsigned long n, unsigned long maxsize,
                unsigned long limit, unsigned long count)
{
    unsigned long i;
    unsigned long steps;
    int code;

    rng_state = 0x9e3779b97f4a7c15UL ^ (seed * 0x100000001b3UL);
    slop_malloc_test_brk_limit = limit;
    slop_malloc_test_call_max = 0;
    nslots = count;
    slots = calloc(count, sizeof *slots);
    if (slots == NULL) {
        fail("cannot allocate the model", count);
        return 1;
    }
    for (i = 0; i < n && failures == 0; i++) {
        unsigned long k = rng() % nslots;
        unsigned long r = rng() % 100;

        if (slots[k].p == NULL) {
            if (r < 2) {
                errno = 0;
                if (malloc(0) != NULL)
                    fail("malloc(0) returned a block", 0);
                d_calls++;
            } else if (r < 16) {
                d_alloc(k, maxsize, 1);
            } else if (r < 28) {
                /* realloc(NULL, n) allocates. */
                struct slot *s = &slots[k];
                size_t size = pick_size(maxsize);
                unsigned char *p;

                errno = 0;
                p = realloc(NULL, size);
                d_calls++;
                if (p == NULL) {
                    check_enomem(size);
                } else {
                    check_new(p, size, k, 16);
                    s->p = p;
                    s->size = size;
                    s->align = 16;
                    s->seed = rng();
                    fill(p, size, s->seed);
                }
            } else if (r < 44) {
                d_alloc_aligned(k, maxsize);
            } else {
                d_alloc(k, maxsize, 0);
            }
        } else if (r < 45) {
            d_free(k);
        } else if (r < 47) {
            /* realloc(p, 0) frees and returns NULL. */
            if (!intact(slots[k].p, slots[k].size, slots[k].size, slots[k].seed))
                fail("contents changed before realloc(p, 0)", slots[k].size);
            if (realloc(slots[k].p, 0) != NULL)
                fail("realloc(p, 0) returned a block", 0);
            d_calls++;
            slots[k].p = NULL;
        } else if (r < 85) {
            d_realloc(k, maxsize);
        } else {
            if (!intact(slots[k].p, slots[k].size, slots[k].size, slots[k].seed))
                fail("contents changed", slots[k].size);
        }
        if (i % 512 == 0) {
            code = slop_malloc_test_check();
            if (code != 0)
                fail("heap consistency check", (unsigned long)code);
        }
    }
    steps = i;
    for (i = 0; i < nslots; i++) {
        if (slots[i].p != NULL)
            d_free(i);
    }
    free(slots);
    code = slop_malloc_test_check();
    if (code != 0)
        fail("final heap consistency check", (unsigned long)code);
    out("malloc-test: diff seed=");
    out_num(seed);
    out(" steps=");
    out_num(steps);
    out(" calls=");
    out_num(d_calls);
    out(" aligned=");
    out_num(d_aligned);
    out(" enomem=");
    out_num(d_enomem);
    out(" maxcall=");
    out_num(slop_malloc_test_call_max);
    out(" largest-free=");
    out_num(slop_malloc_test_largest_free());
    out(failures == 0 ? " ok\n" : " FAILED\n");
    return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    unsigned long a;
    unsigned long b;
    unsigned long c;
    unsigned long d;
    unsigned long e;

    if ((argc == 4 || argc == 5) && strcmp(argv[1], "scale") == 0 &&
        parse_num(argv[3], &a) == 0 && a >= 16 &&
        (argc == 4 || parse_num(argv[4], &budget) == 0))
        return scale(argv[2], a);
    if (argc == 7 && strcmp(argv[1], "diff") == 0 && parse_num(argv[2], &a) == 0 &&
        parse_num(argv[3], &b) == 0 && parse_num(argv[4], &c) == 0 && c >= 1 &&
        parse_num(argv[5], &d) == 0 && parse_num(argv[6], &e) == 0 && e >= 1)
        return diff(a, b, c, d, e);
    if (argc == 3 && strcmp(argv[1], "tail") == 0)
        return tail(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "probe") == 0)
        return malloc_test_probe(argc, argv);
    out("usage: malloc-test scale WORKLOAD N [BUDGET] | diff SEED OPS MAXSIZE LIMIT SLOTS"
        " | tail unlimited|pinned | probe MODE [ARG...]\n");
    return 2;
}
