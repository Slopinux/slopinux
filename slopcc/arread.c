/*
 * Reading System V / GNU `ar` archives for slopld (arfile.h).
 */

#include <string.h>

#include "arfile.h"

int ar_is_archive(const unsigned char *data, size_t size)
{
    return size >= AR_MAGIC_SIZE && memcmp(data, AR_MAGIC, AR_MAGIC_SIZE) == 0;
}

static int bad(struct tool *t, const struct archive *a, size_t off, const char *msg)
{
    tool_error(t, "%s: archive member at offset %zu: %s", a->path, off, msg);
    return 0;
}

/* The decimal size field: digits, then only spaces. */
static int parse_size(const unsigned char *f, size_t *out)
{
    size_t v = 0;
    unsigned i = 0;

    if (f[0] < '0' || f[0] > '9')
        return 0;
    for (; i < 10 && f[i] >= '0' && f[i] <= '9'; i++)
        v = v * 10 + (size_t)(f[i] - '0'); /* at most 9,999,999,999: no overflow */
    for (; i < 10; i++) {
        if (f[i] != ' ')
            return 0;
    }
    *out = v;
    return 1;
}

/* Length of the name field up to its trailing spaces. */
static unsigned field_len(const unsigned char *f, unsigned n)
{
    while (n > 0 && f[n - 1] == ' ')
        n--;
    return n;
}

static char *copy_name(struct tool *t, const unsigned char *p, size_t n)
{
    char *s = tool_alloc(t, n + 1);

    if (s != NULL) {
        memcpy(s, p, n);
        s[n] = '\0';
    }
    return s;
}

/* 1 if p[0..n) is a usable member name: not empty, no "/", NUL or newline. */
static int good_name(const unsigned char *p, size_t n)
{
    size_t i;

    if (n == 0)
        return 0;
    for (i = 0; i < n; i++) {
        if (p[i] == '/' || p[i] == '\0' || p[i] == '\n')
            return 0;
    }
    return 1;
}

static int long_name(struct tool *t, struct archive *a, size_t off,
                     const unsigned char *field, unsigned flen,
                     const unsigned char *table, size_t table_size, const char **name)
{
    size_t idx = 0, end;
    unsigned i;

    if (table == NULL)
        return bad(t, a, off, "long name without a long-name table before it");
    for (i = 1; i < flen; i++) {
        if (field[i] < '0' || field[i] > '9')
            return bad(t, a, off, "unrecognised member name");
        idx = idx * 10 + (size_t)(field[i] - '0'); /* at most 15 digits: no overflow */
    }
    if (idx >= table_size)
        return bad(t, a, off, "long name outside the long-name table");
    for (end = idx; end < table_size && table[end] != '/' && table[end] != '\n'; end++)
        ;
    if (end + 1 >= table_size || table[end] != '/' || table[end + 1] != '\n')
        return bad(t, a, off, "long name does not end in \"/\\n\"");
    if (!good_name(table + idx, end - idx))
        return bad(t, a, off, "invalid member name");
    *name = copy_name(t, table + idx, end - idx);
    return *name != NULL;
}

static int read_index(struct tool *t, struct archive *a, size_t off,
                      const unsigned char *p, size_t size)
{
    size_t n, i, pos;

    if (size < 4)
        return bad(t, a, off, "symbol index too small");
    n = (size_t)p[0] << 24 | (size_t)p[1] << 16 | (size_t)p[2] << 8 | p[3];
    if (n > (size - 4) / 4)
        return bad(t, a, off, "symbol index count does not fit its size");
    a->nsym = n;
    a->sym = tool_array(t, n == 0 ? 1 : n, sizeof *a->sym);
    if (a->sym == NULL)
        return 0;
    pos = 4 + 4 * n;
    for (i = 0; i < n; i++) {
        const unsigned char *s = p + pos;
        const unsigned char *nul = memchr(s, 0, size - pos);

        if (nul == NULL)
            return bad(t, a, off, "symbol index names run past its end");
        a->sym[i].name = (const char *)s;
        pos += (size_t)(nul - s) + 1;
        /* The header offset is resolved to a member once all members are known. */
        a->sym[i].member = (size_t)p[4 + 4 * i] << 24 | (size_t)p[5 + 4 * i] << 16 |
                           (size_t)p[6 + 4 * i] << 8 | p[7 + 4 * i];
    }
    a->has_index = 1;
    return 1;
}

/* Replaces each index entry's header offset by the index of its member. */
static int resolve_index(struct tool *t, struct archive *a, size_t index_off)
{
    size_t i;

    for (i = 0; i < a->nsym; i++) {
        size_t want = a->sym[i].member, lo = 0, hi = a->nmember;

        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;

            if (a->member[mid].hdr < want)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == a->nmember || a->member[lo].hdr != want) {
            tool_error(t, "%s: archive member at offset %zu: symbol index entry %s names "
                       "offset %zu, which is no member", a->path, index_off,
                       a->sym[i].name, want);
            return 0;
        }
        a->sym[i].member = lo;
    }
    return 1;
}

int ar_parse(struct tool *t, struct archive *a, const char *path,
             const unsigned char *data, size_t size)
{
    const unsigned char *table = NULL;
    size_t table_size = 0, off = AR_MAGIC_SIZE, cap = 0, index_off = 0;
    int seen_member = 0;

    memset(a, 0, sizeof *a);
    a->path = path;
    if (size >= AR_MAGIC_SIZE && memcmp(data, "!<thin>\n", AR_MAGIC_SIZE) == 0) {
        tool_error(t, "%s: thin archives are not supported", path);
        return 0;
    }
    if (!ar_is_archive(data, size)) {
        tool_error(t, "%s: not an archive", path);
        return 0;
    }
    while (off < size) {
        const unsigned char *h = data + off;
        const unsigned char *body;
        size_t msize, next;
        unsigned flen;

        if (size - off < AR_HDR_SIZE)
            return bad(t, a, off, "truncated header");
        if (h[58] != '`' || h[59] != '\n')
            return bad(t, a, off, "header does not end in \"`\\n\"");
        if (!parse_size(h + 48, &msize))
            return bad(t, a, off, "size is not a decimal number");
        if (msize > size - off - AR_HDR_SIZE)
            return bad(t, a, off, "member runs past the end of the archive");
        body = h + AR_HDR_SIZE;
        next = off + AR_HDR_SIZE + msize;
        if (msize % 2 != 0) {
            if (next >= size || data[next] != '\n')
                return bad(t, a, off, "missing padding byte after an odd-sized member");
            next++;
        }
        flen = field_len(h, 16);
        if (flen == 1 && h[0] == '/') {
            if (off != AR_MAGIC_SIZE)
                return bad(t, a, off, "the symbol index is not the first member");
            if (!read_index(t, a, off, body, msize))
                return 0;
            index_off = off;
        } else if (flen == 2 && h[0] == '/' && h[1] == '/') {
            if (table != NULL)
                return bad(t, a, off, "a second long-name table");
            if (seen_member)
                return bad(t, a, off, "the long-name table comes after a member");
            table = body;
            table_size = msize;
        } else if (flen >= 7 && memcmp(h, "/SYM64/", 7) == 0) {
            return bad(t, a, off, "64-bit symbol indexes are not supported");
        } else {
            const char *name = NULL;

            if (flen >= 2 && h[0] == '/') {
                if (!long_name(t, a, off, h, flen, table, table_size, &name))
                    return 0;
            } else {
                if (flen < 2 || h[flen - 1] != '/' || !good_name(h, flen - 1))
                    return bad(t, a, off, "unrecognised member name");
                name = copy_name(t, h, flen - 1);
                if (name == NULL)
                    return 0;
            }
            if (a->nmember == cap) {
                size_t ncap = cap == 0 ? 64 : cap * 2;
                struct ar_member *m = tool_array(t, ncap, sizeof *m);

                if (m == NULL)
                    return 0;
                if (cap != 0)
                    memcpy(m, a->member, cap * sizeof *m);
                a->member = m;
                cap = ncap;
            }
            a->member[a->nmember].name = name;
            a->member[a->nmember].data = body;
            a->member[a->nmember].size = msize;
            a->member[a->nmember].hdr = off;
            a->nmember++;
            seen_member = 1;
        }
        off = next;
    }
    return a->has_index ? resolve_index(t, a, index_off) : 1;
}
