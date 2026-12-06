/*
 * slopcc-pp-fuzz: generated inputs for the slopcc preprocessor (Stage 8 #14,
 * docs/SLOPCC.md "Tests"). Built with UBSan traps; runs the preprocessor in-process.
 *
 *   slopcc-pp-fuzz COUNT [-Idir]... FILE...
 *
 * Every FILE is first preprocessed unchanged and must give no error. Then COUNT
 * generated inputs are run: two thirds are random token soup built from fragments
 * that stress the preprocessor (directives, macro definitions with # and ##,
 * unterminated comments and literals, splices, trigraphs, stray bytes, runaway
 * expansions, deep nesting); one third are FILEs with one to eight random mutations
 * (byte flips, deleted, duplicated and inserted ranges, truncation). Each run has a
 * memory limit of 8 MiB. A crash or UBSan trap kills the program, a hang is caught
 * by the caller's timeout; the program itself checks that the arena never exceeds
 * the limit and that every 97th input gives the same result when run again.
 * The generator is deterministic (fixed seed).
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pp.h"

#define NAME "slopcc-pp-fuzz"
#define FUZZ_MEMORY ((size_t)8 * 1024 * 1024)
#define MAX_FILES 512
#define MAX_DIRS 16
#define MAX_INPUT 300000

struct input {
    const char *path;
    char *data;
    size_t len;
};

static struct input files[MAX_FILES];
static int nfiles;
static const char *dirs[MAX_DIRS];
static int ndirs;
static int failures;
static uint64_t rng = 0x2545f4914f6cdd1dULL;
static size_t peak;

static uint64_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static size_t below(size_t n)
{
    return n == 0 ? 0 : (size_t)(next_rand() % n);
}

static const char *const frags[] = {
    "#define ", "#undef ", "#if ", "#ifdef ", "#ifndef ", "#elif ", "#else", "#endif",
    "#include ", "#line ", "#error ", "#pragma ", "#pragma once", "# ", "%:", "#", "##",
    "%:%:", "#define f(x) ", "#define g(x, ...) ", "#define h() ", "#define F(...) ",
    "#define X ", "#define Y X", "#define s(x) #x", "#define c(a, b) a ## b",
    "#include <stdint.h>", "#include \"missing.h\"", "#include", "#include <",
    "#if defined(X) && ", "#if 1/0", "#if 0x7fffffffffffffff + 1", "#if -9223372036854775807 - 2",
    "#if 1 << 63", "#if (", "#if 'ab'", "#line 0", "#line 4294967296", "#line 12 \"f.c\"",
    "_Pragma(\"x\")", "_Pragma(", "f", "g", "h", "x", "y", "X", "Y", "F", "s", "c",
    "__VA_ARGS__", "defined", "__LINE__", "__FILE__", "_Pragma", "L", "u8", "a", "b",
    "(", ")", "(", ")", ",", ",", "...", "+", "-", "*", "/", "%", "<<", ">>", "?", ":",
    "!", "~", "&&", "||", "==", "<", ">", ".", "->", "0", "1", "2", "0x", "08",
    "0x7fffffffffffffff", "18446744073709551615", "99999999999999999999999", "1.5e+3",
    "1u", "1ull", "1lul", "'a'", "'\\n'", "'\\x100'", "'\\777'", "''", "L'x'", "\"s\"",
    "\"\\\"\"", "u8\"x\"", "'", "\"", "<stdio.h>", "\"nofile.h\"", "/*", "*/", "/**/",
    "//", "\\\n", "\n", "\n", "\n", "\n", " ", "\t", "?\?=", "?\?/", "?\?/\n", "\r\n",
    "\r", "\x01", "\xff", "\xc3\xa9", "@", "$", "`", "\\", "\f", "\v"
};

static int append_bytes(char *buf, size_t *len, const char *s, size_t n)
{
    if (n > MAX_INPUT - *len)
        return -1;
    memcpy(buf + *len, s, n);
    *len += n;
    return 0;
}

static void soup(char *buf, size_t *len)
{
    size_t n = below(400), i;

    *len = 0;
    switch (below(12)) {
    case 0: { /* exponential expansion: each macro expands to the next one twice */
        size_t depth = 8 + below(40);
        char line[64];

        for (i = 0; i < depth; i++) {
            int k = snprintf(line, sizeof line, "#define m%lu m%lu m%lu\n",
                             (unsigned long)i, (unsigned long)i + 1, (unsigned long)i + 1);

            if (k > 0)
                (void)append_bytes(buf, len, line, (size_t)k);
        }
        (void)append_bytes(buf, len, "m0\n", 3);
        return;
    }
    case 1: { /* deeply nested invocations, parentheses or conditionals */
        size_t depth = 100 + below(2000);
        const char *open[] = { "f(", "(", "#if 1\n", "g(1,", "s(" };
        const char *close[] = { ")", ")", "#endif\n", ")", ")" };
        size_t which = below(5);

        const char *head = "#define f(x) x\n#define g(x, ...) x\n#define s(x) #x\n#if ";

        (void)append_bytes(buf, len, head, strlen(head));
        if (which != 1)
            (void)append_bytes(buf, len, "1\n", 2);
        for (i = 0; i < depth; i++)
            (void)append_bytes(buf, len, open[which], strlen(open[which]));
        (void)append_bytes(buf, len, which == 2 ? "1\n" : "1", which == 2 ? 2 : 1);
        for (i = 0; i < depth; i++)
            (void)append_bytes(buf, len, close[which], strlen(close[which]));
        (void)append_bytes(buf, len, "\n#endif\n", 8);
        return;
    }
    default:
        break;
    }
    for (i = 0; i < n; i++) {
        const char *f = frags[below(sizeof frags / sizeof frags[0])];

        if (append_bytes(buf, len, f, strlen(f)) < 0)
            break;
        if (below(3) == 0)
            (void)append_bytes(buf, len, " ", 1);
    }
}

static void mutate(char *buf, size_t *len, const struct input *in)
{
    size_t k, rounds = 1 + below(8);

    *len = in->len < MAX_INPUT ? in->len : MAX_INPUT;
    memcpy(buf, in->data, *len);
    for (k = 0; k < rounds; k++) {
        size_t at = below(*len + 1), n = 1 + below(64);
        const char *f;

        switch (below(5)) {
        case 0:
            if (at < *len)
                buf[at] = (char)next_rand();
            break;
        case 1:
            if (n > *len - at)
                n = *len - at;
            memmove(buf + at, buf + at + n, *len - at - n);
            *len -= n;
            break;
        case 2:
            if (n > *len - at)
                n = *len - at;
            if (n <= MAX_INPUT - *len) {
                memmove(buf + at + n, buf + at, *len - at);
                *len += n;
            }
            break;
        case 3:
            f = frags[below(sizeof frags / sizeof frags[0])];
            n = strlen(f);
            if (n <= MAX_INPUT - *len) {
                memmove(buf + at + n, buf + at, *len - at);
                memcpy(buf + at, f, n);
                *len += n;
            }
            break;
        default:
            *len = at;
            break;
        }
    }
}

struct result {
    int errors;
    size_t out_len;
    uint64_t out_hash;
};

static const char *dir_of(const char *path, char *dir, size_t size)
{
    const char *slash = strrchr(path, '/');
    size_t n;

    if (slash == NULL)
        return "";
    for (n = 0; path + n < slash && n + 1 < size; n++)
        dir[n] = path[n];
    dir[n] = '\0';
    return dir;
}

static struct result run_one(const char *name, const char *text, size_t len, size_t limit)
{
    struct cc_buf out = { NULL, 0, 0 };
    struct result r;
    char dir[256];
    struct pp pp;
    size_t i;
    int k;

    memset(&r, 0, sizeof r);
    if (pp_init(&pp, limit, NULL) == 0) {
        for (k = 0; k < ndirs; k++)
            (void)pp_add_include_dir(&pp, dirs[k]);
        if (pp_push_buffer(&pp, name, dir_of(name, dir, sizeof dir), text, len, 0) == 0 &&
            pp_push_predefined(&pp) == 0)
            (void)pp_write_text(&pp, &out, 1);
    }
    if (limit == FUZZ_MEMORY && pp.arena.used > peak)
        peak = pp.arena.used;
    if (pp.arena.used > limit) {
        (void)printf("%s: FAIL: %s used %lu bytes, over the limit of %lu\n", NAME, name,
                     (unsigned long)pp.arena.used, (unsigned long)limit);
        failures++;
    }
    r.errors = pp.errors;
    r.out_len = out.len;
    r.out_hash = 1469598103934665603ull;
    for (i = 0; i < out.len; i++) {
        r.out_hash ^= (unsigned char)out.data[i];
        r.out_hash *= 1099511628211ull;
    }
    pp_release(&pp);
    return r;
}

static int read_file(const char *path, struct input *in)
{
    struct stat st;
    ssize_t n;
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || st.st_size < 0 || st.st_size > MAX_INPUT) {
        (void)close(fd);
        return -1;
    }
    in->path = path;
    in->len = (size_t)st.st_size;
    in->data = malloc(in->len + 1);
    if (in->data == NULL) {
        (void)close(fd);
        return -1;
    }
    n = read(fd, in->data, in->len);
    (void)close(fd);
    if (n < 0 || (size_t)n != in->len)
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    long count = 0, i, accepted = 0, rejected = 0, repeats = 0;
    const char *p;
    char *buf;
    int a;

    if (argc < 3) {
        (void)fprintf(stderr, "usage: %s COUNT [-Idir]... FILE...\n", argv[0]);
        return 2;
    }
    for (p = argv[1]; *p >= '0' && *p <= '9' && count <= 10000000; p++)
        count = count * 10 + (*p - '0');
    if (*p != '\0' || p == argv[1] || count < 1 || count > 10000000) {
        (void)fprintf(stderr, "%s: bad count %s\n", NAME, argv[1]);
        return 2;
    }
    for (a = 2; a < argc; a++) {
        if (strncmp(argv[a], "-I", 2) == 0 && argv[a][2] != '\0') {
            if (ndirs == MAX_DIRS)
                return 2;
            dirs[ndirs++] = argv[a] + 2;
        } else {
            if (nfiles == MAX_FILES || read_file(argv[a], &files[nfiles]) < 0) {
                (void)fprintf(stderr, "%s: cannot use input %s\n", NAME, argv[a]);
                return 2;
            }
            nfiles++;
        }
    }
    if (nfiles == 0)
        return 2;
    buf = malloc(MAX_INPUT);
    if (buf == NULL)
        return 1;

    for (a = 0; a < nfiles; a++) {
        struct result r = run_one(files[a].path, files[a].data, files[a].len, PP_DEFAULT_MEMORY);

        if (r.errors != 0 || r.out_len == 0) {
            (void)printf("%s: FAIL: unmodified %s gives %d errors\n", NAME, files[a].path,
                         r.errors);
            failures++;
        }
    }

    for (i = 0; i < count; i++) {
        struct input *in = &files[(size_t)i % (size_t)nfiles];
        const char *name = "fuzz.c";
        struct result r;
        size_t len;

        if (i % 3 == 2) {
            mutate(buf, &len, in);
            name = in->path;
        } else {
            soup(buf, &len);
        }
        r = run_one(name, buf, len, FUZZ_MEMORY);
        if (r.errors == 0)
            accepted++;
        else
            rejected++;
        if (i % 97 == 0) {
            struct result again = run_one(name, buf, len, FUZZ_MEMORY);

            repeats++;
            if (again.errors != r.errors || again.out_len != r.out_len ||
                again.out_hash != r.out_hash) {
                (void)printf("%s: FAIL: input %ld gives a different result when run again\n",
                             NAME, i);
                failures++;
            }
        }
    }
    free(buf);
    if (failures != 0) {
        (void)printf("%s: FAIL (%d problems)\n", NAME, failures);
        return 1;
    }
    (void)printf("%s: PASS (%d unmodified files without errors; %ld generated inputs: "
                 "%ld accepted, %ld rejected with a diagnostic; %ld repeated runs equal; "
                 "peak arena %lu bytes, limit %lu for generated inputs)\n",
                 NAME, nfiles, count, accepted, rejected, repeats, (unsigned long)peak,
                 (unsigned long)FUZZ_MEMORY);
    return 0;
}
