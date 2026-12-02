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
#include <unistd.h>

#include "startup.h"
#include "stdio-impl.h"

static unsigned char stdin_buf[BUFSIZ];
static unsigned char stdout_buf[BUFSIZ];

/* The list starts with the three standard streams; fopen adds to the front. */
static struct slop_file std_err = {2, SLOP_F_WRITE | SLOP_F_STATIC, SLOP_IDLE,
                                   NULL, 0, 0, 0, NULL};
static struct slop_file std_out = {1, SLOP_F_WRITE | SLOP_F_LINEBUF | SLOP_F_STATIC,
                                   SLOP_IDLE, stdout_buf, BUFSIZ, 0, 0, &std_err};
static struct slop_file std_in = {0, SLOP_F_READ | SLOP_F_STATIC, SLOP_IDLE,
                                  stdin_buf, BUFSIZ, 0, 0, &std_out};

FILE *stdin = &std_in;
FILE *stdout = &std_out;
FILE *stderr = &std_err;

static struct slop_file *open_streams = &std_in;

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
    slop_exit_flush = flush_all_at_exit;
    if ((f->flags & SLOP_F_LINEBUF) && has_newline(p, n) && flush_output(f) != 0)
        return 0;
    return n;
}

/* Interactive convention: show a pending prompt before waiting for stdin. Called
 * before every read(2) on stdin, buffered or direct. */
static void flush_prompt(FILE *f)
{
    if (f == stdin && std_out.state == SLOP_WRITING && std_out.pos != 0)
        (void)flush_output(&std_out);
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
    f->next = open_streams;
    open_streams = f;
    slop_exit_flush = flush_all_at_exit;
    return f;
}

int fflush(FILE *stream)
{
    int ret = 0;

    if (stream == NULL) {
        struct slop_file *f;

        for (f = open_streams; f != NULL; f = f->next) {
            if (f->state == SLOP_WRITING && fflush(f) != 0)
                ret = EOF;
        }
        return ret;
    }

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

int fclose(FILE *stream)
{
    struct slop_file **link;
    int ret = fflush(stream);

    if (close(stream->fd) != 0)
        ret = EOF;

    for (link = &open_streams; *link != NULL; link = &(*link)->next) {
        if (*link == stream) {
            *link = stream->next;
            break;
        }
    }

    if (stream->flags & SLOP_F_STATIC) {
        /* Any later use of a closed standard stream fails with EBADF. */
        stream->flags = SLOP_F_STATIC | SLOP_F_ERR;
        stream->state = SLOP_IDLE;
        stream->pos = 0;
        stream->len = 0;
        stream->next = NULL;
    } else {
        free(stream);
    }
    return ret;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    if (size == 0 || nmemb == 0)
        return 0;
    if (nmemb > (size_t)-1 / size) {
        stream->flags |= SLOP_F_ERR;
        errno = EINVAL;
        return 0;
    }
    return read_bytes(stream, ptr, size * nmemb) / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    if (size == 0 || nmemb == 0)
        return 0;
    if (nmemb > (size_t)-1 / size) {
        stream->flags |= SLOP_F_ERR;
        errno = EINVAL;
        return 0;
    }
    return slop_stdio_write(stream, ptr, size * nmemb) / size;
}

int fgetc(FILE *stream)
{
    unsigned char c;

    if (stream->state == SLOP_READING && stream->pos < stream->len)
        return stream->buf[stream->pos++];
    if (read_bytes(stream, &c, 1) != 1)
        return EOF;
    return c;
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

    if (slop_stdio_write(stream, &byte, 1) != 1)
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

    if (slop_stdio_write(stream, s, n) != n)
        return EOF;
    return 0;
}

int puts(const char *s)
{
    if (fputs(s, stdout) == EOF || fputc('\n', stdout) == EOF)
        return EOF;
    return 0;
}

int feof(FILE *stream)
{
    return (stream->flags & SLOP_F_EOF) != 0;
}

int ferror(FILE *stream)
{
    return (stream->flags & SLOP_F_ERR) != 0;
}

void clearerr(FILE *stream)
{
    stream->flags &= ~(SLOP_F_EOF | SLOP_F_ERR);
}
