/*
 * Tests for stdio streams (Stage 2 #4): fopen modes, buffering, fread/fwrite, the
 * character functions, error and end-of-file indicators, fflush and fclose.
 *
 * Files are created in the current directory (see libc-test-file.c). The standard
 * streams are checked by test_std_streams() on the host only, together with
 * scripts/tests/libc-test.sh, which feeds stdin and inspects stdout and stderr.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
#include "stdio-impl.h" /* the stream's fd, for the O_CLOEXEC check */
#include "thread.h"

#define FILE_S "slop-stdio-a"
#define FILE_T "slop-stdio-b"
#define BIG 10000

static unsigned char pattern[BIG];
static unsigned char back[BIG + 16];

static long file_size(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return -1;
    return (long)st.st_size;
}

static void test_write_read(void)
{
    static const char want[] = "n=42 x\nline2\nZ\xff" "abc";
    char got[64];
    FILE *f;
    size_t n;
    int c;

    f = fopen(FILE_S, "w");
    expect(f != NULL, "fopen w creates a file");
    if (f == NULL)
        return;
    expect(fprintf(f, "n=%d %s\n", 42, "x") == 7, "fprintf returns the byte count");
    expect(fputs("line2\n", f) >= 0, "fputs succeeds");
    expect(fputc('Z', f) == 'Z', "fputc returns the byte");
    expect(fputc(0x1ff, f) == 0xff, "fputc converts to unsigned char");
    expect(fwrite("abc", 1, 3, f) == 3, "fwrite returns the item count");
    expect(file_size(FILE_S) == 0, "a file stream is fully buffered");
    expect(ferror(f) == 0 && feof(f) == 0, "no indicators after writing");
    expect(fclose(f) == 0, "fclose a written stream");
    expect(file_size(FILE_S) == (long)sizeof want - 1, "fclose flushes the buffer");

    f = fopen(FILE_S, "r");
    expect(f != NULL, "fopen r of an existing file");
    if (f == NULL)
        return;
    expect(fgetc(f) == 'n' && getc(f) == '=', "fgetc and getc read bytes in order");
    n = fread(got, 1, sizeof got, f);
    expect(n == sizeof want - 3 && memcmp(got, want + 2, n) == 0,
           "fread returns the rest of the file");
    expect(feof(f) != 0 && ferror(f) == 0, "a short fread sets the EOF indicator");
    expect(fgetc(f) == EOF, "fgetc at end of file returns EOF");
    clearerr(f);
    expect(feof(f) == 0 && ferror(f) == 0, "clearerr clears the indicators");
    expect(fclose(f) == 0, "fclose a read stream");

    /* The EOF indicator is sticky (C17 7.21.7.1): after the file grows, reads still
     * return EOF until clearerr. */
    f = fopen(FILE_S, "r");
    if (f != NULL) {
        FILE *w;

        while (fgetc(f) != EOF)
            ;
        w = fopen(FILE_S, "a");
        expect(w != NULL, "fopen a for the sticky-EOF test");
        if (w != NULL) {
            expect(fputc('+', w) == '+', "append after EOF");
            expect(fclose(w) == 0, "fclose the appending stream");
        }
        expect(fgetc(f) == EOF && feof(f), "EOF stays set after the file grows");
        clearerr(f);
        expect(fgetc(f) == '+', "after clearerr the new byte is read");
        expect(fclose(f) == 0, "fclose after the sticky-EOF test");
    }

    /* 0xff must come back as 255, not EOF. */
    f = fopen(FILE_S, "rb");
    expect(f != NULL, "fopen rb");
    if (f == NULL)
        return;
    do {
        c = fgetc(f);
    } while (c != EOF && c != 'Z');
    expect(fgetc(f) == 255, "fgetc returns byte 0xff as 255");
    expect(fclose(f) == 0, "fclose after the 0xff check");

    /* Partial items are not counted. */
    f = fopen(FILE_S, "r");
    if (f != NULL) {
        expect(fread(got, 4, 16, f) == (sizeof want - 1) / 4,
               "fread counts only complete items");
        expect(feof(f) != 0, "fread of a partial item sets EOF");
        expect(fread(got, 0, 16, f) == 0 && fread(got, 4, 0, f) == 0,
               "fread of zero size or count returns 0");
        expect(fclose(f) == 0, "fclose after the partial-item check");
    }
}

static void test_large(void)
{
    FILE *f;
    size_t i;
    size_t got;
    int ok;

    for (i = 0; i < BIG; i++)
        pattern[i] = (unsigned char)(i * 7 % 251);

    f = fopen(FILE_S, "w");
    expect(f != NULL, "fopen w for the large test");
    if (f == NULL)
        return;
    /* A small buffered write, then one larger than the buffer, then a small one:
     * the bytes must land in order. */
    expect(fwrite("HEAD", 1, 4, f) == 4, "fwrite before a large write");
    expect(fwrite(pattern, 1, BIG, f) == BIG, "fwrite larger than the buffer");
    expect(fwrite("TAIL", 4, 1, f) == 1, "fwrite after a large write");
    expect(fclose(f) == 0, "fclose after the large write");
    expect(file_size(FILE_S) == BIG + 8, "large file size");

    f = fopen(FILE_S, "r");
    expect(f != NULL, "fopen r for the large test");
    if (f == NULL)
        return;
    got = fread(back, 1, 1, f);
    got += fread(back + 1, 1, 5000, f);     /* buffered part, then a direct read */
    got += fread(back + got, 7, 1, f) * 7;   /* small read after a direct one */
    got += fread(back + got, 1, sizeof back - got, f);
    expect(got == BIG + 8, "mixed-size freads return every byte");
    ok = memcmp(back, "HEAD", 4) == 0 && memcmp(back + 4, pattern, BIG) == 0 &&
         memcmp(back + 4 + BIG, "TAIL", 4) == 0;
    expect(ok, "mixed-size freads return the bytes in order");
    expect(fclose(f) == 0, "fclose after the large read");
}

static void test_modes(void)
{
    static const char *const bad[] = {"", "z", "rw", "r++", "rbb", "rx", "ax", "w+x+",
                                      "wxx", "R", "+r"};
    char got[32];
    FILE *f;
    size_t i;

    f = fopen(FILE_T, "w");
    if (f != NULL) {
        expect(fputs("0123456789", f) == 0, "fputs for the mode tests");
        expect(fclose(f) == 0, "fclose for the mode tests");
    }

    /* r+: read, then write in place; the switch gives back the read-ahead. */
    f = fopen(FILE_T, "r+");
    expect(f != NULL, "fopen r+");
    if (f != NULL) {
        expect(fread(got, 1, 2, f) == 2 && memcmp(got, "01", 2) == 0, "r+ reads");
        expect(fwrite("XY", 1, 2, f) == 2, "r+ writes after reading");
        expect(fgetc(f) == '4', "r+ reads after writing, at the right position");
        expect(fclose(f) == 0, "fclose r+");
    }
    f = fopen(FILE_T, "r");
    if (f != NULL) {
        expect(fread(got, 1, sizeof got, f) == 10 && memcmp(got, "01XY456789", 10) == 0,
               "r+ overwrote two bytes in place");
        expect(fclose(f) == 0, "fclose after the r+ check");
    }

    /* a: always at the end; a+ reads from the start. */
    f = fopen(FILE_T, "a");
    expect(f != NULL, "fopen a");
    if (f != NULL) {
        expect(fputs("ab", f) == 0, "a appends");
        expect(fclose(f) == 0, "fclose a");
        expect(file_size(FILE_T) == 12, "a wrote at the end");
    }
    f = fopen(FILE_T, "a+");
    expect(f != NULL, "fopen a+");
    if (f != NULL) {
        expect(fgetc(f) == '0', "a+ reads from the start");
        expect(fputs("cd", f) == 0 && fflush(f) == 0, "a+ writes");
        expect(file_size(FILE_T) == 14, "a+ writes at the end");
        expect(fclose(f) == 0, "fclose a+");
    }

    /* w+: truncates, and reading after writing first flushes. */
    f = fopen(FILE_T, "w+");
    expect(f != NULL, "fopen w+");
    if (f != NULL) {
        expect(file_size(FILE_T) == 0, "w+ truncates");
        expect(fputs("hello", f) == 0, "w+ writes");
        expect(fgetc(f) == EOF && feof(f), "w+ read at the write position is EOF");
        expect(file_size(FILE_T) == 5, "switching to reading flushes the output");
        expect(fclose(f) == 0, "fclose w+");
    }

    errno = 0;
    f = fopen(FILE_T, "wx");
    expect(f == NULL && errno == EEXIST, "fopen wx of an existing file fails with EEXIST");
    if (f != NULL)
        (void)fclose(f);
    expect(unlink(FILE_T) == 0, "unlink for wx");
    f = fopen(FILE_T, "w+bx");
    expect(f != NULL, "fopen w+bx creates a new file");
    if (f != NULL)
        expect(fclose(f) == 0, "fclose w+bx");

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        errno = 0;
        f = fopen(FILE_T, bad[i]);
        expect(f == NULL && errno == EINVAL, "fopen with an invalid mode fails with EINVAL");
        if (f != NULL)
            (void)fclose(f);
    }

    errno = 0;
    f = fopen("slop-stdio-missing", "r");
    expect(f == NULL && errno == ENOENT, "fopen r of a missing file fails with ENOENT");
    if (f != NULL)
        (void)fclose(f);
    errno = 0;
    f = fopen(".", "w");
    expect(f == NULL && errno == EISDIR, "fopen w of a directory fails with EISDIR");
    if (f != NULL)
        (void)fclose(f);

    expect(unlink(FILE_T) == 0, "unlink after the mode tests");
}

static void test_wrong_direction(void)
{
    char c;
    FILE *r = fopen(FILE_S, "r");
    FILE *w = fopen(FILE_T, "w");

    expect(r != NULL && w != NULL, "fopen for the direction tests");
    if (r != NULL && w != NULL) {
        errno = 0;
        expect(fread(&c, 1, 1, w) == 0 && ferror(w) && errno == EBADF,
               "fread on a write-only stream fails with EBADF");
        clearerr(w);
        errno = 0;
        expect(fgetc(w) == EOF && ferror(w) && errno == EBADF,
               "fgetc on a write-only stream fails with EBADF");
        clearerr(w);

        errno = 0;
        expect(fwrite("x", 1, 1, r) == 0 && ferror(r) && errno == EBADF,
               "fwrite on a read-only stream fails with EBADF");
        clearerr(r);
        errno = 0;
        expect(fputc('x', r) == EOF && errno == EBADF, "fputc on a read-only stream");
        errno = 0;
        expect(fputs("x", r) == EOF && errno == EBADF, "fputs on a read-only stream");
        errno = 0;
        expect(fprintf(r, "%d", 1) == -1 && errno == EBADF,
               "fprintf on a read-only stream fails with EBADF");
        clearerr(r);

        errno = 0;
        expect(fwrite("x", (size_t)-1, 2, w) == 0 && ferror(w) && errno == EINVAL,
               "fwrite with an overflowing size fails with EINVAL");
        clearerr(w);
        errno = 0;
        expect(fread(&c, (size_t)-1, 2, r) == 0 && ferror(r) && errno == EINVAL,
               "fread with an overflowing size fails with EINVAL");
        expect(fwrite("x", 0, 5, w) == 0 && !ferror(w), "fwrite of size 0 is not an error");
    }
    if (r != NULL)
        expect(fclose(r) == 0, "fclose after the direction tests (r)");
    if (w != NULL)
        expect(fclose(w) == 0, "fclose after the direction tests (w)");
    expect(unlink(FILE_T) == 0, "unlink after the direction tests");
}

/* fflush(NULL) reaches every open stream; a closed stream must be off the list (the
 * debug allocator would catch a walk through freed memory). */
static void test_flush_all(void)
{
    FILE *a = fopen(FILE_S, "w");
    FILE *b = fopen(FILE_T, "w");
    FILE *c = fopen("slop-stdio-c", "w");

    expect(a != NULL && b != NULL && c != NULL, "fopen three streams");
    if (a == NULL || b == NULL || c == NULL) {
        if (a != NULL)
            (void)fclose(a);
        if (b != NULL)
            (void)fclose(b);
        if (c != NULL)
            (void)fclose(c);
        return;
    }
    expect(fputs("aa", a) == 0 && fputs("bbb", b) == 0 && fputs("c", c) == 0,
           "write to three streams");
    expect(fclose(b) == 0, "fclose the middle stream");
    expect(fflush(NULL) == 0, "fflush(NULL) succeeds");
    expect(file_size(FILE_S) == 2 && file_size("slop-stdio-c") == 1,
           "fflush(NULL) flushes every open stream");
    expect(file_size(FILE_T) == 3, "fclose flushed the middle stream");
    expect(fclose(a) == 0, "fclose the first stream");
    expect(fclose(c) == 0, "fclose the last stream");
    expect(unlink(FILE_T) == 0 && unlink("slop-stdio-c") == 0, "unlink flush-all files");
}

/*
 * Returns the open flags of fd from /proc/self/fdinfo (an octal "flags:" line, see
 * proc(5)), or -1. Host only: the image does not mount /proc yet.
 */
static long fd_flags(int fd)
{
    char path[64];
    char text[512];
    const char *p;
    long flags = 0;
    size_t n;
    FILE *info;

    if (snprintf(path, sizeof path, "/proc/self/fdinfo/%d", fd) < 0)
        return -1;
    info = fopen(path, "r");
    if (info == NULL)
        return -1;
    n = fread(text, 1, sizeof text - 1, info);
    (void)fclose(info);
    text[n] = '\0';

    p = strstr(text, "flags:");
    if (p == NULL)
        return -1;
    p += 6;
    while (*p == '\t' || *p == ' ')
        p++;
    if (*p < '0' || *p > '7')
        return -1;
    for (; *p >= '0' && *p <= '7'; p++)
        flags = flags * 8 + (*p - '0');
    return flags;
}

/* D-015: every fopen stream is close-on-exec. */
static void test_cloexec(void)
{
    FILE *f;
    long flags;

    if (libc_test_is_init)
        return;
    f = fopen(FILE_S, "r");
    expect(f != NULL, "fopen for the O_CLOEXEC check");
    if (f == NULL)
        return;
    flags = fd_flags(f->fd);
    expect(flags >= 0, "read the stream's fd flags from /proc");
    expect(flags >= 0 && (flags & O_CLOEXEC) != 0, "fopen sets O_CLOEXEC");
    expect(fclose(f) == 0, "fclose after the O_CLOEXEC check");
}

/* /dev/full fails every write with ENOSPC. Host only: the image has no /dev yet. */
static void test_write_errors(void)
{
    FILE *f;

    if (libc_test_is_init)
        return;
    f = fopen("/dev/full", "w");
    expect(f != NULL, "fopen /dev/full");
    if (f == NULL)
        return;
    expect(fputs("buffered", f) == 0, "a buffered write to /dev/full succeeds");
    errno = 0;
    expect(fflush(f) == EOF && ferror(f) && errno == ENOSPC,
           "fflush to /dev/full fails with ENOSPC");
    clearerr(f);
    errno = 0;
    expect(fwrite(pattern, 1, BIG, f) == 0 && ferror(f) && errno == ENOSPC,
           "a direct fwrite to /dev/full fails with ENOSPC");
    clearerr(f);
    expect(fprintf(f, "%s", "late") == 4, "fprintf into the buffer succeeds");
    errno = 0;
    expect(fclose(f) == EOF && errno == ENOSPC, "fclose reports the failed flush");
}

/* Under the low RLIMIT_AS run: with the heap exhausted, fopen fails with ENOMEM. */
static void test_enomem(void)
{
    void *chain = NULL;
    size_t size;
    FILE *f;

    if (!libc_test_malloc_limited)
        return;
    for (size = 1024 * 1024; size >= 64; size /= 2) {
        void *p;

        while ((p = malloc(size)) != NULL) {
            *(void **)p = chain;
            chain = p;
        }
    }
    errno = 0;
    f = fopen(FILE_T, "w");
    expect(f == NULL && errno == ENOMEM, "fopen with no memory fails with ENOMEM");
    if (f != NULL)
        (void)fclose(f);
    while (chain != NULL) {
        void *next = *(void **)chain;

        free(chain);
        chain = next;
    }
    f = fopen(FILE_T, "w");
    expect(f != NULL, "fopen works again after memory is freed");
    if (f != NULL)
        expect(fclose(f) == 0 && unlink(FILE_T) == 0, "fclose after the ENOMEM test");
}

struct writer {
    FILE *stream;
    int *ready;
    char tag;
};

static void *write_records(void *arg)
{
    struct writer *w = arg;
    __atomic_add_fetch(w->ready, 1, __ATOMIC_ACQ_REL);
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
        return NULL;
    while (__atomic_load_n(w->ready, __ATOMIC_ACQUIRE) != 2) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 || now.tv_sec - start.tv_sec >= 4)
            return NULL;
    }
    for (int i = 0; i < 1024; i++) {
        if (fprintf(w->stream, "%c:%04d:%c\n", w->tag, i, w->tag) != 9)
            return NULL;
        if (i % 31 == 0 && fflush(NULL) != 0)
            return NULL;
        if (w->tag == 'B' && i % 23 == 0) {
            FILE *other = fopen(FILE_T, "w");
            if (other == NULL)
                return NULL;
            int written = fputc('x', other);
            if (fclose(other) != 0 || written != 'x')
                return NULL;
        }
    }
    return arg;
}

static void test_shared_output(void)
{
    struct slop_thread t = {0};
    int ready = 0;
    FILE *f = fopen(FILE_S, "w");
    struct writer a = {f, &ready, 'A'}, b = {f, &ready, 'B'};
    void *result = NULL;
    if (f == NULL || slop_thread_start(&t, write_records, &b) != 0) {
        if (f != NULL)
            (void)fclose(f);
        expect(0, "start shared stream writer");
        return;
    }
    int ok = write_records(&a) == &a;
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    expect(fclose(f) == 0 && ok && result == &b, "both writers flushed successfully");
    expect(file_size(FILE_T) == 1 && unlink(FILE_T) == 0, "open/close during flush-all");

    f = fopen(FILE_S, "r");
    if (f == NULL) {
        expect(0, "open shared stream output");
        return;
    }
    int counts[2] = {0};
    char record[9], want[10];
    for (int i = 0; i < 2048; i++) {
        if (fread(record, 1, sizeof record, f) != sizeof record ||
            (record[0] != 'A' && record[0] != 'B') ||
            snprintf(want, sizeof want, "%c:%04d:%c\n", record[0],
                     counts[record[0] - 'A']++, record[0]) != 9 ||
            memcmp(record, want, sizeof record) != 0) {
            ok = 0;
            break;
        }
    }
    expect(ok && counts[0] == 1024 && counts[1] == 1024 && fgetc(f) == EOF && feof(f),
           "fprintf records remain complete and ordered per writer during flush-all");
    expect(fclose(f) == 0, "close shared stream output");
}

static void *flush_during_switch(void *arg)
{
    return fflush(NULL) == 0 ? arg : NULL;
}

/* Force the window between flush-all seeing output and acquiring the lock.
 * Hold the lock like a blocked read, but release on timeout so failures finish. */
static void test_switch(FILE *f)
{
    struct slop_thread t = {0};
    const struct timespec delay = {0, 1000000};
    void *result;
    slop_stream_lock(f);
    f->state = SLOP_WRITING;
    if (slop_thread_start(&t, flush_during_switch, f) != 0)
        _exit(1);
    int observed = 0;
    for (int i = 0; i < 2000; i++) {
        if (__atomic_load_n(&slop_streams_mutex.state, __ATOMIC_RELAXED)) {
            observed = 1;
            if (nanosleep(&delay, NULL) != 0)
                _exit(1);
            break;
        }
        if (nanosleep(&delay, NULL) != 0)
            _exit(1);
    }
    f->state = SLOP_READING;
    for (int i = 0; i < 2000 && __atomic_load_n(&slop_streams_mutex.state, __ATOMIC_RELAXED); i++)
        if (nanosleep(&delay, NULL) != 0)
            _exit(1);
    int done = !__atomic_load_n(&slop_streams_mutex.state, __ATOMIC_RELAXED);
    /* The next fork probe waits for a real reader to enter this state. */
    f->state = SLOP_IDLE;
    slop_mutex_unlock(&f->lock);
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    expect(observed && done && result == f, "flush-all releases registry on write-to-read switch");
}

static void *read_pipe(void *arg)
{
    return fgetc(arg) == 'x' ? arg : NULL;
}

/* A reader with no data must not prevent an unrelated flush or fork. */
static void test_blocked_reader(void)
{
    struct slop_thread t = {0};
    void *result = NULL;
    /* Linux opens a FIFO for update without waiting for a peer. */
    if (mknod(FILE_T, S_IFIFO | 0600, 0) != 0) {
        expect(0, "create FIFO for blocked stdio reader");
        return;
    }
    FILE *f = fopen(FILE_T, "r+");
    if (f != NULL)
        test_switch(f);
    int writer = open(FILE_T, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (unlink(FILE_T) != 0 || f == NULL || writer < 0 ||
        slop_thread_start(&t, read_pipe, f) != 0) {
        if (writer >= 0)
            (void)close(writer);
        if (f != NULL)
            (void)fclose(f);
        expect(0, "start blocked stdio reader");
        return;
    }
    const struct timespec delay = {0, 1000000};
    for (int i = 0; i < 3000 && f->state != SLOP_READING; i++)
        if (nanosleep(&delay, NULL) != 0 && errno != EINTR)
            break;
    int ok = f->state == SLOP_READING && fflush(NULL) == 0;
    if (ok && libc_test_is_init) {
        int status;
        pid_t pid = fork();
        if (pid == 0) {
            if (!ferror(f))
                _exit(1);
            clearerr(f);
            _exit(ferror(f) || fclose(f) != 0);
        }
        ok = pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
             WEXITSTATUS(status) == 0;
    }
    if (write(writer, "x", 1) != 1 || close(writer) != 0 ||
        slop_thread_join(&t, &result) != 0)
        _exit(1);
    expect(ok && result == f && !ferror(f), "flush-all and fork leave blocked reader intact");
    expect(fclose(f) == 0, "close pipe stream");
}

void test_stdio_threads(void)
{
    test_shared_output();
    test_blocked_reader();
    expect(unlink(FILE_S) == 0, "unlink shared stdio file");
}

void test_stdio(void)
{
    test_write_read();
    test_large();
    test_modes();
    test_wrong_direction();
    test_flush_all();
    test_cloexec();
    test_write_errors();
    test_enomem();
    expect(unlink(FILE_S) == 0, "unlink the stdio test file");
}

/*
 * Host only, with stdin from the script (slop-stdin\nline 2\n). The script compares
 * the whole of stdout: the printf/putchar/puts line must precede a raw write (line
 * buffering), and "prompt-order AB" proves that reading stdin flushed the pending "A"
 * before the raw write of "B".
 */
void test_std_streams(void)
{
    static const char want_in[] = "slop-stdin\nline 2\n";
    char in[64];
    size_t n = 0;
    int c;

    expect(printf("libc-test: stdout %d %s", 42, "ok") == 23, "printf returns the count");
    expect(putchar(' ') == ' ', "putchar returns the byte");
    expect(puts("puts") >= 0, "puts succeeds");
    /* Line buffering: the newline from puts already flushed, so this raw write must
     * come out after that line. */
    expect(write(1, "libc-test: line-buffered\n", 25) == 25, "raw write after puts");

    expect(printf("libc-test: prompt-order A") == 25, "printf a prompt");
    c = getchar();
    expect(write(1, "B\n", 2) == 2, "raw write after the prompt");
    while (c != EOF && n < sizeof in) {
        in[n++] = (char)c;
        c = getchar();
    }
    expect(n == sizeof want_in - 1 && memcmp(in, want_in, n) == 0,
           "getchar reads stdin to the end");
    expect(feof(stdin) && !ferror(stdin), "stdin EOF indicator");
    expect(getchar() == EOF, "getchar stays at EOF");
}
