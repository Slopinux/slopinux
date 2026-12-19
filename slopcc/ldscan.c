/*
 * The order in which slopld examines an archive's symbol index (ld.h, struct ld_scan;
 * docs/slopcc/README.md §12, "Archives").
 *
 * The archive rule examines the index again and again, in index order, as long as a
 * pass links a member. Examining every entry in every pass costs passes times entries;
 * a chain of members listed in the wrong order takes one pass per member. This file
 * gives add_archive() exactly the examinations that can link a member, in the same
 * order, and skips the others:
 *
 *  - An entry is examined only while its name is wanted (undefined with a non-weak
 *    reference, or common). A name's state changes only when an object that has the
 *    name among its global symbols is linked; add_archive() then calls ld_scan_wanted()
 *    for each of its names that is wanted, which makes the name's later entries due in
 *    this pass and all of its entries queued for the next pass. The next pass starts
 *    only if ld_scan_rescan() is called during this one: GNU ld starts another pass
 *    only when a linked member adds to its undefs list (ldsym.c, ld->undefs_grown).
 *  - An entry that can never link its member again is forgotten: its member is linked,
 *    or its name is common and the member does not define it strongly (a common symbol
 *    only stays common or becomes strongly defined).
 *  - Pass 1 examines every name from its first entry, as the full scan does; a name that
 *    is not wanted at its first due entry rests until ld_scan_wanted() is called for it.
 *
 * So each entry is examined once per time its name becomes wanted, plus once more when
 * it is forgotten: the total work is proportional to the index entries and to the global
 * symbols of the linked members (times a logarithm for the heap), not to the number of
 * passes. Memory: at most 33 bytes per index entry, besides the 16 that ar_parse keeps.
 */

#include <string.h>

#include "ld.h"

#define SCAN_NOW 1u           /* the group is in the heap or being examined */
#define SCAN_NEXT 2u          /* the group is in the next pass's list */

static uint32_t scan_hash(const char *s, uint32_t mask)
{
    uint32_t h = 2166136261u;

    while (*s != '\0') {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h & mask;
}

static const char *group_name(const struct ld_scan *s, uint32_t g)
{
    return s->a->sym[s->ent[s->start[g]]].name;
}

/* The first live slot of ent[] at or after `i` (s->nsym if none). */
static uint32_t find_live(struct ld_scan *s, uint32_t i)
{
    uint32_t r = i, n;

    while (s->live[r] != r)
        r = s->live[r];
    while (s->live[i] != r) {
        n = s->live[i];
        s->live[i] = r;
        i = n;
    }
    return r;
}

static uint32_t key(const struct ld_scan *s, uint32_t g)
{
    return s->ent[s->cur[g]];
}

static void heap_push(struct ld_scan *s, uint32_t g)
{
    size_t i = s->nheap++;

    while (i > 0) {
        size_t p = (i - 1) / 2;

        if (key(s, s->heap[p]) < key(s, g))
            break;
        s->heap[i] = s->heap[p];
        i = p;
    }
    s->heap[i] = g;
}

static uint32_t heap_pop(struct ld_scan *s)
{
    uint32_t top = s->heap[0], last = s->heap[--s->nheap];
    size_t i = 0;

    for (;;) {
        size_t c = 2 * i + 1;

        if (c >= s->nheap)
            break;
        if (c + 1 < s->nheap && key(s, s->heap[c + 1]) < key(s, s->heap[c]))
            c++;
        if (key(s, last) < key(s, s->heap[c]))
            break;
        s->heap[i] = s->heap[c];
        i = c;
    }
    if (s->nheap > 0)
        s->heap[i] = last;
    return top;
}

/* Makes group g due in this pass from its first live slot at or after `slot`. */
static void make_due(struct ld_scan *s, uint32_t g, uint32_t slot)
{
    uint32_t j = find_live(s, slot);

    if (j < s->start[g + 1]) {
        s->cur[g] = j;
        s->flag[g] |= SCAN_NOW;
        heap_push(s, g);
    } else {
        s->flag[g] &= (unsigned char)~SCAN_NOW;
    }
}

int ld_scan_init(struct tool *t, struct ld_scan *s, const struct archive *a)
{
    uint32_t n, k, g, hsize = 1;
    uint32_t *gid;

    memset(s, 0, sizeof *s);
    s->a = a;
    /* Each index entry takes a 4-byte offset in a file below TOOL_MAX_FILE, so this
       cannot happen; it keeps the 32-bit slots right should that limit ever grow. */
    if (a->nsym >= 0xffffffffu) {
        tool_error(t, "%s: more than %u symbol index entries", a->path, 0xfffffffeu);
        return 0;
    }
    n = (uint32_t)a->nsym;
    s->nsym = n;
    while (hsize < n / 2)
        hsize *= 2;
    s->hmask = hsize - 1;
    s->head = tool_array(t, hsize, sizeof *s->head);
    s->hnext = tool_array(t, n == 0 ? 1 : n, sizeof *s->hnext);
    s->start = tool_array(t, (size_t)n + 1, sizeof *s->start);
    s->ent = tool_array(t, n == 0 ? 1 : n, sizeof *s->ent);
    gid = s->live = tool_array(t, (size_t)n + 1, sizeof *s->live);
    if (s->head == NULL || s->hnext == NULL || s->start == NULL || s->ent == NULL ||
        gid == NULL)
        return 0;
    /* Group the entries by name; start[g] is first the group's first entry. */
    for (k = 0; k < n; k++) {
        const char *name = a->sym[k].name;
        uint32_t h = scan_hash(name, s->hmask), c;

        for (c = s->head[h]; c != 0; c = s->hnext[c - 1]) {
            if (strcmp(a->sym[s->start[c - 1]].name, name) == 0)
                break;
        }
        if (c == 0) {
            g = s->ngroup++;
            s->start[g] = k;
            s->hnext[g] = s->head[h];
            s->head[h] = g + 1;
            c = g + 1;
        }
        gid[k] = c - 1;
    }
    /* The entries of each group, in index order: a counting sort. */
    memset(s->start, 0, ((size_t)s->ngroup + 1) * sizeof *s->start);
    for (k = 0; k < n; k++)
        s->start[gid[k] + 1]++;
    for (g = 0; g < s->ngroup; g++)
        s->start[g + 1] += s->start[g];
    for (k = 0; k < n; k++)
        s->ent[s->start[gid[k]]++] = k;
    for (g = s->ngroup; g > 0; g--)
        s->start[g] = s->start[g - 1];
    s->start[0] = 0;
    for (k = 0; k <= n; k++)
        s->live[k] = k;
    g = s->ngroup == 0 ? 1 : (uint32_t)s->ngroup;
    s->cur = tool_array(t, g, sizeof *s->cur);
    s->flag = tool_zalloc(t, g);
    s->heap = tool_array(t, g, sizeof *s->heap);
    s->next = tool_array(t, g, sizeof *s->next);
    if (s->cur == NULL || s->flag == NULL || s->heap == NULL || s->next == NULL)
        return 0;
    /* Pass 1 examines every name from its first entry. */
    for (g = 0; g < s->ngroup; g++) {
        s->flag[g] = SCAN_NEXT;
        s->next[g] = g;
    }
    s->nnext = s->ngroup;
    s->rescan = 1;
    return 1;
}

int ld_scan_next(struct ld_scan *s, size_t *entry)
{
    if (s->nheap == 0) {
        size_t i;

        if (!s->rescan) {
            for (i = 0; i < s->nnext; i++)
                s->flag[s->next[i]] &= (unsigned char)~SCAN_NEXT;
            s->nnext = 0;
            return 0;
        }
        for (i = 0; i < s->nnext; i++) {
            uint32_t g = s->next[i];

            s->flag[g] &= (unsigned char)~SCAN_NEXT;
            make_due(s, g, s->start[g]);
        }
        s->nnext = 0;
        s->rescan = 0;
        if (s->nheap == 0)
            return 0;
    }
    s->group = heap_pop(s);
    *entry = s->ent[s->cur[s->group]];
    return 1;
}

void ld_scan_keep(struct ld_scan *s)
{
    s->flag[s->group] &= (unsigned char)~SCAN_NOW;
}

void ld_scan_forget(struct ld_scan *s)
{
    uint32_t g = s->group, j = s->cur[g];

    s->live[j] = j + 1;
    make_due(s, g, j + 1);
}

void ld_scan_wanted(struct ld_scan *s, const char *name, size_t entry)
{
    uint32_t c, g, lo, hi;

    for (c = s->head[scan_hash(name, s->hmask)]; c != 0; c = s->hnext[c - 1]) {
        if (strcmp(group_name(s, c - 1), name) == 0)
            break;
    }
    if (c == 0)
        return;
    g = c - 1;
    if (!(s->flag[g] & SCAN_NEXT)) {
        s->flag[g] |= SCAN_NEXT;
        s->next[s->nnext++] = g;
    }
    if (s->flag[g] & SCAN_NOW)
        return;
    /* The group's first slot whose entry comes after `entry` in the index. */
    lo = s->start[g];
    hi = s->start[g + 1];
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;

        if (s->ent[mid] <= entry)
            lo = mid + 1;
        else
            hi = mid;
    }
    make_due(s, g, lo);
}

void ld_scan_rescan(struct ld_scan *s)
{
    s->rescan = 1;
}
