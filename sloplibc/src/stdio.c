/*
 * Streams: buffering, fopen/fclose/fflush, fread/fwrite and the character functions
 * (C17 7.21, POSIX). Design and limits in D-015.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "startup.h"
#include "stdio-impl.h"

static unsigned char stdin_buf[BUFSIZ];
static unsigned char stdout_buf[BUFSIZ];

/* The list starts with the three standard streams; fopen adds to the front. */
static struct slop_file std_err = {2, SLOP_F_WRITE | SLOP_F_STATIC, SLOP_IDLE,
                                   NULL, 0, 0, 0, NULL, {0}};
static struct slop_file std_out = {1, SLOP_F_WRITE | SLOP_F_LINEBUF | SLOP_F_STATIC,
                                   SLOP_IDLE, stdout_buf, BUFSIZ, 0, 0, &std_err, {0}};
static struct slop_file std_in = {0, SLOP_F_READ | SLOP_F_STATIC, SLOP_IDLE,
                                  stdin_buf, BUFSIZ, 0, 0, &std_out, {0}};

FILE *stdin = &std_in;
FILE *stdout = &std_out;
FILE *stderr = &std_err;

static struct slop_file *open_streams = &std_in;

/* Only the fork child, with the registry frozen. Do not wait for a thread
 * blocked in I/O or replay a partially updated buffer in the child. */
static void reset_busy_streams(void)
{
    for (FILE *f = open_streams; f != NULL; f = f->next) {
        if (f->lock.state != 0) {
            f->pos = f->len = 0;
            f->state = SLOP_IDLE;
            f->flags |= SLOP_F_ERR;
            f->lock.state = 0;
        }
    }
}

void slop_stream_lock(FILE *stream)
{
    /* Publish before the first lock, even for an input-only program. */
    if (__atomic_load_n(&slop_stdio_child, __ATOMIC_RELAXED) == NULL)
        __atomic_store_n(&slop_stdio_child, reset_busy_streams, __ATOMIC_RELEASE);
    slop_mutex_lock(&stream->lock);
}

static void flush_all_at_exit(void)
{
    (void)fflush(NULL);
}

static int has_newline(const unsigned char *p, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (p[i] == '\n')
            return 1;
    }
    return 0;
}

/* Writes all n bytes, retrying short writes and EINTR. Returns the bytes written;
 * fewer than n means an error, with errno set. */
static size_t write_all(int fd, const unsigned char *p, size_t n)
{
    size_t done = 0;

    while (done < n) {
        ssize_t r = write(fd, p + done, n - done);

        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (r == 0) {
            /* No progress and no error: report it instead of spinning. */
            errno = EIO;
            break;
        }
        done += (size_t)r;
    }
    return done;
}

/* Writes the pending output. Pending bytes are dropped on error. */
static int flush_output(FILE *f)
{
    size_t pending = f->pos;

    f->pos = 0;
    if (pending != 0 && write_all(f->fd, f->buf, pending) != pending) {
        f->flags |= SLOP_F_ERR;
        return EOF;
    }
    return 0;
}

/* Gives unread input back to the file by seeking to the stream's logical position.
 * Returns 0 and empties the buffer, or -1 (unseekable: the input is kept). */
static int unread_input(FILE *f)
{
    size_t unread = f->len - f->pos;

    if (unread != 0 && lseek(f->fd, -(off_t)unread, SEEK_CUR) < 0)
        return -1;
    f->pos = 0;
    f->len = 0;
    f->state = SLOP_IDLE;
    return 0;
}

static int prepare_write(FILE *f)
{
    if (!(f->flags & SLOP_F_WRITE)) {
        f->flags |= SLOP_F_ERR;
        errno = EBADF;
        return -1;
    }
    if (f->state == SLOP_READING) {
        int saved = errno;

        /* An unseekable update stream simply drops its read-ahead. */
        if (unread_input(f) != 0) {
            f->pos = 0;
            f->len = 0;
            errno = saved;
        }
    }
    f->state = SLOP_WRITING;
    return 0;
}

static int prepare_read(FILE *f)
{
    if (!(f->flags & SLOP_F_READ)) {
        f->flags |= SLOP_F_ERR;
        errno = EBADF;
        return -1;
    }
    if (f->state == SLOP_WRITING) {
        if (flush_output(f) != 0)
            return -1;
        f->len = 0;
    }
    f->state = SLOP_READING;
    return 0;
}

size_t slop_stdio_write(FILE *f, const void *data, size_t n)
{
    const unsigned char *p = data;

    if (prepare_write(f) != 0)
        return 0;
    if (n == 0)
        return 0;

    if (f->cap == 0) {
        size_t done = write_all(f->fd, p, n);

        if (done != n)
            f->flags |= SLOP_F_ERR;
        return done;
    }

    if (n > f->cap - f->pos && flush_output(f) != 0)
        return 0;
    if (n >= f->cap) {
        /* Larger than the buffer: write straight through. */
        size_t done = write_all(f->fd, p, n);

        if (done != n)
            f->flags |= SLOP_F_ERR;
        return done;
    }

    memcpy(f->buf + f->pos, p, n);
    f->pos += n;
    __atomic_store_n(&slop_exit_flush, flush_all_at_exit, __ATOMIC_RELEASE);
    if ((f->flags & SLOP_F_LINEBUF) && has_newline(p, n) && flush_output(f) != 0)
        return 0;
    return n;
}

/* Interactive convention: show a pending prompt before waiting for stdin. Called
 * before every read(2) on stdin, buffered or direct. */
static void flush_prompt(FILE *f)
{
    if (f == &std_in) {
        slop_stream_lock(&std_out);
        if (std_out.state == SLOP_WRITING && std_out.pos != 0)
            (void)flush_output(&std_out);
        slop_mutex_unlock(&std_out.lock);
    }
}

/* Reads once into the buffer. Returns the byte count, 0 at end of file, -1 on error. */
static long refill(FILE *f)
{
    ssize_t r;

    flush_prompt(f);
    do {
        r = read(f->fd, f->buf, f->cap);
    } while (r < 0 && errno == EINTR);

    f->pos = 0;
    f->len = 0;
    if (r < 0) {
        f->flags |= SLOP_F_ERR;
        return -1;
    }
    if (r == 0) {
        f->flags |= SLOP_F_EOF;
        return 0;
    }
    f->len = (size_t)r;
    return r;
}

/* Reads up to n bytes. Stops early only at end of file or on an error. */
static size_t read_bytes(FILE *f, unsigned char *p, size_t n)
{
    size_t done = 0;

    if (prepare_read(f) != 0)
        return 0;

    while (done < n) {
        size_t avail = f->len - f->pos;

        if (avail != 0) {
            size_t take = avail < n - done ? avail : n - done;

            memcpy(p + done, f->buf + f->pos, take);
            f->pos += take;
            done += take;
            continue;
        }
        /* The end-of-file indicator is sticky until clearerr (C17 7.21.7.1). */
        if (f->flags & (SLOP_F_EOF | SLOP_F_ERR))
            break;
        if (n - done >= f->cap) {
            /* Large request with an empty buffer: read straight into the caller's
             * memory. */
            ssize_t r;

            flush_prompt(f);
            r = read(f->fd, p + done, n - done);

            if (r < 0) {
                if (errno == EINTR)
                    continue;
                f->flags |= SLOP_F_ERR;
                break;
            }
            if (r == 0) {
                f->flags |= SLOP_F_EOF;
                break;
            }
            done += (size_t)r;
            continue;
        }
        if (refill(f) <= 0)
            break;
    }
    return done;
}

/* Parses an fopen mode string into open(2) flags; -1 if it is not valid. */
static int parse_mode(const char *mode, int *oflags)
{
    int plus = 0;
    int binary = 0;
    int excl = 0;
    int flags;
    const char *m;

    switch (mode[0]) {
    case 'r':
        flags = O_RDONLY;
        break;
    case 'w':
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        break;
    case 'a':
        flags = O_WRONLY | O_CREAT | O_APPEND;
        break;
    default:
        return -1;
    }

    for (m = mode + 1; *m != '\0'; m++) {
        if (*m == '+' && !plus)
            plus = 1;
        else if (*m == 'b' && !binary)
            binary = 1;
        else if (*m == 'x' && !excl && mode[0] == 'w')
            excl = 1;
        else
            return -1;
    }

    if (plus)
        flags = (flags & ~O_ACCMODE) | O_RDWR;
    if (excl)
        flags |= O_EXCL;
    *oflags = flags | O_CLOEXEC;
    return 0;
}

FILE *fopen(const char *path, const char *mode)
{
    struct slop_file *f;
    int oflags;
    int fd;

    if (parse_mode(mode, &oflags) != 0) {
        errno = EINVAL;
        return NULL;
    }

    /* Allocate before opening so a failed allocation leaves nothing to undo. The
     * buffer lives right after the structure. */
    f = malloc(sizeof(struct slop_file) + BUFSIZ);
    if (f == NULL)
        return NULL;

    fd = open(path, oflags, 0666);
    if (fd < 0) {
        free(f);
        return NULL;
    }

    f->fd = fd;
    f->flags = 0;
    if ((oflags & O_ACCMODE) != O_WRONLY)
        f->flags |= SLOP_F_READ;
    if ((oflags & O_ACCMODE) != O_RDONLY)
        f->flags |= SLOP_F_WRITE;
    f->state = SLOP_IDLE;
    f->buf = (unsigned char *)(f + 1);
    f->cap = BUFSIZ;
    f->pos = 0;
    f->len = 0;
    f->lock.state = 0;
    slop_mutex_lock(&slop_streams_mutex);
    f->next = open_streams;
    open_streams = f;
    __atomic_store_n(&slop_exit_flush, flush_all_at_exit, __ATOMIC_RELEASE);
    slop_mutex_unlock(&slop_streams_mutex);
    return f;
}

/* Each live stream owns one immutable descriptor until fclose. */
int fileno(FILE *stream)
{
    return stream->fd;
}

static int flush_locked(FILE *stream)
{
    if (stream->state == SLOP_WRITING)
        return flush_output(stream);
    if (stream->state == SLOP_READING) {
        int saved = errno;

        /* POSIX: a seekable input stream gives its unread bytes back to the file;
         * an unseekable one keeps them. Neither is an error. */
        (void)unread_input(stream);
        errno = saved;
    }
    return 0;
}

int fflush(FILE *stream)
{
    int ret = 0;
    if (stream != NULL) {
        slop_stream_lock(stream);
        ret = flush_locked(stream);
        slop_mutex_unlock(&stream->lock);
        return ret;
    }

    /* The registry keeps each object alive. Recheck under the stream lock
     * because an update stream may have switched directions. */
    slop_mutex_lock(&slop_streams_mutex);
    for (FILE *f = open_streams; f != NULL; f = f->next) {
        while (f->state == SLOP_WRITING) {
            if (slop_mutex_trylock(&f->lock)) {
                if (f->state == SLOP_WRITING && flush_output(f) != 0)
                    ret = EOF;
                slop_mutex_unlock(&f->lock);
                break;
            }
            /* An update stream may enter read() without unlocking. */
            const struct timespec delay = {0, 1000000};
            int saved = errno;
            if (nanosleep(&delay, NULL) != 0 && errno != EINTR) {
                ret = EOF;
                break;
            }
            errno = saved;
        }
    }
    slop_mutex_unlock(&slop_streams_mutex);
    return ret;
}

int fclose(FILE *stream)
{
    struct slop_file **link;
    /* The caller ends direct use before close. Flush before taking the
     * registry lock, then exclude any flush-all still walking the list. */
    int ret = fflush(stream);

    slop_mutex_lock(&slop_streams_mutex);
    slop_stream_lock(stream);
    if (close(stream->fd) != 0)
        ret = EOF;

    for (link = &open_streams; *link != NULL; link = &(*link)->next) {
        if (*link == stream) {
            *link = stream->next;
            break;
        }
    }

    int permanent = stream->flags & SLOP_F_STATIC;
    if (permanent) {
        /* Any later use of a closed standard stream fails with EBADF. */
        stream->flags = SLOP_F_STATIC | SLOP_F_ERR;
        stream->state = SLOP_IDLE;
        stream->pos = 0;
        stream->len = 0;
        stream->next = NULL;
    }
    slop_mutex_unlock(&stream->lock);
    slop_mutex_unlock(&slop_streams_mutex);
    if (!permanent)
        free(stream);
    return ret;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    size_t count = 0;
    if (size == 0 || nmemb == 0)
        return 0;
    slop_stream_lock(stream);
    if (nmemb > (size_t)-1 / size) {
        stream->flags |= SLOP_F_ERR;
        errno = EINVAL;
    } else {
        count = read_bytes(stream, ptr, size * nmemb) / size;
    }
    slop_mutex_unlock(&stream->lock);
    return count;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    size_t count = 0;
    if (size == 0 || nmemb == 0)
        return 0;
    slop_stream_lock(stream);
    if (nmemb > (size_t)-1 / size) {
        stream->flags |= SLOP_F_ERR;
        errno = EINVAL;
    } else {
        count = slop_stdio_write(stream, ptr, size * nmemb) / size;
    }
    slop_mutex_unlock(&stream->lock);
    return count;
}

int fgetc(FILE *stream)
{
    unsigned char c;

    return fread(&c, 1, 1, stream) == 1 ? c : EOF;
}

int getc(FILE *stream)
{
    return fgetc(stream);
}

int getchar(void)
{
    return fgetc(stdin);
}

int fputc(int c, FILE *stream)
{
    unsigned char byte = (unsigned char)c;

    if (fwrite(&byte, 1, 1, stream) != 1)
        return EOF;
    return byte;
}

int putc(int c, FILE *stream)
{
    return fputc(c, stream);
}

int putchar(int c)
{
    return fputc(c, stdout);
}

int fputs(const char *s, FILE *stream)
{
    size_t n = strlen(s);

    slop_stream_lock(stream);
    size_t written = slop_stdio_write(stream, s, n);
    slop_mutex_unlock(&stream->lock);
    return written == n ? 0 : EOF;
}

int puts(const char *s)
{
    size_t n = strlen(s);
    slop_stream_lock(stdout);
    int ok = slop_stdio_write(stdout, s, n) == n && slop_stdio_write(stdout, "\n", 1) == 1;
    slop_mutex_unlock(&stdout->lock);
    return ok ? 0 : EOF;
}

int feof(FILE *stream)
{
    slop_stream_lock(stream);
    int set = (stream->flags & SLOP_F_EOF) != 0;
    slop_mutex_unlock(&stream->lock);
    return set;
}

int ferror(FILE *stream)
{
    slop_stream_lock(stream);
    int set = (stream->flags & SLOP_F_ERR) != 0;
    slop_mutex_unlock(&stream->lock);
    return set;
}

void clearerr(FILE *stream)
{
    slop_stream_lock(stream);
    stream->flags &= ~(SLOP_F_EOF | SLOP_F_ERR);
    slop_mutex_unlock(&stream->lock);
}
