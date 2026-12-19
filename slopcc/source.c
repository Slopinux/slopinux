/*
 * Translation phases 1 and 2 (C17 5.1.1.2): reading a source file, replacing
 * trigraph sequences (5.2.1.1) and deleting each backslash immediately followed by a
 * new-line. The result is kept as one buffer per file; the offsets of the deleted
 * new-lines are recorded so that tokens still get their physical line numbers.
 *
 * Bytes slopcc refuses here: NUL anywhere, and a carriage return that does not start
 * a CR LF pair (CR LF is read as a new-line). A non-empty file that does not end in
 * a new-line gets one. A file ending in a backslash-new-line is an error (C17
 * 5.1.1.2p1 item 2 makes it undefined), and so is a file ending in a backslash
 * without a new-line: the added new-line would make the same splice. (GCC accepts the
 * latter and keeps the backslash as a token; slopcc stays strict, D-095.)
 */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pp.h"

static char trigraph(char c)
{
    switch (c) {
    case '=': return '#';
    case '(': return '[';
    case '/': return '\\';
    case ')': return ']';
    case '\'': return '^';
    case '<': return '{';
    case '!': return '|';
    case '>': return '}';
    case '-': return '~';
    default: return '\0';
    }
}

/* 1 if `c` ends a trigraph sequence after "??" (C17 5.2.1.1). */
int pp_trigraph_char(char c)
{
    return trigraph(c) != '\0';
}

static int add_splice(struct pp *pp, struct srcfile *src, size_t *cap, size_t off)
{
    if (src->nsplices == *cap || src->splices == NULL) {
        size_t ncap = *cap < 16 ? 16 : *cap * 2;
        size_t *n;

        if (ncap > (size_t)-1 / sizeof *n) {
            pp_fatal_at(pp, src->path, 0, "too many line splices");
            return -1;
        }
        n = pp_alloc(pp, ncap * sizeof *n);
        if (n == NULL)
            return -1;
        if (src->nsplices != 0)
            memcpy(n, src->splices, src->nsplices * sizeof *n);
        src->splices = n;
        *cap = ncap;
    }
    src->splices[src->nsplices++] = off;
    return 0;
}

/*
 * `data` holds `len` bytes in a buffer of `cap` >= len + 2 bytes; it is transformed
 * in place (the output never overtakes the input) and owned by the result.
 */
struct srcfile *src_from_bytes(struct pp *pp, const char *path, const char *dir,
                               char *data, size_t len, size_t cap)
{
    struct srcfile *src;
    size_t i = 0, o = 0, splice_cap = 0;
    unsigned line = 1;

    if (cap < 2 || len > cap - 2) {
        pp_fatal_at(pp, path, 0, "internal error: source buffer too small");
        return NULL;
    }
    src = pp_alloc(pp, sizeof *src);
    if (src == NULL)
        return NULL;
    memset(src, 0, sizeof *src);
    src->path = path;
    src->dir = dir;

    while (i < len) {
        char c = data[i];

        if (c == '\0') {
            pp_fatal_at(pp, path, line, "null character in source file");
            return NULL;
        }
        if (c == '\r') {
            if (i + 1 < len && data[i + 1] == '\n') {
                i++;
                continue;
            }
            pp_fatal_at(pp, path, line, "carriage return not followed by a new-line");
            return NULL;
        }
        if (c == '?' && i + 2 < len && data[i + 1] == '?' && trigraph(data[i + 2]) != '\0') {
            c = trigraph(data[i + 2]);
            i += 3;
        } else {
            i++;
        }
        if (c == '\\') {
            size_t j = i;

            if (j + 1 < len && data[j] == '\r' && data[j + 1] == '\n')
                j++;
            if (j < len && data[j] == '\n') {
                if (add_splice(pp, src, &splice_cap, o) < 0)
                    return NULL;
                line++;
                i = j + 1;
                continue;
            }
        }
        if (c == '\n')
            line++;
        data[o++] = c;
    }
    if (src->nsplices != 0 && src->splices[src->nsplices - 1] == o) {
        pp_fatal_at(pp, path, line - 1, "backslash-newline at end of file");
        return NULL;
    }
    if (o != 0 && data[o - 1] == '\\') {
        pp_fatal_at(pp, path, line, "backslash at end of file");
        return NULL;
    }
    if (o != 0 && data[o - 1] != '\n')
        data[o++] = '\n';
    data[o] = '\0';
    src->text = data;
    src->len = o;
    return src;
}

_Static_assert(PP_MAX_FILE_SIZE == 16777216, "update the SRC_TOO_LARGE text");

/* Text for the SRC_* failures of src_load(), or NULL for an errno value. */
const char *src_error_text(int err)
{
    switch (err) {
    case SRC_NOT_REGULAR: return "not a regular file";
    case SRC_TOO_LARGE: return "larger than the limit of 16777216 bytes";
    case SRC_CHANGED: return "changed while it was read";
    default: return NULL;
    }
}

const char *src_dirname(struct pp *pp, const char *path)
{
    const char *slash = strrchr(path, '/');

    if (slash == NULL)
        return "";
    if (slash == path)
        return "/";
    return pp_strndup(pp, path, (size_t)(slash - path));
}

/*
 * Opens and reads `path`. On failure returns NULL with *err set to an errno value
 * (ENOENT and ENOTDIR mean "not there", so include search goes on), to one of the
 * SRC_* codes of pp.h for the caller to report, or to SRC_DIAGNOSED when a
 * diagnostic was already given (bad bytes, memory). A file read before is returned
 * from the cache.
 */
struct srcfile *src_load(struct pp *pp, const char *path, int *err)
{
    struct srcfile *src;
    struct stat st;
    char *data, *name;
    size_t size, got = 0;
    int fd;

    for (src = pp->cache; src != NULL; src = src->cache_next) {
        if (strcmp(src->path, path) == 0)
            return src;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        *err = errno;
        return NULL;
    }
    if (fstat(fd, &st) != 0) {
        *err = errno;
        (void)close(fd);
        return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
        (void)close(fd);
        *err = SRC_NOT_REGULAR;
        return NULL;
    }
    if (st.st_size < 0 || (unsigned long)st.st_size > PP_MAX_FILE_SIZE) {
        (void)close(fd);
        *err = SRC_TOO_LARGE;
        return NULL;
    }
    size = (size_t)st.st_size;
    data = pp_alloc(pp, size + 2);
    name = pp_strndup(pp, path, strlen(path));
    if (data == NULL || name == NULL) {
        (void)close(fd);
        *err = SRC_DIAGNOSED;
        return NULL;
    }
    /* Read one byte more than fstat promised, so that a file that grew is noticed. */
    for (;;) {
        ssize_t n = read(fd, data + got, size + 1 - got);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            *err = errno;
            (void)close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        got += (size_t)n;
        if (got > size) {
            (void)close(fd);
            *err = SRC_CHANGED;
            return NULL;
        }
    }
    if (close(fd) != 0) {
        *err = errno;
        return NULL;
    }
    src = src_from_bytes(pp, name, src_dirname(pp, name), data, got, size + 2);
    if (src == NULL || src->dir == NULL) {
        *err = SRC_DIAGNOSED;
        return NULL;
    }
    src->cache_next = pp->cache;
    pp->cache = src;
    return src;
}

/* 1 if a main file called `path` is assembly source: its name ends in exactly ".S"
 * (D-214). The result belongs in pp->assembly and holds for the whole translation unit,
 * whatever the names of the files it includes. */
int pp_is_assembly(const char *path)
{
    size_t len = strlen(path);

    return len >= 2 && path[len - 2] == '.' && path[len - 1] == 'S';
}

void lexer_start(struct lexer *lx, struct srcfile *src, unsigned cond_base)
{
    memset(lx, 0, sizeof *lx);
    lx->src = src;
    lx->phys_line = 1;
    lx->name = src->path;
    lx->bol = 1;
    lx->cond_base = cond_base;
    lx->guard_state = GUARD_START;
}

/* Physical line of text offset `off`; offsets must not decrease between calls. */
unsigned lexer_line(struct lexer *lx, size_t off)
{
    const char *text = lx->src->text;

    if (off > lx->src->len)
        off = lx->src->len;
    while (lx->line_pos < off) {
        if (text[lx->line_pos] == '\n')
            lx->phys_line++;
        lx->line_pos++;
    }
    while (lx->splice_idx < lx->src->nsplices && lx->src->splices[lx->splice_idx] <= off) {
        lx->phys_line++;
        lx->splice_idx++;
    }
    return lx->phys_line;
}
