/*
 * slopcc-pp-fuzz: generated inputs for the slopcc preprocessor (Stage 8 #14,
 * docs/slopcc/README.md "Tests"). Built with UBSan traps; runs the preprocessor in-process.
 *
 *   slopcc-pp-fuzz COUNT -wWORKDIR -xSLOPCC [-Idir]... FILE...
 *
 * First, interface checks: the input-nesting limit of pp_push_file, pp_push_buffer
 * and pp_push_command_line gives a diagnostic, and the macro expansion limit, which
 * the 256 MiB arena of the slopcc binary always stops first, is reached with a 1 GiB
 * arena. Every FILE is then preprocessed unchanged and must give no error. Then COUNT
 * generated inputs are run: two thirds are random token soup built from fragments
 * that stress the preprocessor (directives, macro definitions with # and ##,
 * unterminated comments and literals, splices, trigraphs, stray bytes, runaway
 * expansions, deep nesting); one third are FILEs with one to eight random mutations
 * (byte flips, deleted, duplicated and inserted ranges, truncation). Each run has a
 * memory limit of 8 MiB. A crash or UBSan trap kills the program and a hang is caught
 * by the caller's timeout. Half of the token soup and the FILEs named *.S are assembly
 * source (pp->assembly, D-214), the rest is C. For every input the program checks:
 *
 *  - pp_write_text() fails (-1) exactly when errors were reported;
 *  - every diagnostic line is `FILE:LINE: error: MESSAGE`, one per reported error
 *    (plus the "too many errors" line), and an input with errors has at least one;
 *  - the input took less than INPUT_BUDGET seconds;
 *  - the -E output of every accepted token-soup input and of every 4th accepted
 *    mutated source (they are large; this keeps the run time down), preprocessed
 *    again, gives the same token sequence as the input (pp_next: kind and spelling
 *    of every token; a "\\?" that the writer puts into a literal counts as '?', see
 *    hash_spelling), unless pp_write_text() returned 1 (a '#' from macro
 *    replacement that had to start an output line; counted);
 *  - every 97th input gives the same output and diagnostics when run again;
 *  - every SAMPLE_EVERY-th input is also written to WORKDIR and run through the real
 *    slopcc binary (SLOPCC -E): it must exit 0 with the same output when the
 *    in-process run accepted it, and exit 1 with no output and the same diagnostics
 *    when it was rejected (inputs rejected only by the 8 MiB limit are skipped, since
 *    the binary has 256 MiB).
 *
 * The generator is deterministic (fixed seed).
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "pp.h"

#define NAME "slopcc-pp-fuzz"
#define FUZZ_MEMORY ((size_t)8 * 1024 * 1024)
#define BIG_MEMORY ((size_t)1024 * 1024 * 1024)
#define MAX_FILES 512
#define MAX_DIRS 16
#define MAX_INPUT 300000
#define MAX_DIAG 65536
#define MAX_PATH 4096
#define INPUT_BUDGET 30 /* seconds per generated input, emulated CPUs included */
#define SAMPLE_EVERY 40
#define READ_BACK_MUTATED 4 /* read back every 4th accepted mutated source (run time) */

struct input {
    const char *path;
    char *data;
    size_t len;
};

static struct input files[MAX_FILES];
static int nfiles;
static const char *dirs[MAX_DIRS];
static int ndirs;
static const char *work_dir;
static const char *slopcc_path;
static char diag_path[MAX_PATH];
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

static void fail(const char *what, long input)
{
    if (input >= 0)
        (void)printf("%s: FAIL: input %ld: %s\n", NAME, input, what);
    else
        (void)printf("%s: FAIL: %s\n", NAME, what);
    failures++;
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
    "\r", "\x01", "\xff", "\xc3\xa9", "@", "$", "`", "\\", "\f", "\v", "\\u00e9", "#line 3 \"a\\\\b\"",
    "$X", "$f(", "$1", "$$", "$L'x'",
    /* a splice that leaves "??" before a trigraph character after phase 1 */
    "\"?\\\n?=\"", "'?\\\n?/'", "\"a?\\\n?'\"", "?\\\n?(", "#line 9 \"?\\\n?-\""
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
        unsigned char byte;
        const char *f;

        switch (below(5)) {
        case 0:
            byte = (unsigned char)(next_rand() & 0xffu);
            if (at < *len)
                memcpy(buf + at, &byte, 1); /* no conversion to a signed char */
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

/* ------------------------------------------------------------ one run */

struct job {
    const char *name;      /* file name the preprocessor reports; *.S is assembly source */
    const char *text;
    size_t len;
    size_t limit;          /* arena cap */
    const char *first_dir; /* -I directory searched before `dirs`, or NULL */
    int use_dirs;          /* search the -I directories of the command line */
    int predefined;        /* push the predefined macros */
    int tokens;            /* 1: digest pp_next(); 0: pp_write_text() with markers */
};

struct result {
    int errors;
    int write_rc;
    char *out;             /* malloc'd -E text (tokens == 0) */
    size_t out_len;
    uint64_t digest;       /* token digest (tokens == 1) */
    unsigned long ntokens;
    char diag[MAX_DIAG + 1];
    size_t diag_len;
};

static uint64_t hash_bytes(uint64_t h, const char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ull;
    }
    return h;
}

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

/*
 * Hashes a token's spelling as the -E writer may spell it again (ppout.c, put_text):
 * inside a literal "\\?" counts as '?', and outside one (a pragma body) a space between
 * '?' and "?X", X a trigraph character, is skipped. Both have the same value or tokens.
 */
static uint64_t hash_spelling(uint64_t h, const char *s, size_t n)
{
    size_t i;
    char quote = 0;

    for (i = 0; i < n; i++) {
        char c = s[i];

        if (quote != 0 && c == '\\' && i + 1 < n) {
            h = s[i + 1] == '?' ? hash_bytes(h, "?", 1) : hash_bytes(h, s + i, 2);
            i++;
            continue;
        }
        if (quote != 0 && c == quote)
            quote = 0;
        else if (quote == 0 && (c == '"' || c == '\''))
            quote = c;
        else if (quote == 0 && c == ' ' && i > 0 && s[i - 1] == '?' && i + 2 < n &&
                 s[i + 1] == '?' && s[i + 2] != '\0' && strchr("=(/)'<!>-", s[i + 2]) != NULL)
            continue;
        h = hash_bytes(h, &c, 1);
    }
    return h;
}

static int read_all(const char *path, char *buf, size_t cap, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    *len = 0;
    if (fd < 0)
        return -1;
    for (;;) {
        ssize_t n = read(fd, buf + *len, cap - *len);

        if (n < 0) {
            (void)close(fd);
            return -1;
        }
        if (n == 0)
            break;
        *len += (size_t)n;
        if (*len == cap)
            break;
    }
    (void)close(fd);
    return 0;
}

/* Runs one job; returns 0, or -1 if the harness itself failed (diagnostic file). */
static int run_job(const struct job *j, struct result *r)
{
    struct cc_buf out = { NULL, 0, 0 };
    char dir[MAX_PATH];
    struct pp pp;
    FILE *diag;
    int k;

    memset(r, 0, sizeof *r);
    r->digest = 1469598103934665603ull;
    r->write_rc = -1;
    diag = fopen(diag_path, "w");
    if (diag == NULL) {
        fail("cannot create the diagnostics file", -1);
        return -1;
    }
    if (pp_init(&pp, j->limit, diag) == 0) {
        int ok = 1;

        pp.assembly = pp_is_assembly(j->name);
        if (j->first_dir != NULL && pp_add_include_dir(&pp, j->first_dir) < 0)
            ok = 0;
        for (k = 0; ok && j->use_dirs && k < ndirs; k++) {
            if (pp_add_include_dir(&pp, dirs[k]) < 0)
                ok = 0;
        }
        if (ok && pp_push_buffer(&pp, j->name, dir_of(j->name, dir, sizeof dir), j->text,
                                 j->len, 0) == 0 &&
            (!j->predefined || pp_push_predefined(&pp) == 0)) {
            if (j->tokens) {
                const struct tok *t;

                for (t = pp_next(&pp); t->kind != TK_EOF; t = pp_next(&pp)) {
                    unsigned char kind = t->kind;

                    r->digest = hash_bytes(r->digest, (const char *)&kind, 1);
                    r->digest = hash_spelling(r->digest, t->text, t->len);
                    r->digest = hash_bytes(r->digest, "", 1);
                    r->ntokens++;
                }
                r->write_rc = pp.errors != 0 ? -1 : 0;
            } else {
                r->write_rc = pp_write_text(&pp, &out, 1);
            }
        }
    }
    if (j->limit == FUZZ_MEMORY && pp.arena.used > peak)
        peak = pp.arena.used;
    r->errors = pp.errors;
    if (out.len != 0) {
        r->out = malloc(out.len);
        if (r->out != NULL) {
            memcpy(r->out, out.data, out.len);
            r->out_len = out.len;
        }
    }
    pp_release(&pp);
    if (fclose(diag) != 0 || read_all(diag_path, r->diag, MAX_DIAG, &r->diag_len) < 0) {
        fail("cannot read the diagnostics file", -1);
        return -1;
    }
    r->diag[r->diag_len] = '\0';
    return 0;
}

static int memory_limited(const struct result *r)
{
    return strstr(r->diag, "memory limit of") != NULL;
}

/* 1 if `line` (len bytes, no new-line) is `FILE:LINE: error: MESSAGE`. */
static int located(const char *line, size_t len)
{
    const char *e = strstr(line, ": error: ");
    const char *p;

    if (e == NULL || (size_t)(e - line) >= len)
        return 0;
    p = e;
    while (p > line && p[-1] >= '0' && p[-1] <= '9')
        p--;
    return p != e && p - 1 > line && p[-1] == ':';
}

/* The diagnostics of `r` agree with its error count and are all located. */
static void check_diagnostics(const struct result *r, long input)
{
    const char *s = r->diag, *end = r->diag + r->diag_len;
    int lines = 0, trailer = 0;

    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        size_t len;

        if (nl == NULL) {
            fail("diagnostic without a new-line", input);
            return;
        }
        len = (size_t)(nl - s);
        if (len > 30 && memcmp(s, "slopcc: error: too many errors (", 32) == 0 &&
            nl + 1 == end) {
            trailer = 1;
        } else if (!located(s, len)) {
            (void)printf("%s: FAIL: input %ld: diagnostic without FILE:LINE: %.*s\n", NAME,
                         input, (int)(len > 200 ? 200 : len), s);
            failures++;
            return;
        } else {
            lines++;
        }
        s = nl + 1;
    }
    if (lines != r->errors) {
        (void)printf("%s: FAIL: input %ld: %d errors but %d diagnostics\n", NAME, input,
                     r->errors, lines);
        failures++;
    }
    if (trailer && r->errors < PP_MAX_ERRORS)
        fail("\"too many errors\" before the limit", input);
    if ((r->write_rc < 0) != (r->errors != 0))
        fail("pp_write_text result disagrees with the error count", input);
}

static double seconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* ------------------------------------------------------------ real binary */

static int write_file(const char *path, const char *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    size_t done = 0;

    if (fd < 0)
        return -1;
    while (done < len) {
        ssize_t n = write(fd, data + done, len - done);

        if (n <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)n;
    }
    return close(fd);
}

static char sample_out[FUZZ_MEMORY + 1]; /* an -E text cannot outgrow the arena */
static char sample_err[MAX_DIAG + 1];

/* Runs SLOPCC -E [-I first_dir] [-I dirs]... path; returns its exit status or -1. */
static int run_binary(const char *path, const char *first_dir, size_t *out_len,
                      size_t *err_len)
{
    char out_path[MAX_PATH], err_path[MAX_PATH];
    char *argv[4 + 2 * (MAX_DIRS + 1)];
    int argc = 0, status, k;
    pid_t pid;

    if (snprintf(out_path, sizeof out_path, "%s/sample.out", work_dir) >= (int)sizeof out_path ||
        snprintf(err_path, sizeof err_path, "%s/sample.err", work_dir) >= (int)sizeof err_path)
        return -1;
    argv[argc++] = (char *)slopcc_path;
    argv[argc++] = (char *)"-E";
    if (first_dir != NULL) {
        argv[argc++] = (char *)"-I";
        argv[argc++] = (char *)first_dir;
    }
    for (k = 0; k < ndirs; k++) {
        argv[argc++] = (char *)"-I";
        argv[argc++] = (char *)dirs[k];
    }
    argv[argc++] = (char *)path;
    argv[argc] = NULL;
    (void)fflush(stdout);
    pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        char *envp[] = { NULL };
        int o, e, out, err;

        /* Child: standard output and error to the two files, then exec. */
        o = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (o < 0)
            _exit(126);
        out = dup2(o, 1);
        (void)close(o);
        if (out < 0)
            _exit(126);
        e = open(err_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (e < 0) {
            (void)close(out);
            _exit(126);
        }
        err = dup2(e, 2);
        (void)close(e);
        if (err < 0) {
            (void)close(out);
            _exit(126);
        }
        (void)execve(slopcc_path, argv, envp);
        (void)close(out);
        (void)close(err);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) {
    }
    if (read_all(out_path, sample_out, sizeof sample_out - 1, out_len) < 0 ||
        read_all(err_path, sample_err, sizeof sample_err - 1, err_len) < 0)
        return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Input `input` through the slopcc binary, compared with an in-process run that uses
 * the same file name and search path. Returns 1 if compared, 0 if skipped. */
static int compare_binary(const char *text, size_t len, const char *orig_name, long input)
{
    char path[MAX_PATH], dir[MAX_PATH];
    const char *first_dir;
    struct result *r = malloc(sizeof *r);
    struct job j;
    size_t out_len, err_len;
    int status, compared = 0;

    if (r == NULL)
        return 0;
    if (snprintf(path, sizeof path, "%s/sample.%s", work_dir,
                 pp_is_assembly(orig_name) ? "S" : "c") >= (int)sizeof path ||
        write_file(path, text, len) != 0) {
        fail("cannot write the sample file", input);
        free(r);
        return 0;
    }
    /* "..." includes of a mutated source still find the files beside the original. */
    first_dir = dir_of(orig_name, dir, sizeof dir);
    if (first_dir[0] == '\0')
        first_dir = NULL;
    memset(&j, 0, sizeof j);
    j.name = path;
    j.text = text;
    j.len = len;
    j.limit = FUZZ_MEMORY;
    j.first_dir = first_dir;
    j.use_dirs = 1;
    j.predefined = 1;
    if (run_job(&j, r) == 0 && !memory_limited(r)) {
        status = run_binary(path, first_dir, &out_len, &err_len);
        compared = 1;
        if (r->errors == 0) {
            if (status != 0 || err_len != 0 || out_len != r->out_len ||
                (out_len != 0 && memcmp(sample_out, r->out, out_len) != 0))
                fail("slopcc binary differs from the in-process run (accepted input)", input);
        } else if (status != 1 || out_len != 0 || err_len != r->diag_len ||
                   memcmp(sample_err, r->diag, err_len) != 0) {
            (void)printf("%s: FAIL: input %ld: slopcc binary: status %d, %lu output bytes, "
                         "diagnostics %s the in-process run's\n", NAME, input, status,
                         (unsigned long)out_len,
                         err_len == r->diag_len && memcmp(sample_err, r->diag, err_len) == 0 ?
                         "equal to" : "different from");
            failures++;
        }
    }
    free(r->out);
    free(r);
    return compared;
}

/* ------------------------------------------------------------ interface checks */

static void check_interface(void)
{
    static const char nested[] = "slopcc: error: x: input files nested too deeply (limit 64)\n";
    struct result *r = malloc(sizeof *r);
    char line[64];
    unsigned i, way;
    size_t len;
    struct pp pp;
    FILE *diag;
    char *src;

    if (r == NULL)
        return;
    /* Unsupported pragmas are rejected before the writer. Feed it the common
     * #pragma/_Pragma token directly, then read the output as source. */
    if (pp_init(&pp, PP_DEFAULT_MEMORY, stderr) == 0) {
        struct tok pragma = { .kind = TK_PRAGMA, .text = "foo \\", .len = 5, .line = 1 };
        struct cc_buf out = { NULL, 0, 0 };
        static const char want[] = "#pragma foo \\/**/\nint x;\n";

        pp.main.pending = &pragma;
        if (pp_push_buffer(&pp, "x", "", "\nint x;\n", 8, 0) < 0 ||
            pp_write_text(&pp, &out, 0) != 0 || out.len != sizeof want - 1 ||
            memcmp(out.data, want, out.len) != 0 ||
            pp_push_buffer(&pp, "again", "", out.data, out.len, 0) < 0) {
            fail("pragma splices the next declaration", -1);
        } else {
            struct cc_buf rest = { NULL, 0, 0 };
            pp.files[0].directive = 1;
            (void)read_line(&pp, &pp.files[0]);
            pp.files[0].directive = 0;
            if (pp_write_text(&pp, &rest, 0) != 0 || rest.len != 7 ||
                memcmp(rest.data, "int x;\n", 7) != 0) {
                (void)printf("second pass %zu bytes: %.*s\n", rest.len, (int)rest.len,
                             rest.len ? rest.data : "");
                fail("declaration lost on second pass", -1);
            }
        }
        pp_release(&pp);
    } else {
        fail("pragma writer setup", -1);
    }
    /* The input-nesting limit of the three push functions gives a diagnostic. */
    for (way = 0; way < 3; way++) {
        int rc = 0;

        diag = fopen(diag_path, "w");
        if (diag == NULL || pp_init(&pp, PP_DEFAULT_MEMORY, diag) < 0) {
            fail("interface check: setup", -1);
            break;
        }
        for (i = 0; i < PP_MAX_INCLUDE_DEPTH && rc == 0; i++)
            rc = pp_push_buffer(&pp, "x", "", "x\n", 2, 0);
        if (rc == 0) {
            if (way == 0)
                rc = pp_push_file(&pp, "x");
            else if (way == 1)
                rc = pp_push_buffer(&pp, "x", "", "x\n", 2, 0);
            else
                rc = pp_push_command_line(&pp, "#define A\n", 10);
        }
        i = (unsigned)pp.errors;
        pp_release(&pp);
        (void)fclose(diag);
        if (read_all(diag_path, r->diag, MAX_DIAG, &r->diag_len) < 0)
            r->diag_len = 0;
        r->diag[r->diag_len] = '\0';
        if (way == 2) /* reported under its own name */
            rc = rc == -1 && strstr(r->diag, "<command line>: input files nested too deeply") ? 0 : 1;
        else
            rc = rc == -1 && strcmp(r->diag, nested) == 0 ? 0 : 1;
        if (rc != 0 || i != 1) {
            (void)printf("%s: FAIL: interface check: push number %u (way %u) gives %u "
                         "errors: %s\n", NAME, PP_MAX_INCLUDE_DEPTH + 1, way, i, r->diag);
            failures++;
        }
    }

    /* The expansion limit: every expansion allocates at least a token and a hide-set
     * node, so it needs more than 256 MiB of arena; a 1 GiB arena reaches it. */
    src = malloc(4096);
    if (src == NULL) {
        free(r);
        return;
    }
    memcpy(src, "#define A0\n", 11);
    len = 11;
    for (i = 1; i <= 10; i++) {
        int n = snprintf(line, sizeof line, "#define A%u A%u A%u A%u A%u A%u\n", i, i - 1,
                         i - 1, i - 1, i - 1, i - 1);

        if (n > 0) {
            memcpy(src + len, line, (size_t)n);
            len += (size_t)n;
        }
    }
    memcpy(src + len, "A10\n", 4);
    len += 4;
    {
        struct job j;

        memset(&j, 0, sizeof j);
        j.name = "expansions.c";
        j.text = src;
        j.len = len;
        j.limit = BIG_MEMORY;
        j.predefined = 1;
        if (run_job(&j, r) == 0 &&
            (r->errors != 1 ||
             strcmp(r->diag, "expansions.c:12: error: more than 4000000 macro expansions\n") != 0)) {
            (void)printf("%s: FAIL: interface check: expansion limit: %d errors: %s\n", NAME,
                         r->errors, r->diag);
            failures++;
        }
        free(r->out);
    }
    free(src);
    free(r);
}

/* ------------------------------------------------------------ main */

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

static int usage(void)
{
    (void)fprintf(stderr, "usage: %s COUNT -wWORKDIR -xSLOPCC [-Idir]... FILE...\n", NAME);
    return 2;
}

int main(int argc, char **argv)
{
    long count = 0, i, accepted = 0, rejected = 0, repeats = 0, read_back = 0;
    long sampled = 0, sample_skipped = 0, hash_lines = 0, mutated_accepted = 0;
    struct result *r, *again;
    double slowest = 0.0, start_all = seconds();
    const char *p;
    char *buf;
    int a;

    if (argc < 3)
        return usage();
    for (p = argv[1]; *p >= '0' && *p <= '9' && count <= 10000000; p++)
        count = count * 10 + (*p - '0');
    if (*p != '\0' || p == argv[1] || count < 1 || count > 10000000) {
        (void)fprintf(stderr, "%s: bad count %s\n", NAME, argv[1]);
        return 2;
    }
    for (a = 2; a < argc; a++) {
        if (strncmp(argv[a], "-I", 2) == 0 && argv[a][2] != '\0') {
            if (ndirs == MAX_DIRS)
                return usage();
            dirs[ndirs++] = argv[a] + 2;
        } else if (strncmp(argv[a], "-w", 2) == 0 && argv[a][2] != '\0') {
            work_dir = argv[a] + 2;
        } else if (strncmp(argv[a], "-x", 2) == 0 && argv[a][2] != '\0') {
            slopcc_path = argv[a] + 2;
        } else {
            if (nfiles == MAX_FILES || read_file(argv[a], &files[nfiles]) < 0) {
                (void)fprintf(stderr, "%s: cannot use input %s\n", NAME, argv[a]);
                return 2;
            }
            nfiles++;
        }
    }
    if (nfiles == 0 || work_dir == NULL || slopcc_path == NULL)
        return usage();
    if (snprintf(diag_path, sizeof diag_path, "%s/diagnostics", work_dir) >=
        (int)sizeof diag_path)
        return usage();
    buf = malloc(MAX_INPUT);
    r = malloc(sizeof *r);
    again = malloc(sizeof *again);
    if (buf == NULL || r == NULL || again == NULL)
        return 1;

    check_interface();

    for (a = 0; a < nfiles; a++) {
        struct job j;

        memset(&j, 0, sizeof j);
        j.name = files[a].path;
        j.text = files[a].data;
        j.len = files[a].len;
        j.limit = PP_DEFAULT_MEMORY;
        j.use_dirs = 1;
        j.predefined = 1;
        if (run_job(&j, r) == 0 && (r->errors != 0 || r->out_len == 0)) {
            (void)printf("%s: FAIL: unmodified %s gives %d errors: %s\n", NAME, files[a].path,
                         r->errors, r->diag);
            failures++;
        }
        free(r->out);
    }

    for (i = 0; i < count; i++) {
        struct input *in = &files[(size_t)i % (size_t)nfiles];
        const char *name = i % 3 == 1 ? "fuzz.S" : "fuzz.c";
        struct job j;
        double t0, took;
        size_t len;

        if (i % 3 == 2) {
            mutate(buf, &len, in);
            name = in->path;
        } else {
            soup(buf, &len);
        }
        memset(&j, 0, sizeof j);
        j.name = name;
        j.text = buf;
        j.len = len;
        j.limit = FUZZ_MEMORY;
        j.use_dirs = 1;
        j.predefined = 1;
        t0 = seconds();
        if (run_job(&j, r) != 0)
            break;
        took = seconds() - t0;
        if (took > slowest)
            slowest = took;
        if (took > INPUT_BUDGET) {
            (void)printf("%s: FAIL: input %ld took %.1f s (budget %d s)\n", NAME, i, took,
                         INPUT_BUDGET);
            failures++;
        }
        check_diagnostics(r, i);
        if (r->errors == 0)
            accepted++;
        else
            rejected++;

        /* An accepted input's -E output reads back as the same tokens, except when
         * pp_write_text() reports a '#' it had to put first on a line (ppout.c). */
        if (r->errors == 0 && r->write_rc == 1)
            hash_lines++;
        if (r->errors == 0 && r->write_rc == 0 &&
            (i % 3 != 2 || mutated_accepted++ % READ_BACK_MUTATED == 0)) {
            struct job tj = j, bj;

            memset(&bj, 0, sizeof bj);
            bj.name = pp_is_assembly(name) ? "read-back.S" : "read-back.i";
            bj.text = r->out != NULL ? r->out : "";
            bj.len = r->out_len;
            bj.limit = FUZZ_MEMORY * 4;
            bj.tokens = 1;
            tj.tokens = 1;
            if (run_job(&tj, again) != 0)
                break;
            free(again->out);
            {
                uint64_t want = again->digest;
                unsigned long want_n = again->ntokens;
                int want_errors = again->errors;

                if (run_job(&bj, again) != 0)
                    break;
                free(again->out);
                read_back++;
                if (want_errors != 0 || again->errors != 0 || again->digest != want ||
                    again->ntokens != want_n) {
                    (void)printf("%s: FAIL: input %ld: -E output reads back as %lu tokens "
                                 "(%s), the input gives %lu: %s\n", NAME, i, again->ntokens,
                                 again->digest == want ? "same digest" : "different",
                                 want_n, again->diag);
                    failures++;
                }
            }
        }
        if (i % 97 == 0) {
            if (run_job(&j, again) != 0)
                break;
            repeats++;
            if (again->errors != r->errors || again->out_len != r->out_len ||
                (r->out_len != 0 && memcmp(again->out, r->out, r->out_len) != 0) ||
                again->diag_len != r->diag_len || memcmp(again->diag, r->diag, r->diag_len) != 0)
                fail("different result when run again", i);
            free(again->out);
        }
        free(r->out);
        if (i % SAMPLE_EVERY == 0) {
            if (compare_binary(buf, len, name, i))
                sampled++;
            else
                sample_skipped++;
        }
    }
    free(buf);
    if (failures != 0) {
        (void)printf("%s: FAIL (%d problems)\n", NAME, failures);
        return 1;
    }
    (void)printf("%s: PASS (interface checks; %d unmodified files without errors; %ld "
                 "generated inputs: %ld accepted, %ld rejected, every diagnostic located; "
                 "%ld outputs read back as the same tokens, %ld not (a '#' first on a "
                 "line, ppout.c); %ld repeated runs equal; %ld "
                 "inputs equal through %s, %ld skipped (8 MiB limit); slowest input %.2f s; "
                 "peak arena %lu bytes, limit %lu; %.0f s)\n",
                 NAME, nfiles, count, accepted, rejected, read_back, hash_lines, repeats,
                 sampled,
                 slopcc_path, sample_skipped, slowest, (unsigned long)peak,
                 (unsigned long)FUZZ_MEMORY, seconds() - start_all);
    return 0;
}
