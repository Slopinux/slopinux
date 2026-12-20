/*
 * Diagnostics, allocation, buffers and file input/output shared by slopld and sloparc
 * (tool.h).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tool.h"

void tool_init(struct tool *t, const char *name, FILE *diag, size_t arena_limit)
{
    t->name = name;
    t->diag = diag;
    cc_arena_init(&t->arena, arena_limit);
    t->errors = 0;
    t->fatal = 0;
}

void tool_release(struct tool *t)
{
    cc_arena_release(&t->arena);
}

void tool_put_escaped(FILE *f, const char *s)
{
    const unsigned char *p;

    for (p = (const unsigned char *)s; *p != 0; p++) {
        if (*p < 0x20 || *p == 0x7f)
            (void)fprintf(f, "\\x%02x", (unsigned)*p);
        else
            (void)putc(*p, f);
    }
}

void tool_verror(struct tool *t, const char *fmt, va_list ap)
{
    char msg[1024];
    int len;

    t->errors++;
    if (t->fatal)
        return;
    len = vsnprintf(msg, sizeof msg, fmt, ap);
    if (t->diag != NULL) {
        (void)fprintf(t->diag, "%s: error: ", t->name);
        tool_put_escaped(t->diag, msg);
        /* A longer message (a long file name) is cut, and says so. */
        if (len >= (int)sizeof msg)
            (void)fprintf(t->diag, "... [cut at %u of %d bytes]", (unsigned)sizeof msg - 1u,
                          len);
        (void)putc('\n', t->diag);
    }
    if (t->errors >= TOOL_MAX_ERRORS) {
        if (t->diag != NULL)
            (void)fprintf(t->diag, "%s: error: too many errors (%u), stopping\n", t->name,
                          TOOL_MAX_ERRORS);
        t->fatal = 1;
    }
}

void tool_error(struct tool *t, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    tool_verror(t, fmt, ap);
    va_end(ap);
}

void *tool_alloc(struct tool *t, size_t size)
{
    void *p = cc_arena_alloc(&t->arena, size);

    if (p == NULL && !t->fatal) {
        tool_error(t, "memory limit of %zu bytes exceeded", t->arena.limit);
        t->fatal = 1;
    }
    return p;
}

void *tool_zalloc(struct tool *t, size_t size)
{
    void *p = tool_alloc(t, size);

    if (p != NULL)
        memset(p, 0, size == 0 ? 1 : size);
    return p;
}

void *tool_array(struct tool *t, size_t n, size_t size)
{
    if (size != 0 && n > (size_t)-1 / size) {
        if (!t->fatal) {
            tool_error(t, "memory limit of %zu bytes exceeded", t->arena.limit);
            t->fatal = 1;
        }
        return NULL;
    }
    return tool_zalloc(t, n * size);
}

char *tool_strdup(struct tool *t, const char *s)
{
    size_t n = strlen(s);
    char *p = n == (size_t)-1 ? NULL : tool_alloc(t, n + 1);

    if (p != NULL)
        memcpy(p, s, n + 1);
    return p;
}

int size_add(size_t a, size_t b, size_t *out)
{
    if (a > (size_t)-1 - b)
        return 0;
    *out = a + b;
    return 1;
}

int u64_add(uint64_t a, uint64_t b, uint64_t *out)
{
    if (a > UINT64_MAX - b)
        return 0;
    *out = a + b;
    return 1;
}

int is_pow2(uint64_t v)
{
    return v != 0 && (v & (v - 1)) == 0;
}

int u64_align(uint64_t v, uint64_t align, uint64_t *out)
{
    uint64_t r;

    if (align <= 1) {
        *out = v;
        return 1;
    }
    if (!u64_add(v, align - 1, &r))
        return 0;
    *out = r & ~(align - 1);
    return 1;
}

int tool_read_file(struct tool *t, const char *path, size_t max,
                   unsigned char **data, size_t *size)
{
    struct stat st;
    unsigned char *p;
    size_t want, got = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);

    if (fd < 0) {
        tool_error(t, "cannot read %s: %s", path, strerror(errno));
        return 0;
    }
    if (fstat(fd, &st) != 0) {
        tool_error(t, "cannot read %s: %s", path, strerror(errno));
        (void)close(fd);
        return 0;
    }
    if (!S_ISREG(st.st_mode)) {
        tool_error(t, "cannot read %s: not a regular file", path);
        (void)close(fd);
        return 0;
    }
    if (st.st_size < 0 || (unsigned long long)st.st_size > max) {
        tool_error(t, "cannot read %s: larger than %zu bytes", path, max);
        (void)close(fd);
        return 0;
    }
    want = (size_t)st.st_size;
    p = tool_alloc(t, want + 1);
    if (p == NULL) {
        (void)close(fd);
        return 0;
    }
    /* One byte more than fstat said, so that a file that grew is noticed. */
    for (;;) {
        ssize_t n = read(fd, p + got, want + 1 - got);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            tool_error(t, "cannot read %s: %s", path, strerror(errno));
            (void)close(fd);
            return 0;
        }
        if (n == 0)
            break;
        got += (size_t)n;
        if (got > want) {
            tool_error(t, "cannot read %s: it changed while it was read", path);
            (void)close(fd);
            return 0;
        }
    }
    if (close(fd) != 0) {
        tool_error(t, "cannot read %s: %s", path, strerror(errno));
        return 0;
    }
    if (got != want) {
        tool_error(t, "cannot read %s: it changed while it was read", path);
        return 0;
    }
    *data = p;
    *size = got;
    return 1;
}

int tool_target_of(struct tool *t, const char *path, struct tool_target *x)
{
    struct stat st;
    const char *slash = strrchr(path, '/');
    char *dir;
    size_t n;

    memset(x, 0, sizeof *x);
    if (stat(path, &st) == 0) {
        x->has_file = 1;
        x->dev = (unsigned long long)st.st_dev;
        x->ino = (unsigned long long)st.st_ino;
    }
    x->base = slash != NULL ? slash + 1 : path;
    if (x->base[0] == '\0')
        return 1;
    n = slash == NULL ? 0 : slash == path ? 1 : (size_t)(slash - path);
    dir = tool_alloc(t, n + 2);
    if (dir == NULL)
        return 0;
    if (n == 0) {
        dir[0] = '.';
        dir[1] = '\0';
    } else {
        memcpy(dir, path, n);
        dir[n] = '\0';
    }
    if (stat(dir, &st) == 0) {
        x->has_entry = 1;
        x->dir_dev = (unsigned long long)st.st_dev;
        x->dir_ino = (unsigned long long)st.st_ino;
    }
    return 1;
}

int tool_same_target(const struct tool_target *a, const struct tool_target *b)
{
    if (a->has_file && b->has_file && a->dev == b->dev && a->ino == b->ino)
        return 1;
    return a->has_entry && b->has_entry && a->dir_dev == b->dir_dev &&
           a->dir_ino == b->dir_ino && strcmp(a->base, b->base) == 0;
}

/* After a failed write: the partly written file is removed, or a diagnostic says it
   is left. */
static void remove_partial(struct tool *t, const char *path)
{
    if (unlink(path) != 0)
        tool_error(t, "cannot remove the partly written %s: %s", path, strerror(errno));
}

int tool_write_file(struct tool *t, const char *path, const void *data, size_t size,
                    unsigned mode, int replace)
{
    const unsigned char *p = data;
    size_t done = 0;
    int fd;

    if (replace && unlink(path) != 0 && errno != ENOENT) {
        tool_error(t, "cannot write %s: %s", path, strerror(errno));
        return 0;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOCTTY, (mode_t)mode);
    if (fd < 0) {
        if (errno == EEXIST && !replace)
            tool_error(t, "%s already exists", path);
        else
            tool_error(t, "cannot write %s: %s", path, strerror(errno));
        return 0;
    }
    while (done < size) {
        ssize_t n = write(fd, p + done, size - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            tool_error(t, "cannot write %s: %s", path, strerror(errno));
            (void)close(fd);
            remove_partial(t, path);
            return 0;
        }
        if (n == 0) {
            tool_error(t, "cannot write %s: no progress", path);
            (void)close(fd);
            remove_partial(t, path);
            return 0;
        }
        done += (size_t)n;
    }
    if (close(fd) != 0) {
        tool_error(t, "cannot write %s: %s", path, strerror(errno));
        remove_partial(t, path);
        return 0;
    }
    return 1;
}

void buf_init(struct buf *b, struct tool *t)
{
    b->t = t;
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->failed = 0;
}

static int buf_reserve(struct buf *b, size_t n)
{
    size_t need, cap;
    unsigned char *p;

    if (b->failed)
        return 0;
    if (!size_add(b->len, n, &need)) {
        b->failed = 1;
        (void)tool_alloc(b->t, (size_t)-1); /* reports the memory limit */
        return 0;
    }
    if (need <= b->cap)
        return 1;
    cap = b->cap < 256 ? 256 : b->cap;
    while (cap < need) {
        if (cap > (size_t)-1 / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    p = tool_alloc(b->t, cap);
    if (p == NULL) {
        b->failed = 1;
        return 0;
    }
    if (b->len != 0)
        memcpy(p, b->data, b->len);
    b->data = p;
    b->cap = cap;
    return 1;
}

void buf_put(struct buf *b, const void *p, size_t n)
{
    if (n == 0 || !buf_reserve(b, n))
        return;
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

void buf_puts(struct buf *b, const char *s)
{
    buf_put(b, s, strlen(s));
}

void buf_printf(struct buf *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    /* Callers print names with buf_puts; a format never gets near the buffer size. */
    buf_put(b, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}

void buf_pad(struct buf *b, size_t align)
{
    static const unsigned char zero[16];

    while (align > 1 && b->len % align != 0 && !b->failed) {
        size_t n = align - b->len % align;

        buf_put(b, zero, n < sizeof zero ? n : sizeof zero);
    }
}
