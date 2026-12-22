/*
 * slopas-fuzz: generated, mutated and garbage inputs for the assembler slopas (Stage 8
 * #14g, docs/slopcc/README.md §11). Built with UBSan traps; runs slopas in-process.
 *
 *   slopas-fuzz COUNT -wWORKDIR -xSLOPAS FILE...
 *
 * Every FILE (valid assembler input) is assembled unchanged and must give no error.
 * Then COUNT inputs are run, in turn:
 *
 *  - near-valid programs: lines built from the instruction table (as_rows: every
 *    mnemonic with random operands of every class, right or wrong), directives with
 *    random arguments, labels, numeric labels, jumps between them, alignment, section
 *    switches, data with symbols, .set chains, long runs of padding (relaxation);
 *  - token soup: random registers, numbers, punctuation, strings, expressions nested
 *    up to 100 deep, control and non-ASCII bytes, NUL bytes, over-long lines;
 *  - FILEs with one to eight random mutations (byte flips, deleted, duplicated and
 *    inserted ranges, inserted fragments, truncation).
 *
 * Each run has a memory limit of 64 MiB. A crash or UBSan trap kills the program and a
 * hang is caught by the caller's timeout. For every input the program checks:
 *
 *  - assembling succeeds exactly when no error was reported, and then the object is
 *    a well-formed ELF64 relocatable file (magic, class, type, the section header
 *    table at the end of the file, every section inside the file);
 *  - every diagnostic line is `FILE:LINE: error: MESSAGE` with LINE at least 1, or one
 *    of the two lines that stop assembly ("too many errors", "memory limit"); their
 *    number equals the error count, and an input with errors has at least one;
 *  - the input took less than INPUT_BUDGET seconds;
 *  - every 97th input gives the same object and diagnostics when run again;
 *  - every SAMPLE_EVERY-th input is also written to WORKDIR and assembled by the
 *    real slopas binary, which must give the same status, object and diagnostics
 *    (inputs that only the 64 MiB limit rejects are skipped: the binary has 1 GiB).
 *
 * The generator is deterministic (fixed seed). At the end it prints how many inputs
 * were accepted and rejected and the largest arena use.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "as.h"
#include "astab.h"

#define NAME "slopas-fuzz"
#define FUZZ_MEMORY ((size_t)64 * 1024 * 1024)
#define MAX_FILES 256
#define MAX_INPUT 400000
#define MAX_DIAG 65536
#define MAX_PATH 4096
#define INPUT_BUDGET 20 /* seconds per input, emulated CPUs included */
#define SAMPLE_EVERY 40
#define REPEAT_EVERY 97

struct input {
    const char *path;
    char *data;
    size_t len;
};

struct result {
    int ok;             /* assembled without error */
    int errors;
    int stopped_by_memory;
    uint64_t digest;    /* of the object */
    size_t obj_len;
    char diag[MAX_DIAG + 1];
    size_t diag_len;
    size_t arena_used;
};

static struct input files[MAX_FILES];
static int nfiles;
static const char *work_dir;
static const char *slopas_path;
static char in_path[MAX_PATH], diag_path[MAX_PATH], obj_path[MAX_PATH], err_path[MAX_PATH];
static int failures;
static uint64_t rng = 0x9e3779b97f4a7c15ULL;
static size_t peak;
static char input[MAX_INPUT + 1024];
static struct result res1, res2;
static unsigned char filebuf[FUZZ_MEMORY];

static uint64_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static size_t below(size_t n)
{
    return n ? (size_t)(next_rand() % n) : 0;
}

static void fail(const char *what, long n)
{
    failures++;
    if (failures <= 20)
        (void)fprintf(stdout, "%s: FAIL: input %ld: %s\n", NAME, n, what);
}

static uint64_t hash_bytes(uint64_t h, const unsigned char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        h = (h ^ s[i]) * 1099511628211ull;
    return h;
}

/* ------------------------------------------------------------ generators */

static size_t len;

static void put(const char *s)
{
    size_t n = strlen(s);

    if (len + n < MAX_INPUT) {
        memcpy(input + len, s, n);
        len += n;
    }
}

static void putf(const char *fmt, long a, long b)
{
    char buf[256];

    (void)snprintf(buf, sizeof buf, fmt, a, b);
    put(buf);
}

static const char *const regs[] = {
    "%rax", "%rcx", "%rdx", "%rbx", "%rsp", "%rbp", "%rsi", "%rdi", "%r8", "%r9", "%r12",
    "%r13", "%r15", "%eax", "%ecx", "%esp", "%ebp", "%r8d", "%r13d", "%ax", "%cx", "%r9w",
    "%al", "%cl", "%ah", "%bh", "%spl", "%sil", "%dil", "%r8b", "%r15b", "%xmm0", "%xmm1",
    "%xmm8", "%xmm15", "%st", "%st(0)", "%st(1)", "%st(7)", "%rip", "%cs", "%fs", "%eip",
    "%st(8)", "%xmm16", "%r16", "%cr0",
};
#define NREGS (sizeof regs / sizeof regs[0])

static const char *const syms[] = {
    "f", "g", "ext", ".L1", ".L2", ".L3", ".LC0", "1b", "1f", "2b", "2f", ".", "w", "c",
    "x.y", "_z9", ".Lnone",
};
#define NSYMS (sizeof syms / sizeof syms[0])

static void number(void)
{
    static const long special[] = {
        0, 1, -1, 127, 128, -128, -129, 255, 256, 32767, 32768, -32769, 65535, 65536,
        2147483647, -2147483648L, 4294967295L, 4294967296L,
    };

    switch (below(6)) {
    case 0:
        put("0x7fffffffffffffff");
        break;
    case 1:
        put("-9223372036854775808");
        break;
    case 2:
        putf("%ld", (long)(next_rand() >> below(64)), 0);
        break;
    default:
        putf("%ld", special[below(sizeof special / sizeof special[0])], 0);
        break;
    }
}

static void expr(int depth)
{
    static const char *const ops[] = { "+", "-", "*", "/", "%", "<<", ">>", "|", "&", "^" };

    if (depth > 3 || below(3) == 0) {
        if (below(2))
            number();
        else
            put(syms[below(NSYMS)]);
        return;
    }
    if (below(4) == 0) {
        put(below(2) ? "-" : "~");
        expr(depth + 1);
        return;
    }
    if (below(3) == 0) {
        put("(");
        expr(depth + 1);
        put(")");
        return;
    }
    expr(depth + 1);
    put(ops[below(sizeof ops / sizeof ops[0])]);
    expr(depth + 1);
}

/* A symbol with a relocation operator, supported or not. */
static void tls_symbol(void)
{
    static const char *const ops[] = {
        "@tpoff", "@tpoff", "@tpoff", "@gottpoff", "@dtpoff", "@tlsgd", "@TPOFF", "@",
    };

    put(below(3) ? "tv" : syms[below(NSYMS)]);
    put(ops[below(sizeof ops / sizeof ops[0])]);
    if (below(4) == 0)
        put(below(2) ? "+8" : "-x");
}

static void memory_operand(void)
{
    static const char *const bases[] = {
        "%rax", "%rbx", "%rsp", "%rbp", "%r12", "%r13", "%r15", "%rip", "%eax", "%esp",
    };
    static const char *const scales[] = { "1", "2", "4", "8", "3", "0" };

    if (below(8) == 0)
        tls_symbol();
    else if (below(3))
        expr(2);
    put("(");
    if (below(6))
        put(bases[below(sizeof bases / sizeof bases[0])]);
    if (below(2)) {
        put(",");
        put(bases[below(sizeof bases / sizeof bases[0])]);
        if (below(2)) {
            put(",");
            put(scales[below(sizeof scales / sizeof scales[0])]);
        }
    }
    put(")");
}

static void operand(void)
{
    if (below(12) == 0) {
        if (below(6))
            put(below(8) ? "%fs:" : "%gs:");
        if (below(2))
            tls_symbol();
        else if (below(2))
            number();
        else
            memory_operand();
        return;
    }
    switch (below(6)) {
    case 0:
        put("$");
        if (below(10) == 0)
            tls_symbol();
        else
            expr(1);
        break;
    case 1:
    case 2:
        put(regs[below(NREGS)]);
        break;
    case 3:
        memory_operand();
        break;
    case 4:
        if (below(2))
            put("*");
        put(below(2) ? regs[below(NREGS)] : syms[below(NSYMS)]);
        break;
    default:
        expr(1);
        break;
    }
}

static void instruction(void)
{
    const struct as_row *r = &as_rows[below(as_nrows)];
    static const char *const sfx[] = { "", "b", "w", "l", "q", "e", "ne", "s" };
    int n, i;

    put("\t");
    if (below(20) == 0)
        put(below(2) ? "rep " : "lock ");
    put(r->name);
    if (r->sizes[0] != '\0' && below(4))
        put(sfx[below(sizeof sfx / sizeof sfx[0])]);
    /* mostly as many operands as the row has, sometimes one more or one fewer */
    n = 0;
    for (i = 0; r->ops[i]; i++)
        n += r->ops[i] == ',';
    n += r->ops[0] != '\0';
    if (below(8) == 0)
        n += below(2) ? 1 : -1;
    for (i = 0; i < n; i++) {
        put(i ? ", " : "\t");
        operand();
    }
    put("\n");
}

static void directive(void)
{
    static const char *const sections[] = {
        ".text", ".data", ".bss", ".section .rodata", ".section .rodata.str1.1,\"aMS\",@progbits,1",
        ".section .rodata.cst8,\"aM\",@progbits,8", ".section .text.unlikely,\"ax\",@progbits",
        ".section .note.GNU-stack,\"\",@progbits", ".section .bss.x,\"aw\",@nobits",
        ".section .x", ".section .y,\"wx\"", ".text 1",
        ".section .tdata,\"awT\",@progbits", ".section .tbss,\"awT\",@nobits",
        ".section .tbss", ".section .z,\"awT\"", ".pushsection .rodata",
        ".pushsection .tdata,\"awT\"", ".popsection", ".popsection",
    };
    static const char *const data[] = {
        ".byte", ".value", ".short", ".word", ".long", ".int", ".quad", ".uleb128", ".sleb128",
        ".zero", ".skip", ".space", ".fill",
    };
    static const char *const align[] = { ".p2align", ".align", ".balign" };
    static const char *const strs[] = {
        "\"abc\"", "\"\\n\\t\\0\\377\\x41\"", "\"unterminated", "\"\\q\"", "\"\\400\"",
        "\"a\", \"b\"", "\"\\xfff\"", "",
    };

    switch (below(12)) {
    case 0:
        put("\t");
        put(sections[below(sizeof sections / sizeof sections[0])]);
        break;
    case 1:
    case 2:
        put("\t");
        put(data[below(sizeof data / sizeof data[0])]);
        put("\t");
        if (below(12) == 0)
            tls_symbol();
        else
            expr(0);
        if (below(2)) {
            put(", ");
            expr(0);
        }
        break;
    case 3:
        put("\t");
        put(align[below(3)]);
        putf("\t%ld", (long)below(40), 0);
        if (below(3) == 0) {
            put(",");
            if (below(2))
                number();
            if (below(2)) {
                put(",");
                number();
            }
        }
        break;
    case 4:
        put(below(2) ? "\t.string\t" : below(2) ? "\t.ascii\t" : "\t.asciz\t");
        put(strs[below(sizeof strs / sizeof strs[0])]);
        break;
    case 5:
        put(below(3) ? "\t.globl\t" : below(2) ? "\t.weak\t" : "\t.local\t");
        put(syms[below(NSYMS)]);
        break;
    case 6:
        put("\t.type\t");
        put(syms[below(NSYMS)]);
        put(below(2) ? ", @function" : ", @object");
        break;
    case 7:
        put("\t.size\t");
        put(syms[below(NSYMS)]);
        put(", ");
        expr(0);
        break;
    case 8:
        put(below(2) ? "\t.set\t" : "\t.equ\t");
        put(syms[below(NSYMS)]);
        put(", ");
        expr(0);
        break;
    case 9:
        put("\t.comm\t");
        put(syms[below(NSYMS)]);
        putf(", %ld, %ld", (long)below(100), 1L << below(8));
        break;
    case 10:
        put(below(2) ? "\t.hidden\t" : "\t.protected\t");
        put(syms[below(NSYMS)]);
        break;
    default:
        put(below(2) ? "\t.ident\t\"x\"" : below(2) ? "\t.file\t\"a.c\"" : "\t.cfi_startproc");
        break;
    }
    put("\n");
}

static void program(void)
{
    /* half the programs are short, so that more of them assemble and reach layout */
    int lines = 1 + (int)below(below(2) ? 120 : 6), i;

    for (i = 0; i < lines; i++) {
        switch (below(10)) {
        case 0:
            put(syms[below(NSYMS)]);
            put(":\n");
            break;
        case 1:
            putf("%ld:\n", (long)below(4), 0);
            break;
        case 2:
            put(below(3) ? "\tjmp\t" : below(2) ? "\tjne\t" : "\tjbe\t");
            put(syms[below(NSYMS)]);
            put("\n");
            break;
        case 3:
            if (below(4) == 0)
                putf("\t.zero\t%ld\n", (long)below(300), 0);
            else
                directive();
            break;
        case 4:
        case 5:
            directive();
            break;
        default:
            instruction();
            break;
        }
    }
}

static void soup(void)
{
    static const char *const frags[] = {
        "\t", " ", ",", "(", ")", "$", "%", ":", "#", ";", "\n", "\"", "\\", "+", "-", "*",
        "/", "<<", ">>", "@PLT", "@GOTPCREL", "@tpoff", "@gottpoff", "%fs:", "lock", ".", "..", "1b", "0f", "\r", "\x01", "\x7f",
        "\xc3\xa9", "\xff", "movq", "addl", "jmp", ".quad", ".section", ".p2align", "rep",
    };
    int n = 1 + (int)below(400), i;

    for (i = 0; i < n; i++) {
        switch (below(10)) {
        case 0:
            put(regs[below(NREGS)]);
            break;
        case 1:
            number();
            break;
        case 2:
            put(as_rows[below(as_nrows)].name);
            break;
        case 3:
            if (below(40) == 0) {
                int d = 60 + (int)below(40), k;

                for (k = 0; k < d; k++)
                    put("(");
                put("1");
                for (k = 0; k < d; k++)
                    put(")");
            } else {
                expr(0);
            }
            break;
        case 4:
            if (below(50) == 0) {
                size_t k, m = 60000 + below(20000);

                for (k = 0; k < m && len < MAX_INPUT; k++)
                    input[len++] = 'a';
            } else if (below(20) == 0 && len < MAX_INPUT) {
                input[len++] = '\0';
            } else {
                put(syms[below(NSYMS)]);
            }
            break;
        default:
            put(frags[below(sizeof frags / sizeof frags[0])]);
            break;
        }
    }
}

static void mutate(const struct input *in)
{
    int k, n = 1 + (int)below(8);

    len = in->len < MAX_INPUT ? in->len : MAX_INPUT;
    memcpy(input, in->data, len);
    for (k = 0; k < n && len > 0; k++) {
        size_t at = below(len), m = 1 + below(len - at < 64 ? len - at : 64);

        switch (below(6)) {
        case 0:
            input[at] = (char)(input[at] ^ (1 << below(8)));
            break;
        case 1:
            memmove(input + at, input + at + m, len - at - m);
            len -= m;
            break;
        case 2:
            if (len + m < MAX_INPUT) {
                memmove(input + at + m, input + at, len - at);
                len += m;
            }
            break;
        case 3: {
            size_t save = len, tail = len - at;
            char tmp[256];

            len = 0;
            if (below(2))
                instruction();
            else
                directive();
            if (len > sizeof tmp)
                len = sizeof tmp;
            memcpy(tmp, input, len);
            m = len;
            len = save;
            if (len + m < MAX_INPUT) {
                memmove(input + at + m, input + at, tail);
                memcpy(input + at, tmp, m);
                len += m;
            }
            break;
        }
        case 4:
            len = at;
            break;
        default:
            input[at] = (char)below(256);
            break;
        }
    }
}

/* ------------------------------------------------------------ running */

static int read_all(const char *path, char *buf, size_t cap, size_t *got)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    *got = 0;
    if (fd < 0)
        return -1;
    for (;;) {
        ssize_t n = read(fd, buf + *got, cap - *got);

        if (n < 0) {
            (void)close(fd);
            return -1;
        }
        if (n == 0 || (*got += (size_t)n) == cap)
            break;
    }
    return close(fd);
}

static int write_file(const char *path, const void *data, size_t n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    size_t done = 0;

    if (fd < 0)
        return -1;
    while (done < n) {
        ssize_t w = write(fd, (const char *)data + done, n - done);

        if (w <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)w;
    }
    return close(fd);
}

static int elf_ok(const unsigned char *o, size_t n)
{
    uint64_t shoff;
    unsigned shnum, i;

    if (n < 64 || memcmp(o, "\177ELF", 4) != 0 || o[4] != 2 || o[5] != 1 || o[16] != 1 ||
        o[17] != 0 || o[18] != 62)
        return 0;
    memcpy(&shoff, o + 40, 8);
    shnum = (unsigned)(o[60] | o[61] << 8);
    if (shoff > n || shnum == 0 || shoff + (uint64_t)shnum * 64u != n)
        return 0;
    for (i = 1; i < shnum; i++) {
        const unsigned char *h = o + shoff + (uint64_t)i * 64u;
        uint64_t off, size;
        uint32_t type;

        memcpy(&type, h + 4, 4);
        memcpy(&off, h + 24, 8);
        memcpy(&size, h + 32, 8);
        if (type != 8 && (off > shoff || size > shoff - off))
            return 0;
    }
    return 1;
}

static void run(const char *text, size_t n, struct result *r, long num)
{
    struct as as;
    FILE *diag;
    unsigned char *obj = NULL;
    size_t objlen = 0;

    memset(r, 0, sizeof *r);
    diag = fopen(diag_path, "w");
    if (diag == NULL) {
        fail("cannot create the diagnostics file", num);
        return;
    }
    as_init(&as);
    as.arena.limit = FUZZ_MEMORY;
    as.diag = diag;
    if (as_assemble(&as, in_path, text, n) == 0 && !as.errors &&
        as_write_object(&as, &obj, &objlen) == 0 && !as.errors) {
        r->ok = 1;
        r->obj_len = objlen;
        r->digest = hash_bytes(1469598103934665603ull, obj, objlen);
        if (!elf_ok(obj, objlen))
            fail("the object is not a well-formed ELF64 relocatable file", num);
    }
    r->errors = as.errors;
    r->arena_used = as.arena.used;
    if (as.arena.used > peak)
        peak = as.arena.used;
    as_release(&as);
    if (fclose(diag) != 0 || read_all(diag_path, r->diag, MAX_DIAG, &r->diag_len) < 0) {
        fail("cannot read the diagnostics file", num);
        return;
    }
    r->diag[r->diag_len] = '\0';
    r->stopped_by_memory = strstr(r->diag, "slopas: error: memory limit of") != NULL;
}

/* `FILE:LINE: error: ` with LINE >= 1, or one of the two stop lines. */
static int line_kind(const char *line, size_t n)
{
    size_t pl = strlen(in_path), i;

    if (n >= 23 && memcmp(line, "slopas: error: too many", 23) == 0)
        return 2;
    if (n >= 30 && memcmp(line, "slopas: error: memory limit of", 30) == 0)
        return 1;
    if (n <= pl + 2 || memcmp(line, in_path, pl) != 0 || line[pl] != ':')
        return 0;
    i = pl + 1;
    if (line[i] < '1' || line[i] > '9')
        return 0;
    while (i < n && line[i] >= '0' && line[i] <= '9')
        i++;
    return n - i > 9 && memcmp(line + i, ": error: ", 9) == 0 ? 1 : 0;
}

static void check(const struct result *r, long num, double t)
{
    const char *p = r->diag, *end = r->diag + r->diag_len;
    int counted = 0;

    if (r->ok != (r->errors == 0))
        fail("success does not match the error count", num);
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t n = nl ? (size_t)(nl - p) : (size_t)(end - p);
        int k = line_kind(p, n);

        if (k == 0) {
            fail("a diagnostic is not located", num);
            (void)fprintf(stdout, "  %.*s\n", (int)(n > 200 ? 200 : n), p);
            break;
        }
        counted += k == 1;
        p += n + 1;
    }
    if (counted != r->errors)
        fail("the number of diagnostics differs from the error count", num);
    if (t > INPUT_BUDGET)
        fail("the input took too long", num);
}

/* Runs the slopas binary on the input: its exit status, -1 if it did not exit (a
 * signal), -2 if it could not be started or waited for. */
static int run_binary(void)
{
    char *argv[] = { (char *)slopas_path, (char *)"-o", obj_path, in_path, NULL };
    char *envp[] = { NULL };
    int status;
    pid_t pid;

    (void)unlink(obj_path);
    (void)fflush(stdout);
    pid = fork();
    if (pid < 0)
        return -2;
    if (pid == 0) {
        int e = open(err_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644), err;

        if (e < 0)
            _exit(126);
        err = dup2(e, 2);
        (void)close(e);
        if (err < 0)
            _exit(126);
        (void)execve(slopas_path, argv, envp);
        (void)close(err);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -2; /* only an interrupted wait is tried again */
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void compare_binary(const struct result *r, long num)
{
    static char err[MAX_DIAG + 1];
    size_t elen, olen;
    int st;

    if (r->stopped_by_memory)
        return;
    st = run_binary();
    if (st == -2) {
        fail("cannot start or wait for the slopas binary", num);
        return;
    }
    if (read_all(err_path, err, MAX_DIAG, &elen) < 0) {
        fail("cannot read the binary's diagnostics", num);
        return;
    }
    if (st != (r->ok ? 0 : 1) || elen != r->diag_len || memcmp(err, r->diag, elen) != 0) {
        fail("the slopas binary gives another status or other diagnostics", num);
        return;
    }
    if (r->ok) {
        if (read_all(obj_path, (char *)filebuf, sizeof filebuf, &olen) < 0 ||
            olen != r->obj_len || hash_bytes(1469598103934665603ull, filebuf, olen) != r->digest)
            fail("the slopas binary writes another object", num);
    } else if (access(obj_path, F_OK) == 0) {
        fail("the slopas binary left an object after errors", num);
    }
}

static double seconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int read_file(const char *path, struct input *in)
{
    size_t n;

    in->path = path;
    in->data = malloc(MAX_INPUT + 1);
    if (in->data == NULL || read_all(path, in->data, MAX_INPUT, &n) < 0)
        return -1;
    in->len = n;
    return 0;
}

static int usage(void)
{
    (void)fprintf(stderr, "usage: %s COUNT -wWORKDIR -xSLOPAS FILE...\n", NAME);
    return 2;
}

int main(int argc, char **argv)
{
    long count = 0, i, accepted = 0, rejected = 0, sampled = 0, repeated = 0;
    int a;
    const char *p;

    if (argc < 4 || argv[1][0] == '\0')
        return usage();
    for (p = argv[1]; *p != '\0'; p++) {
        if (*p < '0' || *p > '9' || count > 100000000)
            return usage();
        count = count * 10 + (*p - '0');
    }
    for (a = 2; a < argc; a++) {
        if (strncmp(argv[a], "-w", 2) == 0)
            work_dir = argv[a] + 2;
        else if (strncmp(argv[a], "-x", 2) == 0)
            slopas_path = argv[a] + 2;
        else if (nfiles < MAX_FILES && read_file(argv[a], &files[nfiles]) == 0)
            nfiles++;
        else
            return usage();
    }
    if (work_dir == NULL || slopas_path == NULL || nfiles == 0)
        return usage();
    if (snprintf(in_path, sizeof in_path, "%s/input.s", work_dir) >= (int)sizeof in_path ||
        snprintf(diag_path, sizeof diag_path, "%s/diagnostics", work_dir) >= (int)sizeof diag_path ||
        snprintf(obj_path, sizeof obj_path, "%s/input.o", work_dir) >= (int)sizeof obj_path ||
        snprintf(err_path, sizeof err_path, "%s/binary.err", work_dir) >= (int)sizeof err_path)
        return usage();
    for (a = 0; a < nfiles; a++) {
        run(files[a].data, files[a].len, &res1, -1);
        if (!res1.ok) {
            (void)fprintf(stdout, "%s: FAIL: %s does not assemble:\n%s", NAME, files[a].path,
                          res1.diag);
            failures++;
        }
    }
    for (i = 0; i < count; i++) {
        double t0;

        len = 0;
        switch (i % 3) {
        case 0:
            program();
            break;
        case 1:
            soup();
            break;
        default:
            mutate(&files[below((size_t)nfiles)]);
            break;
        }
        t0 = seconds();
        run(input, len, &res1, i);
        check(&res1, i, seconds() - t0);
        if (res1.ok)
            accepted++;
        else
            rejected++;
        if (i % REPEAT_EVERY == 0) {
            run(input, len, &res2, i);
            repeated++;
            if (res2.ok != res1.ok || res2.digest != res1.digest ||
                res2.diag_len != res1.diag_len || memcmp(res2.diag, res1.diag, res1.diag_len) != 0)
                fail("a second run gives another result", i);
        }
        if (i % SAMPLE_EVERY == 0) {
            if (write_file(in_path, input, len) < 0) {
                fail("cannot write the input file", i);
            } else {
                compare_binary(&res1, i);
                sampled++;
            }
        }
    }
    (void)fprintf(stdout, "%s: %d files, %ld inputs (%ld accepted, %ld rejected), %ld run "
                  "twice, %ld through the binary, peak arena %lu bytes of %lu\n", NAME, nfiles,
                  count, accepted, rejected, repeated, sampled, (unsigned long)peak,
                  (unsigned long)FUZZ_MEMORY);
    if (failures) {
        (void)fprintf(stdout, "%s: FAIL (%d)\n", NAME, failures);
        return 1;
    }
    (void)fprintf(stdout, "%s: PASS\n", NAME);
    return 0;
}
