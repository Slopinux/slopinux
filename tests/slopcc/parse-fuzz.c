/*
 * slopcc-parse-fuzz: generated inputs for the slopcc parser (Stage 8 #14b,
 * docs/slopcc/README.md §6 "Tests"). Built with UBSan traps; runs the preprocessor, the
 * parser and the tree dump in-process.
 *
 *   slopcc-parse-fuzz COUNT -wWORKDIR [-Idir]... FILE...
 *
 * Every FILE is first parsed unchanged (with the -I directories) and must give no
 * error and a tree dump. Then COUNT generated inputs are run, in turn:
 *
 *  - grammar-directed random programs: typedefs (also hidden and re-declared in inner
 *    scopes), structs, unions and enums with bit-fields and nested definitions,
 *    declarators with pointers, arrays and functions, functions with every kind of
 *    statement, expressions of every operator with casts, sizeof, compound literals,
 *    _Generic, initializers with designators, labels, the GCC attributes, builtins
 *    and asm, the thread features (_Thread_local, _Atomic, __atomic_*, file-scope
 *    asm); one in four is then damaged by deleting, repeating or inserting tokens;
 *  - token soup built from C fragments (keywords, punctuators, typedef names,
 *    constants of every kind, broken constants and literals, unbalanced brackets),
 *    and one in ten inputs a single recursive construct (each of the parser's, see
 *    docs/slopcc/README.md §5) repeated up to the input size, far past the nesting limit;
 *  - FILEs with one to eight random mutations (C fragments inserted, ranges deleted
 *    or duplicated, bytes changed, truncation);
 *  - well-formed standard C programs (valid_program): slopcc must accept each one,
 *    parser and semantic analysis (14c) both, and every fourth is saved under WORKDIR/gcc for `gcc -std=c17 -pedantic-errors`
 *    (tests/slopcc/fuzz_gcc_check.py), so that what slopcc accepts is checked too.
 *
 * Each run has a memory limit of 64 MiB. A crash or UBSan trap kills the program and
 * a hang is caught by the caller's timeout. For every input the program checks:
 *
 *  - cc_parse() fails exactly when errors were reported, and an accepted input is
 *    dumped without error;
 *  - every diagnostic line is `FILE:LINE: error: MESSAGE`, one per reported error
 *    (plus a "too many errors" line), so every rejection has a located diagnostic;
 *  - the arena never exceeds the limit and the input took less than INPUT_BUDGET s;
 *  - every 97th input gives the same tree and diagnostics when run again.
 *
 * The generator is deterministic (fixed seed).
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cc.h"

#define NAME "slopcc-parse-fuzz"
#define FUZZ_MEMORY ((size_t)64 * 1024 * 1024)
#define MAX_FILES 512
#define MAX_DIRS 16
#define MAX_INPUT 400000
#define MAX_DIAG 65536
#define MAX_PATH 4096
#define INPUT_BUDGET 30

struct input {
    const char *path;
    char *data;
    size_t len;
};

static struct input files[MAX_FILES];
static int nfiles;
static const char *dirs[MAX_DIRS];
static int ndirs;
static char diag_path[MAX_PATH];
static int failures;
static uint64_t rng = 0x9e3779b97f4a7c15ULL;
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
    (void)printf("%s: FAIL: input %ld: %s\n", NAME, input, what);
    failures++;
}

/* ------------------------------------------------------------- the output */

static char *gen;
static size_t gen_len;

static void emit(const char *s)
{
    size_t n = strlen(s);

    if (n > MAX_INPUT - gen_len)
        return;
    memcpy(gen + gen_len, s, n);
    gen_len += n;
}

static void emitf(const char *fmt, unsigned long v)
{
    char buf[64];
    int n = snprintf(buf, sizeof buf, fmt, v);

    if (n > 0 && (size_t)n < sizeof buf)
        emit(buf);
}

static const char *pick(const char *const *list, size_t n)
{
    return list[below(n)];
}

#define PICK(list) pick(list, sizeof list / sizeof list[0])

/* ------------------------------------------------- grammar-directed programs */

static const char *const base_types[] = {
    "int", "char", "unsigned", "long", "unsigned long long", "short", "signed char",
    "double", "float", "long double", "_Bool", "void *", "const char *", "T", "U",
    "struct S", "union V", "enum E", "unsigned __int128", "__builtin_va_list"
};
/* Names in expressions are declared by the prelude of program(); declarators do not
 * reuse the typedef names T and U at file scope (that hid them for the rest of the
 * input and made most programs fail); hiding is exercised in blocks instead. */
static const char *const names[] = { "a", "b", "c", "x", "y", "p", "s", "f", "g" };
static const char *const decl_names[] = { "a", "b", "c", "x", "y", "v", "w", "q", "r", "z" };
static const char *const binops[] = {
    "+", "-", "*", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=", "&", "^", "|",
    "&&", "||", ",", "=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", "&=", "^=", "|="
};
static const char *const unops[] = { "-", "+", "!", "~", "*", "&", "++", "--", "sizeof " };
static const char *const constants[] = {
    "0", "1", "42u", "0x7fffffffffffffff", "0777", "1.5", "0x1p-3", "2e10f", "'a'",
    "'\\n'", "L'x'", "\"s\"", "\"a\" \"b\"", "u8\"x\"", "L\"w\"", "1ull", "3.0L"
};

static void gen_type(unsigned depth);
static void gen_expr(unsigned depth);
static void gen_stmt(unsigned depth);

static void gen_abstract(unsigned depth)
{
    switch (below(6)) {
    case 0: emit(" *"); break;
    case 1: emit(" [4]"); break;
    case 2: emit(" (*)(int)"); break;
    case 3: emit(" *const *"); break;
    case 4:
        if (depth < 4) {
            emit(" (*)(");
            gen_type(depth + 1);
            emit(")");
        }
        break;
    default: break;
    }
}

static void gen_type(unsigned depth)
{
    emit(PICK(base_types));
    if (depth < 3)
        gen_abstract(depth);
}

/* an __atomic_* call (D-200) */
static void gen_atomic(unsigned depth)
{
    static const char *const order[] = { "0", "2", "3", "__ATOMIC_ACQ_REL" };
    static const char *const call[] = {
        "__atomic_load_n(&", "__atomic_store_n(&", "__atomic_exchange_n(&",
        "__atomic_add_fetch(&", "__atomic_sub_fetch(&", "__atomic_compare_exchange_n(&"
    };
    size_t which = below(sizeof call / sizeof call[0]);

    emit(call[which]);
    emit(PICK(names));
    if (which == 5)
        emit(", &a");
    if (which != 0) {
        emit(", ");
        if (depth > 6)
            emit("1");
        else
            gen_expr(depth + 2);
    }
    if (which == 5)
        emit(", 0, 2");
    emit(", ");
    emit(PICK(order));
    emit(")");
}

static void gen_primary(unsigned depth)
{
    switch (below(9)) {
    case 0: case 1: case 2: emit(PICK(names)); break;
    case 3: emit(PICK(constants)); break;
    case 4: emitf("%lu", (unsigned long)below(100000)); break;
    case 5:
        emit("(");
        gen_expr(depth + 1);
        emit(")");
        break;
    case 6:
        emit("_Generic(");
        gen_expr(depth + 1);
        emit(", int: 1, char *: 2, default: 3)");
        break;
    case 7:
        emit("(");
        gen_type(depth + 1);
        emit("){ ");
        gen_expr(depth + 1);
        emit(" }");
        break;
    default:
        switch (below(7)) {
        case 0: emit("__builtin_huge_vall()"); break;
        case 1: emit("__builtin_offsetof(struct S, m.n[1])"); break;
        case 2: emit("__builtin_va_arg(ap, int *)"); break;
        case 3: emit("__builtin_clzl(x)"); break;
        case 4: gen_atomic(depth); break;
        case 5: emit("__builtin_thread_pointer()"); break;
        default: emit("__builtin_add_overflow(a, b, &c)"); break;
        }
        break;
    }
}

static void gen_expr(unsigned depth)
{
    if (depth > 6) {
        gen_primary(depth);
        return;
    }
    switch (below(10)) {
    case 0: case 1:
        gen_expr(depth + 1);
        emit(" ");
        emit(PICK(binops));
        emit(" ");
        gen_expr(depth + 1);
        break;
    case 2:
        emit(PICK(unops));
        gen_expr(depth + 1);
        break;
    case 3:
        emit("(");
        gen_type(depth + 1);
        emit(")");
        gen_expr(depth + 1);
        break;
    case 4:
        emit("sizeof(");
        gen_type(depth + 1);
        emit(")");
        break;
    case 5:
        gen_expr(depth + 1);
        emit(" ? ");
        gen_expr(depth + 1);
        emit(" : ");
        gen_expr(depth + 1);
        break;
    case 6:
        gen_primary(depth + 1);
        switch (below(5)) {
        case 0: emit("[1]"); break;
        case 1: emit("(a, b)"); break;
        case 2: emit(".m"); break;
        case 3: emit("->next"); break;
        default: emit("++"); break;
        }
        break;
    default:
        gen_primary(depth + 1);
        break;
    }
}

static void gen_initializer(unsigned depth)
{
    if (depth > 3 || below(3) != 0) {
        gen_expr(depth + 2);
        return;
    }
    emit("{ ");
    switch (below(4)) {
    case 0: emit(".m = "); break;
    case 1: emit("[2] = "); break;
    case 2: emit(".m.n[1] = "); break;
    default: break;
    }
    gen_initializer(depth + 1);
    if (below(2)) {
        emit(", ");
        gen_initializer(depth + 1);
    }
    emit(below(2) ? ", }" : " }");
}

static void gen_declarator(unsigned depth)
{
    const char *const d[] = {
        "%s", "*%s", "%s[3]", "(*%s)(int, char *)", "*%s[2]", "(*%s)[4]",
        "*const %s", "%s[]", "(%s)", "(*(*%s)(void))(int)"
    };
    const char *n = PICK(decl_names);
    char buf[64];
    int k = snprintf(buf, sizeof buf, PICK(d), n);

    (void)depth;
    if (k > 0 && (size_t)k < sizeof buf)
        emit(buf);
}

/* a static assertion with its ';' (C17 6.7.10) */
static void gen_static_assert(unsigned depth)
{
    emit("_Static_assert(");
    gen_expr(depth);
    emit(", \"msg\");");
}

static void gen_declaration(unsigned depth, int file_scope)
{
    switch (below(10)) {
    case 0:
        emit("typedef ");
        gen_type(depth + 1);
        emit(" ");
        emit(below(2) ? "T" : "U");
        emit(";\n");
        return;
    case 1:
        emit(below(2) ? "struct { int m; unsigned n : 3; struct { int n[2]; } m2; } v;\n"
                      : "union { long l; struct S s; } w;\n");
        return;
    case 2:
        emit("enum { C, D = 2, F = C + D, };\n");
        return;
    case 3:
        gen_static_assert(depth + 3);
        emit("\n");
        return;
    case 4:
        if (file_scope) {
            emit("void h(int a, ...) __attribute__((noreturn, format(printf, 1, 2)));\n");
            return;
        }
        break;
    case 5:
        if (file_scope) {
            emit(below(2) ? "__asm__(\"nop\");\n" : "__asm__(\".balign 8\\n\" \"nop\");\n");
            return;
        }
        break;
    default:
        break;
    }
    if (below(4) == 0) {
        emit(below(2) ? "static " : "extern ");
        if (below(2))
            emit("_Thread_local ");
    }
    if (below(5) == 0)
        emit("const ");
    if (below(5) == 0)
        emit("_Atomic ");
    gen_type(depth + 1);
    emit(" ");
    gen_declarator(depth + 1);
    if (below(2)) {
        emit(" = ");
        gen_initializer(depth + 1);
    }
    if (below(3) == 0) {
        emit(", ");
        gen_declarator(depth + 1);
    }
    emit(";\n");
}

static void gen_block(unsigned depth)
{
    size_t n = below(5), i;

    emit("{\n");
    for (i = 0; i < n; i++) {
        if (below(3) == 0)
            gen_declaration(depth + 1, 0);
        else
            gen_stmt(depth + 1);
    }
    emit("}\n");
}

static void gen_stmt(unsigned depth)
{
    if (depth > 5) {
        emit(";\n");
        return;
    }
    switch (below(16)) {
    case 0: gen_block(depth); break;
    case 1:
        emit("if (");
        gen_expr(depth);
        emit(") ");
        gen_stmt(depth + 1);
        if (below(2)) {
            emit(" else ");
            gen_stmt(depth + 1);
        }
        break;
    case 2:
        emit("while (");
        gen_expr(depth);
        emit(") ");
        gen_stmt(depth + 1);
        break;
    case 3:
        emit("do ");
        gen_stmt(depth + 1);
        emit(" while (x);\n");
        break;
    case 4:
        if (below(3) == 0) {
            /* a static assertion as the for statement's declaration (6.8.5p3) */
            emit("for (");
            gen_static_assert(depth + 3);
            emit(below(2) ? " x; x--) " : ";) ");
        } else {
            emit(below(2) ? "for (int i = 0; i < 3; i++) " : "for (;;) ");
        }
        gen_stmt(depth + 1);
        break;
    case 5:
        emit("switch (x) { case 1: ");
        gen_stmt(depth + 1);
        emit(" default: break; }\n");
        break;
    case 6: emit("T: "); gen_stmt(depth + 1); break;
    case 7: emit("goto T;\n"); break;
    case 8: emit(below(2) ? "return;\n" : "return x;\n"); break;
    case 9: emit("break;\ncontinue;\n"); break;
    case 10: emit("__asm__ volatile(\"nop\" : \"=r\"(x) : \"r\"(y) : \"memory\");\n"); break;
    case 11: emit("__attribute__((fallthrough));\n"); break;
    case 12: emit("T * x;\n"); break;
    case 13: emit("{ int T; T = 1; }\n"); break;
    default:
        gen_expr(depth);
        emit(";\n");
        break;
    }
}

static void program(void)
{
    size_t n = 1 + below(6), i;

    gen_len = 0;
    emit("typedef int T;\ntypedef T *U;\nstruct S { int m; int n[2]; struct S *next; };\n"
         "int a, b, c, x, y, *p, f(int, int), g(int);\nstruct S s;\n"
         "__builtin_va_list ap;\nenum E { A, B };\nunion V { int i; };\n");
    for (i = 0; i < n; i++) {
        if (below(2)) {
            gen_declaration(0, 1);
        } else {
            emit(below(3) == 0 ? "static int f(int x, T y, __builtin_va_list ap)\n"
                               : "void g(int x, int y)\n");
            gen_block(1);
        }
    }
}

/* ------------------------------------------------------- token soup and damage */

static const char *const frags[] = {
    "int", "char", "long", "unsigned", "signed", "short", "void", "double", "_Bool",
    "struct", "union", "enum", "typedef", "static", "extern", "const", "volatile",
    "restrict", "inline", "_Noreturn", "_Alignas", "_Alignof", "_Static_assert",
    "_Generic", "_Thread_local", "_Atomic", "_Complex", "sizeof", "if", "else", "while",
    "do", "for", "switch", "case", "default", "break", "continue", "return", "goto",
    "__attribute__", "((", "))", "noreturn", "format", "__asm__", "__int128",
    "__builtin_va_list", "__builtin_va_arg", "__builtin_offsetof", "__builtin_nan",
    "__builtin_foo", "__func__", "__atomic_load_n", "__atomic_compare_exchange_n",
    "__builtin_trap", "T", "U", "x", "y", "f", "S", "(", ")", "(", ")", "[",
    "]", "{", "}", "{", "}", ";", ";", ",", ":", "?", "...", ".", "->", "*", "&", "+",
    "-", "!", "~", "/", "%", "<<", ">>", "<", ">", "==", "=", "+=", "&&", "||", "++",
    "--", "0", "1", "08", "0x", "1lul", "99999999999999999999", "1e", "0x1p", "1.5f",
    "'a'", "'ab'", "'\\q'", "L'\\xffffffff'", "u'\\U0001F600'", "\"s\"", "\"\\x100\"",
    "u\"a\" U\"b\"", "\"\\u00e9\"", "#pragma STDC FP_CONTRACT ON\n", "\n", " ", "@"
};

static void soup(void)
{
    size_t n = below(300), i;

    gen_len = 0;
    if (below(10) == 0) {
        /* deep nesting of one recursive construct, far past the nesting limit */
        const char *const open[] = {
            "(", "{", "*", "- ", "(int)", "a[", "f(", "a ? b : ", "sizeof ", "sizeof(",
            "_Alignas(", "_Alignof(int[", "_Generic(", "(int){", "!", "~", "++", "& ",
            "if (1) ", "while (1) ", "for (;;) ", "do ", "switch (1) ", "x = ",
            "__builtin_clzl(", "void (*)(", "struct { ", "sizeof(int[", "{ "
        };
        size_t which = below(sizeof open / sizeof open[0]);
        size_t depth = 100 + below((MAX_INPUT - 200) / strlen(open[which]) - 100);

        emit(below(2) ? "int x = " : "void f(void) ");
        for (i = 0; i < depth; i++)
            emit(open[which]);
        emit("1");
        return;
    }
    for (i = 0; i < n; i++) {
        emit(PICK(frags));
        emit(below(3) == 0 ? "\n" : " ");
    }
}

/* Deletes, repeats or inserts whole tokens of the generated program. */
static void damage(void)
{
    size_t rounds = 1 + below(3), k;

    for (k = 0; k < rounds && gen_len != 0; k++) {
        size_t at = below(gen_len), n = 1 + below(12);

        switch (below(3)) {
        case 0:
            if (n > gen_len - at)
                n = gen_len - at;
            memmove(gen + at, gen + at + n, gen_len - at - n);
            gen_len -= n;
            break;
        case 1:
            if (n > gen_len - at)
                n = gen_len - at;
            if (n <= MAX_INPUT - gen_len) {
                memmove(gen + at + n, gen + at, gen_len - at);
                gen_len += n;
            }
            break;
        default: {
            const char *f = PICK(frags);
            size_t m = strlen(f);

            if (m <= MAX_INPUT - gen_len) {
                memmove(gen + at + m, gen + at, gen_len - at);
                memcpy(gen + at, f, m);
                gen_len += m;
            }
            break;
        }
        }
    }
}

static void mutate(const struct input *in)
{
    size_t rounds = 1 + below(8), k;

    gen_len = in->len < MAX_INPUT ? in->len : MAX_INPUT;
    memcpy(gen, in->data, gen_len);
    for (k = 0; k < rounds; k++) {
        size_t at = below(gen_len + 1), n = 1 + below(64);

        switch (below(5)) {
        case 0:
            if (at < gen_len)
                gen[at] = (char)next_rand();
            break;
        case 1:
            if (n > gen_len - at)
                n = gen_len - at;
            memmove(gen + at, gen + at + n, gen_len - at - n);
            gen_len -= n;
            break;
        case 2:
            if (n > gen_len - at)
                n = gen_len - at;
            if (n <= MAX_INPUT - gen_len) {
                memmove(gen + at + n, gen + at, gen_len - at);
                gen_len += n;
            }
            break;
        case 3: {
            const char *f = PICK(frags);
            size_t m = strlen(f);

            if (m <= MAX_INPUT - gen_len) {
                memmove(gen + at + m, gen + at, gen_len - at);
                memcpy(gen + at, f, m);
                gen_len += m;
            }
            break;
        }
        default:
            gen_len = at;
            break;
        }
    }
}

/* ------------------------------------------------------------- one run */

struct result {
    int errors;
    int parse_errors;
    int sema_rc; /* semantic analysis of a well-formed program: 0, or -1 if rejected */
    int parse_rc;
    int dump_rc;
    uint64_t digest;
    char diag[MAX_DIAG + 1];
    size_t diag_len;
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

static int read_diag(char *buf, size_t cap, size_t *len)
{
    int fd = open(diag_path, O_RDONLY | O_CLOEXEC);

    *len = 0;
    if (fd < 0)
        return -1;
    for (;;) {
        ssize_t n = read(fd, buf + *len, cap - *len);

        if (n < 0) {
            (void)close(fd);
            return -1;
        }
        if (n == 0 || (*len += (size_t)n) == cap)
            break;
    }
    (void)close(fd);
    return 0;
}

/* Parses (and with `analyse` also analyses, 14c) one input. */
static int run_one(const char *name, const char *text, size_t len, int analyse,
                   struct result *r)
{
    struct cc_buf out = { NULL, 0, 0 };
    struct parser parser;
    char dir[MAX_PATH];
    struct pp pp;
    FILE *diag;
    size_t i;
    int k;

    memset(r, 0, sizeof *r);
    r->parse_rc = r->dump_rc = -2;
    diag = fopen(diag_path, "w");
    if (diag == NULL) {
        fail("cannot create the diagnostics file", -1);
        return -1;
    }
    if (pp_init(&pp, FUZZ_MEMORY, diag) == 0) {
        int ok = 1;

        for (k = 0; ok && k < ndirs; k++)
            ok = pp_add_include_dir(&pp, dirs[k]) == 0;
        if (ok && pp_push_buffer(&pp, name, dir_of(name, dir, sizeof dir), text, len, 0) == 0 &&
            pp_push_predefined(&pp) == 0) {
            r->parse_rc = cc_parse(&pp, &parser);
            if (r->parse_rc == 0)
                r->dump_rc = cc_dump(&parser, &out);
        }
        r->parse_errors = pp.errors;
        if (r->parse_rc == 0 && r->dump_rc == 0 && analyse) {
            struct sema *sema;

            r->sema_rc = cc_sema(&parser, &sema) < 0 || sema_errors(sema) ? -1 : 0;
        }
    }
    if (pp.arena.used > peak)
        peak = pp.arena.used;
    if (pp.arena.used > FUZZ_MEMORY)
        fail("the arena exceeded its limit", -1);
    r->errors = pp.errors;
    r->digest = 1469598103934665603ull;
    for (i = 0; i < out.len; i++) {
        r->digest ^= (unsigned char)out.data[i];
        r->digest *= 1099511628211ull;
    }
    pp_release(&pp);
    if (fclose(diag) != 0 || read_diag(r->diag, MAX_DIAG, &r->diag_len) < 0) {
        fail("cannot read the diagnostics file", -1);
        return -1;
    }
    r->diag[r->diag_len] = '\0';
    return 0;
}

/* 1 if `line` (len bytes) is `FILE:LINE: error: MESSAGE`. */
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

static void check_result(const struct result *r, long input)
{
    const char *s = r->diag, *end = r->diag + r->diag_len;
    int lines = 0;

    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        size_t len;

        if (nl == NULL) {
            fail("diagnostic without a new-line", input);
            return;
        }
        len = (size_t)(nl - s);
        if (nl + 1 == end && len >= 24 && memcmp(s, "slopcc: error: too many ", 24) == 0) {
            ;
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
    if ((r->parse_rc < 0) != (r->parse_errors != 0))
        fail("cc_parse result disagrees with the error count", input);
    if (r->errors == 0 && r->dump_rc != 0)
        fail("an accepted input was not dumped", input);
}

static double seconds(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}


/* ------------------------------------------- standard C programs for GCC to check */

/*
 * Well-formed standard C17 (no GCC extensions): typedef names hidden and redeclared in
 * inner blocks, _Atomic and _Thread_local objects read and assigned, every statement
 * kind, labels, int expressions over declared lvalues.
 * slopcc must accept every one (parser and semantic analysis), and every SAVE_EVERY-th
 * is written to WORKDIR/gcc for tests/slopcc/fuzz_gcc_check.py, which requires `gcc
 * -std=c17 -pedantic-errors` to accept it too, so that a wrong acceptance by slopcc is
 * found.
 */
#define SAVE_EVERY 4
#define MAX_VARS 64

static const char *vars[MAX_VARS];
static unsigned nvars, label_no;
static int t_hidden; /* T names a variable here, not the typedef */
static char var_names[MAX_VARS][16];

static void v_expr(unsigned depth);

/* An int lvalue; an atomic one only if `atomic`: semantic analysis refuses a compound
 * assignment to it (D-200). */
static void v_lvalue(int atomic)
{
    static const char *const globals[] = { "ga", "gb", "garr[1]", "gs.m", "gs.n[0]", "*gp",
                                          "gtl", "gat", "gsa.state" };
    size_t n = sizeof globals / sizeof globals[0];

    if (nvars != 0 && below(2))
        emit(vars[below(nvars)]);
    else
        emit(globals[below(atomic ? n : n - 2)]);
}

static void v_expr(unsigned depth)
{
    static const char *const ops[] = {
        " + ", " - ", " * ", " & ", " | ", " ^ ", " < ", " > ", " <= ", " >= ", " == ",
        " != ", " && ", " || "
    };

    if (depth > 4) {
        if (below(2))
            v_lvalue(1);
        else
            emitf("%lu", (unsigned long)below(1000));
        return;
    }
    switch (below(16)) {
    case 0: case 1:
        v_expr(depth + 1);
        emit(PICK(ops));
        v_expr(depth + 1);
        break;
    case 2: emit("-("); v_expr(depth + 1); emit(")"); break; /* never "--" */
    case 3: emit("!"); v_expr(depth + 1); break;
    case 4: emit("(int)("); v_expr(depth + 1); emit(")"); break;
    case 5:
        emit(t_hidden ? "(int)(" : "(T)(");
        v_expr(depth + 1);
        emit(") / 3");
        break;
    case 6: emit("("); v_expr(depth + 1); emit(" ? "); v_expr(depth + 1); emit(" : ");
        v_expr(depth + 1); emit(")"); break;
    case 7: emit("gf("); v_expr(depth + 1); emit(", "); v_expr(depth + 1); emit(")"); break;
    case 8: emit("garr[("); v_expr(depth + 1); emit(") & 3]"); break;
    case 9: emit("(int)sizeof ("); v_expr(depth + 1); emit(")"); break;
    case 10: emit("_Generic(("); v_expr(depth + 1); emit("), int: 1, default: 2)"); break;
    case 11: emit("(int){ "); v_expr(depth + 1); emit(" }"); break;
    case 12: emit("(EA + EC)"); break;
    case 13: emit(t_hidden ? "(int)_Alignof(int)" : "(int)_Alignof(T)"); break;
    case 14: emit("("); v_lvalue(1); emit(" = "); v_expr(depth + 1); emit(")"); break;
    default: emit("(("); v_expr(depth + 1); emit("), "); v_expr(depth + 1); emit(")"); break;
    }
}

static void v_declare(const char *type)
{
    char *name;

    if (nvars == MAX_VARS)
        return;
    name = var_names[nvars];
    (void)snprintf(name, sizeof var_names[0], "l%u", nvars);
    emit(type);
    emit(" ");
    emit(name);
    emit(" = ");
    v_expr(2);
    emit(";\n");
    vars[nvars++] = name;
}

static void v_stmt(unsigned depth);

static void v_block(unsigned depth)
{
    unsigned saved = nvars;
    size_t n = below(5), i;

    emit("{\n");
    for (i = 0; i < n; i++) {
        if (below(3) == 0)
            v_declare(below(2) ? "int" : "T");
        else
            v_stmt(depth + 1);
    }
    emit("}\n");
    nvars = saved;
}

static void v_stmt(unsigned depth)
{
    if (depth > 4) {
        v_lvalue(0);
        emit(" += 1;\n");
        return;
    }
    switch (below(13)) {
    case 0: v_block(depth); break;
    case 1:
        emit("if ("); v_expr(1); emit(") "); v_stmt(depth + 1);
        if (below(2)) { emit("else if ("); v_expr(1); emit(") "); v_stmt(depth + 1); }
        if (below(2)) { emit("else "); v_stmt(depth + 1); }
        break;
    case 2: emit("while ("); v_expr(1); emit(") { "); v_stmt(depth + 1); emit("break; }\n"); break;
    case 3: emit("do "); v_stmt(depth + 1); emit("while (0);\n"); break;
    case 4: emit("for (int i = 0; i < 3; i++) "); v_stmt(depth + 1); break;
    case 5:
        emit("switch ("); v_expr(1); emit(") { case 1: "); v_stmt(depth + 1);
        emit("break; case 2: case 3: "); v_stmt(depth + 1); emit("default: ; }\n");
        break;
    case 6:
        /* one statement: it may be the body of an if, a loop or a do */
        emitf("{ goto L%lu;\n", (unsigned long)label_no);
        emitf("L%lu: ", (unsigned long)label_no++);
        v_stmt(depth + 1);
        emit("}\n");
        break;
    case 7:
        /* the typedef name hidden, used as a variable, then a typedef again */
        emit("{ int T = ");
        t_hidden = 1; /* in scope from its declarator on: its initializer sees it */
        v_expr(2);
        t_hidden = 0;
        emit("; T = T * 2 + 1; (void)T; { typedef char T; T c = 0; (void)c; } }\n");
        break;
    case 8: emit("{ TP q = &ga; T *r = q; (void)r; }\n"); break;
    case 9: emit("(void)("); v_expr(1); emit(");\n"); break;
    case 10: emit("{ struct S t = { 1, { 2, 3 }, 0 }; t.m = "); v_expr(2); emit("; }\n"); break;
    default: {
        int compound = (int)below(2);

        v_lvalue(!compound);
        emit(compound ? " += " : " = ");
        v_expr(1);
        emit(";\n");
        break;
    }
    }
}

static void valid_program(void)
{
    size_t n = 1 + below(4), i;

    gen_len = 0;
    label_no = 0;
    emit("typedef int T;\ntypedef T *TP;\nstruct S { int m; int n[2]; struct S *next; };\n"
         "enum E { EA, EB = 2, EC };\nint ga, gb, garr[4], *gp = &ga;\nstruct S gs;\n"
         "static _Atomic int gat;\nstruct SA { int m; _Atomic enum E state; } gsa;\n"
         "static _Thread_local int gtl = 1;\n"
         "int gf(int u, int v) { return u + v; }\n");
    for (i = 0; i < n; i++) {
        nvars = 0;
        emitf("int f%lu(int x, int y)\n{\n", (unsigned long)i);
        vars[nvars++] = "x";
        vars[nvars++] = "y";
        v_stmt(1);
        v_stmt(1);
        emit("return ");
        v_expr(1);
        emit(";\n}\n");
    }
}

static int save_program(const char *dir, long number)
{
    char path[MAX_PATH];
    FILE *f;

    if (snprintf(path, sizeof path, "%s/gcc/p%06ld.c", dir, number) >= (int)sizeof path)
        return -1;
    f = fopen(path, "w");
    if (f == NULL)
        return -1;
    if (fwrite(gen, 1, gen_len, f) != gen_len) {
        (void)fclose(f);
        return -1;
    }
    return fclose(f) == 0 ? 0 : -1;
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
    return n < 0 || (size_t)n != in->len ? -1 : 0;
}

static struct result first, again;

int main(int argc, char **argv)
{
    long count = 0, i, accepted = 0, rejected = 0, repeats = 0, valid = 0, saved = 0;
    const char *p, *work = NULL;
    int a;

    if (argc < 3) {
        (void)fprintf(stderr, "usage: %s COUNT -wWORKDIR [-Idir]... FILE...\n", NAME);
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
        } else if (strncmp(argv[a], "-w", 2) == 0 && argv[a][2] != '\0') {
            work = argv[a] + 2;
        } else {
            if (nfiles == MAX_FILES || read_file(argv[a], &files[nfiles]) < 0) {
                (void)fprintf(stderr, "%s: cannot use input %s\n", NAME, argv[a]);
                return 2;
            }
            nfiles++;
        }
    }
    if (nfiles == 0 || work == NULL)
        return 2;
    if (snprintf(diag_path, sizeof diag_path, "%s/diagnostics", work) >= (int)sizeof diag_path)
        return 2;
    gen = malloc(MAX_INPUT);
    if (gen == NULL)
        return 1;

    for (a = 0; a < nfiles; a++) {
        if (run_one(files[a].path, files[a].data, files[a].len, 0, &first) < 0)
            return 1;
        if (first.errors != 0 || first.dump_rc != 0) {
            (void)printf("%s: FAIL: unmodified %s gives %d errors:\n%s", NAME, files[a].path,
                         first.errors, first.diag);
            failures++;
        }
    }

    for (i = 0; i < count; i++) {
        struct input *in = &files[(size_t)i % (size_t)nfiles];
        const char *name = "fuzz.c";
        double start;

        switch (i % 4) {
        case 0:
            program();
            if (below(4) == 0)
                damage();
            break;
        case 1:
            soup();
            break;
        case 3:
            valid_program();
            break;
        default:
            mutate(in);
            name = in->path;
            break;
        }
        start = seconds();
        if (run_one(name, gen, gen_len, i % 4 == 3, &first) < 0)
            return 1;
        if (seconds() - start > INPUT_BUDGET)
            fail("took longer than the time budget", i);
        check_result(&first, i);
        if (first.errors == 0)
            accepted++;
        else
            rejected++;
        if (i % 4 == 3) {
            if (first.errors != 0 || first.sema_rc != 0) {
                (void)printf("%s: FAIL: input %ld: a standard C program was rejected:\n%s"
                             "%.*s\n", NAME, i, first.diag, (int)gen_len, gen);
                failures++;
            } else if (valid++ % SAVE_EVERY == 0) {
                if (save_program(work, i) < 0) {
                    fail("cannot save a program for the GCC check", i);
                    return 1;
                }
                saved++;
            }
        }
        if (i % 97 == 0) {
            repeats++;
            if (run_one(name, gen, gen_len, i % 4 == 3, &again) < 0)
                return 1;
            if (again.errors != first.errors || again.digest != first.digest ||
                again.diag_len != first.diag_len ||
                memcmp(again.diag, first.diag, first.diag_len) != 0)
                fail("a different result when run again", i);
        }
    }
    free(gen);
    if (failures != 0) {
        (void)printf("%s: FAIL (%d problems)\n", NAME, failures);
        return 1;
    }
    (void)printf("%s: PASS (%d unmodified files parsed; %ld generated inputs: %ld accepted, "
                 "%ld rejected with located diagnostics; %ld standard C programs all "
                 "accepted by the parser and the semantic analysis, %ld saved for the GCC check; %ld repeated runs equal; peak "
                 "arena %lu bytes, limit %lu)\n",
                 NAME, nfiles, count, accepted, rejected, valid, saved, repeats,
                 (unsigned long)peak, (unsigned long)FUZZ_MEMORY);
    return 0;
}
