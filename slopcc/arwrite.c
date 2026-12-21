/*
 * Writing System V / GNU `ar` archives for sloparc (arfile.h).
 */

#include <string.h>

#include "arfile.h"
#include "elf.h"
#include "elfobj.h"

/* Members and symbol index entries; each needs 4 bytes of the 32-bit index. */
#define AR_MAX_SIZE 0xffffffffu

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash != NULL ? slash + 1 : path;
}

/* A header field: `s` left-aligned, padded with spaces to `width`. */
static void field(unsigned char *p, const char *s, size_t width)
{
    size_t n = strlen(s);

    memset(p, ' ', width);
    memcpy(p, s, n < width ? n : width);
}

static void header(struct buf *out, const char *name, const char *date, const char *uid,
                   const char *gid, const char *mode, size_t size)
{
    unsigned char h[AR_HDR_SIZE];
    char num[24];

    field(h, name, 16);
    field(h + 16, date, 12);
    field(h + 28, uid, 6);
    field(h + 34, gid, 6);
    field(h + 40, mode, 8);
    (void)snprintf(num, sizeof num, "%zu", size);
    field(h + 48, num, 10);
    h[58] = '`';
    h[59] = '\n';
    buf_put(out, h, sizeof h);
}

static void be32(struct buf *b, uint32_t v)
{
    unsigned char p[4];

    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16 & 0xffu);
    p[2] = (unsigned char)(v >> 8 & 0xffu);
    p[3] = (unsigned char)(v & 0xffu);
    buf_put(b, p, 4);
}

/* 1 if symbol `s` goes into the index: defined (or common), global or weak. */
static int indexed(const struct eobj_sym *s)
{
    return (s->bind == STB_GLOBAL || s->bind == STB_WEAK) && s->shndx != SHN_UNDEF;
}

int ar_build(struct tool *t, const struct ar_input *in, size_t n, struct buf *out)
{
    struct eobj *obj;
    const char **names;
    size_t *hdr, *long_off;
    struct buf table, index;
    size_t i, j, nsym = 0, strsize = 0, index_size, pos;

    obj = tool_array(t, n == 0 ? 1 : n, sizeof *obj);
    names = tool_array(t, n == 0 ? 1 : n, sizeof *names);
    hdr = tool_array(t, n == 0 ? 1 : n, sizeof *hdr);
    long_off = tool_array(t, n == 0 ? 1 : n, sizeof *long_off);
    if (obj == NULL || names == NULL || hdr == NULL || long_off == NULL)
        return 0;
    buf_init(&table, t);
    buf_init(&index, t);

    /* Names, the objects' symbols and the long-name table. */
    for (i = 0; i < n; i++) {
        const char *name = base_name(in[i].path);

        if (name[0] == '\0' || strchr(name, '\n') != NULL) {
            tool_error(t, "%s: not a usable member name", in[i].path);
            return 0;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(names[j], name) == 0) {
                tool_error(t, "%s: a second member named %s (from %s)", in[i].path, name,
                           in[j].path);
                return 0;
            }
        }
        names[i] = name;
        if (!eobj_parse(t, &obj[i], in[i].path, in[i].data, in[i].size))
            return 0;
        /* The index lists global and weak symbols; another binding in the global part
           (reserved, OS- or processor-specific) is refused, as slopld refuses it. */
        for (j = obj[i].first_global; j < obj[i].nsym; j++) {
            const struct eobj_sym *s = &obj[i].sym[j];

            if (s->bind != STB_GLOBAL && s->bind != STB_WEAK) {
                tool_error(t, "%s: symbol %s: unsupported symbol binding %u", in[i].path,
                           s->name[0] != '\0' ? s->name : "(unnamed)", (unsigned)s->bind);
                return 0;
            }
        }
        for (j = obj[i].first_global; j < obj[i].nsym; j++) {
            if (!indexed(&obj[i].sym[j]))
                continue;
            nsym++;
            strsize += strlen(obj[i].sym[j].name) + 1;
            if (strsize > AR_MAX_SIZE || nsym > AR_MAX_SIZE / 4) {
                tool_error(t, "the symbol index would exceed %u bytes", AR_MAX_SIZE);
                return 0;
            }
        }
        if (strlen(name) > 15) {
            long_off[i] = table.len;
            buf_puts(&table, name);
            buf_puts(&table, "/\n");
        }
    }
    if (table.len % 2 != 0)
        buf_puts(&table, "\n");

    /* Member header offsets: magic, index, long-name table, then the members. */
    index_size = 4 + 4 * nsym + strsize;
    index_size += index_size % 2;
    pos = AR_MAGIC_SIZE + AR_HDR_SIZE + index_size;
    if (table.len != 0)
        pos += AR_HDR_SIZE + table.len;
    for (i = 0; i < n; i++) {
        hdr[i] = pos;
        if (pos > AR_MAX_SIZE) {
            tool_error(t, "the archive would exceed %u bytes", AR_MAX_SIZE);
            return 0;
        }
        pos += AR_HDR_SIZE + in[i].size + in[i].size % 2;
    }

    be32(&index, (uint32_t)nsym);
    for (i = 0; i < n; i++) {
        for (j = obj[i].first_global; j < obj[i].nsym; j++) {
            if (indexed(&obj[i].sym[j]))
                be32(&index, (uint32_t)hdr[i]);
        }
    }
    for (i = 0; i < n; i++) {
        for (j = obj[i].first_global; j < obj[i].nsym; j++) {
            if (indexed(&obj[i].sym[j]))
                buf_put(&index, obj[i].sym[j].name, strlen(obj[i].sym[j].name) + 1);
        }
    }
    buf_pad(&index, 2);
    if (table.failed || index.failed)
        return 0;

    buf_put(out, AR_MAGIC, AR_MAGIC_SIZE);
    header(out, "/", "0", "0", "0", "0", index.len);
    buf_put(out, index.data, index.len);
    if (table.len != 0) {
        header(out, "//", "", "", "", "", table.len);
        buf_put(out, table.data, table.len);
    }
    for (i = 0; i < n; i++) {
        char name[24];

        if (strlen(names[i]) > 15)
            (void)snprintf(name, sizeof name, "/%zu", long_off[i]);
        else
            (void)snprintf(name, sizeof name, "%s/", names[i]);
        header(out, name, "0", "0", "0", "644", in[i].size);
        buf_put(out, in[i].data, in[i].size);
        if (in[i].size % 2 != 0)
            buf_puts(out, "\n");
    }
    return !out->failed;
}
