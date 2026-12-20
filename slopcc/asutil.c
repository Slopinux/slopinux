/*
 * slopas: diagnostics, memory, and the two container types (block vectors and chunked
 * byte buffers). Every diagnostic is one line `FILE:LINE: error: MESSAGE` (control bytes
 * written as \xNN, a message over 1023 bytes cut with a note); after AS_MAX_ERRORS
 * errors, or when the arena limit is reached, assembly stops.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "as.h"

/* Writes `s`, control bytes (below 0x20 and 0x7f) as \xNN, as slopld does. */
static void put_escaped(FILE *f, const char *s)
{
    const unsigned char *p;

    for (p = (const unsigned char *)s; *p != 0; p++) {
        if (*p < 0x20 || *p == 0x7f)
            (void)fprintf(f, "\\x%02x", (unsigned)*p);
        else
            (void)putc(*p, f);
    }
}

/* Writes the formatted message escaped; a message longer than the buffer is cut, and
 * says so. */
static void put_message(FILE *f, const char *fmt, va_list ap)
{
    char msg[1024];
    int len = vsnprintf(msg, sizeof msg, fmt, ap);

    put_escaped(f, msg);
    if (len >= (int)sizeof msg)
        (void)fprintf(f, "... [cut at %u of %d bytes]", (unsigned)sizeof msg - 1u, len);
}

void as_say(FILE *f, const char *fmt, ...)
{
    va_list ap;

    (void)fputs("slopas: ", f);
    va_start(ap, fmt);
    put_message(f, fmt, ap);
    va_end(ap);
    (void)putc('\n', f);
}

static void report(struct as *as, unsigned line, const char *fmt, va_list ap)
{
    if (as->stop)
        return;
    put_escaped(as->diag, as->file);
    (void)fprintf(as->diag, ":%u: error: ", line);
    put_message(as->diag, fmt, ap);
    (void)putc('\n', as->diag);
    as->errors++;
    if (as->errors >= AS_MAX_ERRORS) {
        (void)fprintf(as->diag, "slopas: error: too many errors (%d), stopping\n", as->errors);
        as->stop = 1;
    }
}

void as_error(struct as *as, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(as, as->line, fmt, ap);
    va_end(ap);
}

void as_error_at(struct as *as, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    report(as, line, fmt, ap);
    va_end(ap);
}

void *as_alloc(struct as *as, size_t size)
{
    void *p;

    if (as->stop)
        return NULL;
    p = cc_arena_alloc(&as->arena, size);
    if (p == NULL) {
        (void)fprintf(as->diag, "slopas: error: memory limit of %lu bytes exceeded\n",
                      (unsigned long)as->arena.limit);
        as->errors++;
        as->stop = 1;
    }
    return p;
}

void *as_zalloc(struct as *as, size_t size)
{
    void *p = as_alloc(as, size);

    if (p != NULL)
        memset(p, 0, size);
    return p;
}

char *as_strndup(struct as *as, const char *s, size_t len)
{
    char *p = as_alloc(as, len + 1);

    if (p != NULL) {
        memcpy(p, s, len);
        p[len] = '\0';
    }
    return p;
}

void as_vec_init(struct as_vec *v, size_t esize)
{
    v->blocks = NULL;
    v->nblocks = 0;
    v->capblocks = 0;
    v->count = 0;
    v->esize = esize;
}

/* Blocks 0 .. steps-1 hold 1 << (shift + k) units, the later ones 1 << (shift + steps).
 * Returns the block that holds unit `i` and sets `*off` to its place in the block. */
static size_t locate(uint64_t i, unsigned shift, unsigned steps, uint64_t *off)
{
    uint64_t first = (((uint64_t)1 << steps) - 1u) << shift; /* units before the fixed ones */
    uint64_t q;
    size_t k = 0;

    if (i >= first) {
        *off = (i - first) & (((uint64_t)1 << (shift + steps)) - 1u);
        return steps + (size_t)((i - first) >> (shift + steps));
    }
    q = (i >> shift) + 1u;
    while (q >> (k + 1u))
        k++;
    *off = i - ((((uint64_t)1 << k) - 1u) << shift);
    return k;
}

static size_t block_units(size_t k, unsigned shift, unsigned steps)
{
    return (size_t)1 << (shift + (k < steps ? k : steps));
}

void *as_vec_push(struct as *as, struct as_vec *v)
{
    uint64_t i;
    size_t b = locate(v->count, AS_VEC_FIRST_SHIFT, AS_VEC_STEPS, &i);
    unsigned char *elem;

    if (b >= v->nblocks) {
        if (v->nblocks == v->capblocks) {
            size_t cap = v->capblocks ? v->capblocks * 2u : 4u;
            unsigned char **nb = as_alloc(as, cap * sizeof *nb);

            if (nb == NULL)
                return NULL;
            if (v->nblocks)
                memcpy(nb, v->blocks, v->nblocks * sizeof *nb);
            v->blocks = nb;
            v->capblocks = cap;
        }
        v->blocks[v->nblocks] =
            as_alloc(as, block_units(b, AS_VEC_FIRST_SHIFT, AS_VEC_STEPS) * v->esize);
        if (v->blocks[v->nblocks] == NULL)
            return NULL;
        v->nblocks++;
    }
    elem = v->blocks[b] + (size_t)i * v->esize;
    memset(elem, 0, v->esize);
    v->count++;
    return elem;
}

void *as_vec_at(const struct as_vec *v, size_t i)
{
    uint64_t off;
    size_t b = locate(i, AS_VEC_FIRST_SHIFT, AS_VEC_STEPS, &off);

    return v->blocks[b] + (size_t)off * v->esize;
}

int as_bytes_append(struct as *as, struct as_bytes *b, const void *data, size_t len)
{
    const unsigned char *src = data;

    while (len > 0) {
        uint64_t off;
        size_t k = locate(b->len, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS, &off), n;
        size_t size = block_units(k, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS);
        unsigned char **chunk;

        if (b->chunks.esize == 0)
            as_vec_init(&b->chunks, sizeof(unsigned char *));
        if (k >= b->chunks.count) {
            chunk = as_vec_push(as, &b->chunks);
            if (chunk == NULL)
                return -1;
            *chunk = as_alloc(as, size);
            if (*chunk == NULL)
                return -1;
        }
        chunk = as_vec_at(&b->chunks, k);
        n = size - (size_t)off;
        if (n > len)
            n = len;
        memcpy(*chunk + off, src, n);
        src += n;
        len -= n;
        b->len += n;
    }
    return 0;
}

/* Chunk `i` of `b` and the number of its bytes in use (0 past the end). */
const unsigned char *as_bytes_piece(const struct as_bytes *b, size_t i, size_t *len)
{
    uint64_t off, start;
    size_t size;

    if (i >= b->chunks.count) {
        *len = 0;
        return NULL;
    }
    /* the place of chunk i's first byte: the doubling chunks before it, then the fixed */
    if (i <= AS_CHUNK_STEPS)
        start = (((uint64_t)1 << i) - 1u) << AS_CHUNK_FIRST_SHIFT;
    else
        start = ((((uint64_t)1 << AS_CHUNK_STEPS) - 1u) << AS_CHUNK_FIRST_SHIFT) +
                (uint64_t)(i - AS_CHUNK_STEPS) * AS_CHUNK;
    size = block_units(i, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS);
    off = b->len - start;
    *len = off < size ? (size_t)off : size;
    return *(unsigned char *const *)as_vec_at(&b->chunks, i);
}

unsigned char as_bytes_at(const struct as_bytes *b, uint64_t i)
{
    uint64_t off;
    size_t k = locate(i, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS, &off);

    return (*(unsigned char *const *)as_vec_at(&b->chunks, k))[off];
}

/* Copies bytes [from, from + n) of `b` to `out`. */
void as_bytes_read(const struct as_bytes *b, uint64_t from, uint64_t n, unsigned char *out)
{
    while (n > 0) {
        uint64_t off;
        size_t k = locate(from, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS, &off);
        size_t size = block_units(k, AS_CHUNK_FIRST_SHIFT, AS_CHUNK_STEPS);
        uint64_t m = size - off < n ? size - off : n;

        memcpy(out, *(unsigned char *const *)as_vec_at(&b->chunks, k) + off, (size_t)m);
        out += m;
        from += m;
        n -= m;
    }
}

void as_bytes_copy(const struct as_bytes *b, unsigned char *out)
{
    size_t i, n;

    for (i = 0; i < b->chunks.count; i++) {
        const unsigned char *p = as_bytes_piece(b, i, &n);

        memcpy(out, p, n);
        out += n;
    }
}

void as_init(struct as *as)
{
    memset(as, 0, sizeof *as);
    as->diag = stderr;
    cc_arena_init(&as->arena, AS_ARENA_LIMIT);
    as_vec_init(&as->secs, sizeof(struct as_sec *));
    as_vec_init(&as->syms, sizeof(struct as_sym *));
    as_vec_init(&as->chain, sizeof(struct as_sym *));
    as_vec_init(&as->lcomms, sizeof(struct as_lcomm));
}

void as_release(struct as *as)
{
    cc_arena_release(&as->arena);
}
