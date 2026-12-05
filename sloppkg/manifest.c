/*
 * The canonical-form manifest parser (docs/SLOPPKG.md §2). Input is hostile: every
 * length, count, character and ordering rule is checked, and any deviation from the
 * canonical form is refused with the line number.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "sloppkg.h"

static int path_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '.' || c == '_' || c == '+' || c == '@' || c == '-';
}

const char *sp_path_problem(const char *path, size_t len)
{
    static const char reserved[] = "var/lib/slop/pkg";
    size_t reserved_len = sizeof reserved - 1;
    size_t start = 0;
    size_t i;

    if (len == 0)
        return "empty path";
    if (len > SP_PATH_MAX)
        return "path longer than 1024 bytes";
    if (path[0] == '/')
        return "absolute path";
    for (i = 0; i <= len; i++) {
        if (i == len || path[i] == '/') {
            size_t clen = i - start;
            const char *c = path + start;
            size_t k;

            if (clen == 0)
                return "empty path component";
            if (clen > SP_COMPONENT_MAX)
                return "path component longer than 255 bytes";
            if (clen == 1 && c[0] == '.')
                return "'.' path component";
            if (clen == 2 && c[0] == '.' && c[1] == '.')
                return "'..' path component";
            for (k = 0; k + 6 <= clen; k++)
                if (memcmp(c + k, ".slpkg", 6) == 0)
                    return "path component containing '.slpkg'";
            start = i + 1;
        } else if (!path_char(path[i])) {
            return "disallowed byte in path";
        }
    }
    if (len >= reserved_len && memcmp(path, reserved, reserved_len) == 0 &&
        (len == reserved_len || path[reserved_len] == '/'))
        return "path inside the package database";
    return NULL;
}

void sp_manifest_free(struct sp_manifest *m)
{
    free(m->raw);
    free(m->text);
    free(m->depends);
    free(m->conflicts);
    free(m->entries);
    memset(m, 0, sizeof *m);
}

/* Return the value of a `key = value` line, or NULL if the line has another key. */
static const char *header_value(const char *line, const char *key)
{
    size_t klen = strlen(key);

    if (strncmp(line, key, klen) != 0 || strncmp(line + klen, " = ", 3) != 0)
        return NULL;
    return line + klen + 3;
}

/* Split the next space-separated field off *p. */
static const char *field(char **p, size_t *len)
{
    char *start = *p;
    char *space = strchr(start, ' ');

    if (space == NULL) {
        *len = strlen(start);
        *p = start + *len;
    } else {
        *len = (size_t)(space - start);
        *space = '\0';
        *p = space + 1;
    }
    return start;
}

static int parse_mode(const char *text, size_t len, unsigned int *mode)
{
    unsigned int value = 0;
    size_t i;

    if (len != 4 || text[0] != '0')
        return -1;
    for (i = 1; i < 4; i++) {
        if (text[i] < '0' || text[i] > '7')
            return -1;
        value = value * 8U + (unsigned int)(text[i] - '0');
    }
    *mode = value;
    return 0;
}

static int compare_path(const char *a, const char *b)
{
    return strcmp(a, b);
}

long sp_manifest_find(const struct sp_manifest *m, const char *path, size_t len)
{
    size_t lo = 0, hi = m->nentries;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const char *p = m->entries[mid].path;
        int c = strncmp(p, path, len);

        if (c == 0)
            c = p[len] == '\0' ? 0 : 1;
        if (c == 0)
            return (long)mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return -1;
}

/* Parse one entry line in place. Returns NULL or the reason it is refused. */
static const char *parse_entry(char *line, struct sp_entry *e)
{
    char *p = line;
    size_t len;
    const char *type = field(&p, &len);
    const char *f;
    const char *why;

    if (len == 3 && memcmp(type, "dir", 3) == 0)
        e->type = SP_ENTRY_DIR;
    else if (len == 4 && memcmp(type, "file", 4) == 0)
        e->type = SP_ENTRY_FILE;
    else if (len == 6 && memcmp(type, "config", 6) == 0)
        e->type = SP_ENTRY_CONFIG;
    else
        return "unknown line";
    if (*p == '\0')
        return "missing mode";
    f = field(&p, &len);
    if (parse_mode(f, len, &e->mode) != 0)
        return "bad mode (four octal digits, at most 0777)";
    if (*p == '\0')
        return "missing uid";
    f = field(&p, &len);
    if (sp_parse_decimal(f, len, SP_ID_MAX, &e->uid) != 0)
        return "bad uid";
    if (*p == '\0')
        return "missing gid";
    f = field(&p, &len);
    if (sp_parse_decimal(f, len, SP_ID_MAX, &e->gid) != 0)
        return "bad gid";
    e->size = 0;
    memset(e->sha256, 0, sizeof e->sha256);
    if (e->type != SP_ENTRY_DIR) {
        if (*p == '\0')
            return "missing size";
        f = field(&p, &len);
        if (sp_parse_decimal(f, len, SP_FILE_SIZE_MAX, &e->size) != 0)
            return "bad size (decimal, at most 256 MiB)";
        if (*p == '\0')
            return "missing sha256";
        f = field(&p, &len);
        if (len != 64 || sp_unhex(e->sha256, f, 32) != 0)
            return "bad sha256 (64 lowercase hex digits)";
    }
    if (*p == '\0')
        return "missing path";
    if (strchr(p, ' ') != NULL)
        return "extra field after the path";
    f = field(&p, &len);
    why = sp_path_problem(f, len);
    if (why != NULL)
        return why;
    e->path = f;
    return NULL;
}

static int parse_relations(char **lines, size_t nlines, size_t *at, const char *key,
                           struct sp_relation **out, size_t *count, char *err)
{
    size_t first = *at;
    size_t n = 0;
    size_t i;

    while (first + n < nlines && header_value(lines[first + n], key) != NULL)
        n++;
    if (n > SP_RELATIONS_MAX) {
        sp_err(err, "manifest line %lu: more than %d %s lines",
               (unsigned long)(first + SP_RELATIONS_MAX + 1), SP_RELATIONS_MAX, key);
        return -1;
    }
    *count = n;
    *out = NULL;
    if (n == 0)
        return 0;
    *out = calloc(n, sizeof **out);
    if (*out == NULL) {
        sp_err(err, "out of memory");
        return -1;
    }
    for (i = 0; i < n; i++) {
        const char *value = header_value(lines[first + i], key);

        if (sp_relation_parse(value, &(*out)[i]) != 0) {
            sp_err(err, "manifest line %lu: bad %s relation", (unsigned long)(first + i + 1),
                   key);
            return -1;
        }
        if (i > 0 && strcmp((*out)[i - 1].text, value) >= 0) {
            sp_err(err, "manifest line %lu: %s lines are not sorted or repeat",
                   (unsigned long)(first + i + 1), key);
            return -1;
        }
    }
    *at = first + n;
    return 0;
}

int sp_manifest_parse(const char *data, size_t len, struct sp_manifest *m, char *err)
{
    char **lines = NULL;
    size_t nlines = 0, at, i;
    const char *value;
    int rc = -1;

    memset(m, 0, sizeof *m);
    if (len == 0 || len > SP_MANIFEST_MAX) {
        sp_err(err, "manifest length %lu is outside 1..1048576", (unsigned long)len);
        return -1;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];

        if (c == '\n') {
            if (i == 0 || data[i - 1] == '\n') {
                sp_err(err, "manifest line %lu: empty line", (unsigned long)(nlines + 1));
                return -1;
            }
            nlines++;
        } else if (c < 0x20 || c > 0x7e) {
            sp_err(err, "manifest line %lu: byte 0x%02x is not printable ASCII",
                   (unsigned long)(nlines + 1), c);
            return -1;
        }
    }
    if (data[len - 1] != '\n') {
        sp_err(err, "manifest line %lu: no final newline", (unsigned long)(nlines + 1));
        return -1;
    }

    m->raw = malloc(len + 1);
    m->text = malloc(len + 1);
    lines = calloc(nlines, sizeof *lines);
    if (m->raw == NULL || m->text == NULL || lines == NULL) {
        sp_err(err, "out of memory");
        goto out;
    }
    memcpy(m->raw, data, len);
    m->raw[len] = '\0';
    memcpy(m->text, data, len);
    m->text[len] = '\0';
    m->text_len = len;
    {
        char *p = m->text;

        for (i = 0; i < nlines; i++) {
            char *nl = strchr(p, '\n');

            if (nl == NULL) { /* cannot happen: the newlines were counted above */
                sp_err(err, "manifest: internal line count error");
                goto out;
            }
            *nl = '\0';
            lines[i] = p;
            p = nl + 1;
        }
    }

    at = 0;
#define NEED(key, target, check, what)                                                 \
    do {                                                                               \
        if (at >= nlines || (value = header_value(lines[at], key)) == NULL) {         \
            sp_err(err, "manifest line %lu: expected '%s = '", (unsigned long)(at + 1), \
                   key);                                                               \
            goto out;                                                                  \
        }                                                                              \
        if (!(check)) {                                                                \
            sp_err(err, "manifest line %lu: %s", (unsigned long)(at + 1), what);       \
            goto out;                                                                  \
        }                                                                              \
        target = value;                                                                \
        at++;                                                                          \
    } while (0)

    {
        const char *format;

        NEED("format", format, strcmp(value, "1") == 0, "unsupported format");
        (void)format;
    }
    NEED("name", m->name, sp_name_valid(value, strlen(value)), "bad package name");
    NEED("version", m->version, sp_version_valid(value, strlen(value)), "bad version");
    NEED("arch", m->arch, strcmp(value, "x86_64") == 0 || strcmp(value, "noarch") == 0,
         "arch must be x86_64 or noarch");
    NEED("summary", m->summary,
         strlen(value) >= 1 && strlen(value) <= SP_SUMMARY_MAX && value[0] != ' ' &&
             value[strlen(value) - 1] != ' ',
         "summary must be 1-200 bytes without leading or trailing space");
#undef NEED

    if (parse_relations(lines, nlines, &at, "depends", &m->depends, &m->ndepends, err) != 0)
        goto out;
    if (parse_relations(lines, nlines, &at, "conflicts", &m->conflicts, &m->nconflicts,
                        err) != 0)
        goto out;

    if (nlines - at > SP_ENTRIES_MAX) {
        sp_err(err, "manifest: more than %lu entries", SP_ENTRIES_MAX);
        goto out;
    }
    m->nentries = 0;
    if (nlines > at) {
        m->entries = calloc(nlines - at, sizeof *m->entries);
        if (m->entries == NULL) {
            sp_err(err, "out of memory");
            goto out;
        }
    }
    for (i = at; i < nlines; i++) {
        struct sp_entry *e = &m->entries[m->nentries];
        const char *why = parse_entry(lines[i], e);
        const char *slash;

        if (why != NULL) {
            sp_err(err, "manifest line %lu: %s", (unsigned long)(i + 1), why);
            goto out;
        }
        if (m->nentries > 0 && compare_path(m->entries[m->nentries - 1].path, e->path) >= 0) {
            sp_err(err, "manifest line %lu: paths are not sorted or repeat",
                   (unsigned long)(i + 1));
            goto out;
        }
        slash = strrchr(e->path, '/');
        if (slash != NULL) {
            long parent = sp_manifest_find(m, e->path, (size_t)(slash - e->path));

            if (parent < 0 || m->entries[parent].type != SP_ENTRY_DIR) {
                sp_err(err, "manifest line %lu: parent directory is not a dir entry",
                       (unsigned long)(i + 1));
                goto out;
            }
        }
        if (e->size > SP_PAYLOAD_MAX - m->payload_size) {
            sp_err(err, "manifest line %lu: payload larger than 1 GiB",
                   (unsigned long)(i + 1));
            goto out;
        }
        m->payload_size += e->size;
        m->nentries++;
    }
    rc = 0;
out:
    free(lines);
    if (rc != 0)
        sp_manifest_free(m);
    return rc;
}
