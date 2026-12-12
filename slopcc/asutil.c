/*
 * slopas: diagnostics, memory, and the two container types (block vectors and chunked
 * byte buffers). Every diagnostic is one line `FILE:LINE: error: MESSAGE`; after
 * AS_MAX_ERRORS errors, or when the arena limit is reached, assembly stops.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "as.h"

static void report(struct as *as, unsigned line, const char *fmt, va_list ap)
{
    char msg[512];

    if (as->stop)
        return;
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    (void)fprintf(as->diag, "%s:%u: error: %s\n", as->file, line, msg);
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

void *as_vec_push(struct as *as, struct as_vec *v)
{
    size_t b = v->count / AS_VEC_BLOCK, i = v->count % AS_VEC_BLOCK;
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
        v->blocks[v->nblocks] = as_alloc(as, AS_VEC_BLOCK * v->esize);
        if (v->blocks[v->nblocks] == NULL)
            return NULL;
        v->nblocks++;
    }
    elem = v->blocks[b] + i * v->esize;
    memset(elem, 0, v->esize);
    v->count++;
    return elem;
}

void *as_vec_at(const struct as_vec *v, size_t i)
{
    return v->blocks[i / AS_VEC_BLOCK] + (i % AS_VEC_BLOCK) * v->esize;
}

int as_bytes_append(struct as *as, struct as_bytes *b, const void *data, size_t len)
{
    const unsigned char *src = data;

    while (len > 0) {
        size_t off = (size_t)(b->len % AS_CHUNK), n;
        unsigned char **chunk;

        if (off == 0 && b->len / AS_CHUNK >= b->chunks.count) {
            if (b->chunks.esize == 0)
                as_vec_init(&b->chunks, sizeof(unsigned char *));
            chunk = as_vec_push(as, &b->chunks);
            if (chunk == NULL)
                return -1;
            *chunk = as_alloc(as, AS_CHUNK);
            if (*chunk == NULL)
                return -1;
        }
        chunk = as_vec_at(&b->chunks, (size_t)(b->len / AS_CHUNK));
        n = AS_CHUNK - off;
        if (n > len)
            n = len;
        memcpy(*chunk + off, src, n);
        src += n;
        len -= n;
        b->len += n;
    }
    return 0;
}

void as_bytes_copy(const struct as_bytes *b, unsigned char *out)
{
    uint64_t left = b->len;
    size_t i = 0;

    while (left > 0) {
        unsigned char **chunk = as_vec_at(&b->chunks, i++);
        size_t n = left > AS_CHUNK ? AS_CHUNK : (size_t)left;

        memcpy(out, *chunk, n);
        out += n;
        left -= n;
    }
}

void as_init(struct as *as)
{
    memset(as, 0, sizeof *as);
    as->diag = stderr;
    cc_arena_init(&as->arena, AS_ARENA_LIMIT);
    as_vec_init(&as->secs, sizeof(struct as_sec *));
    as_vec_init(&as->syms, sizeof(struct as_sym *));
    as_vec_init(&as->lcomms, sizeof(struct as_lcomm));
}

void as_release(struct as *as)
{
    cc_arena_release(&as->arena);
}
