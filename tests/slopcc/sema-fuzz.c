/*
 * slopcc-sema-fuzz: generated inputs for slopcc's semantic analysis (Stage 8 #14c,
 * docs/slopcc/README.md §6 "Tests", D-113). Built with UBSan traps; runs the preprocessor,
 * the parser, semantic analysis and the --dump-types text in-process.
 *
 *   slopcc-sema-fuzz COUNT -wWORKDIR [-Idir]... FILE...
 *
 * Every FILE is first analysed unchanged (with the -I directories) and must give no
 * error and a dump. Then COUNT generated inputs are run, in turn:
 *
 *  - type-directed random programs: structs and unions with bit-fields of every width
 *    (also unnamed and zero-width), nested and anonymous members, flexible array
 *    members, _Alignas, packed and aligned; enums with explicit values (some out of
 *    range); objects with initializers (designators, brace elision, strings, unknown
 *    sizes, address constants), redeclarations, tentative definitions; static
 *    assertions and array sizes from random integer constant expressions (overflow,
 *    division by zero and shifts out of range included); functions whose statements
 *    use the declared names in expressions of every operator, casts, conditionals,
 *    assignments, calls, subscripts, members, compound literals, _Generic, the
 *    builtins and the thread features of D-200 (_Thread_local and _Atomic objects, the
 *    __atomic_* calls, file-scope asm), in switch statements (duplicate cases sometimes), loops, labels and
 *    gotos (undefined labels sometimes). About one choice in twelve is deliberately
 *    ill-typed, so both the accepting and the rejecting paths run;
 *  - FILEs with one to eight random mutations (C fragments inserted, ranges deleted
 *    or duplicated, bytes changed, truncation).
 *
 * Each run has a memory limit of 64 MiB. A crash or UBSan trap kills the program and
 * a hang is caught by the caller's timeout. For every input the program checks:
 *
 *  - parsing and analysis fail exactly when errors were reported, and an accepted
 *    input is dumped (--dump-types) without error;
 *  - every diagnostic line is `FILE:LINE: error: MESSAGE`, one per reported error
 *    (plus a "too many" line), so every rejection has a located diagnostic;
 *  - the arena never exceeds the limit and the input took less than INPUT_BUDGET s;
 *  - every 97th input gives the same dump and diagnostics when run again.
 *
 * Every SAVE_EVERY-th type-directed program is saved under WORKDIR/gcc as
 * pNNNNNN-acc.c or pNNNNNN-rej.c (with slopcc's diagnostics in pNNNNNN-rej.err), and
 * tests/slopcc/sema_fuzz_gcc_check.py compares each verdict with GCC's.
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

#define NAME "slopcc-sema-fuzz"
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
static uint64_t rng = 0x14c0ddba11ull;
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

static void emitu(unsigned long v)
{
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%lu", v);

    if (n > 0 && (size_t)n < sizeof buf)
        emit(buf);
}

static const char *pick(const char *const *list, size_t n)
{
    return list[below(n)];
}

#define PICK(list) pick(list, sizeof list / sizeof list[0])

/* Deliberately ill-typed about once in twelve choices, in every other program. */
static int clean;

static int wrong(void)
{
    return !clean && below(12) == 0;
}

/* ------------------------------------------------- type-directed programs */

/* The program's names, declared by gen_prelude() with these types. */
static const char *const int_names[] = {
    "gi", "gu", "gc", "guc", "gs", "gl", "gul", "gll", "gb", "ge", "gi128", "st.a",
    "st.bf", "st.u.x", "ps->a", "arr[1]", "m2[1][0]", "*pi", "li", "pa", "E1", "E2",
    "ga", "gal", "gae", "sa.s", "*pga", "gt", "gts",
    "sizeof(struct S)", "_Alignof(union U)"
};
static const char *const float_names[] = { "gf", "gd", "gld", "st.d", "ld" };
static const char *const ptr_names[] = { "pi", "pc", "pv", "ps", "arr", "&gi", "&st", "cs", "pp" };
static const char *const lvalues[] = {
    "gi", "gu", "gc", "gs", "gl", "gll", "gb", "gf", "gd", "st.a", "st.bf", "ps->d", "arr[0]",
    "*pi", "li", "ld", "pi", "pc", "ge"
};
static const char *const types[] = {
    "_Atomic int", "const _Atomic long", "_Atomic int *",
    "int", "unsigned", "char", "signed char", "unsigned char", "short", "unsigned short",
    "long", "unsigned long", "long long", "unsigned long long", "_Bool", "float", "double",
    "long double", "__int128", "unsigned __int128", "enum E", "T", "int *", "void *",
    "const char *", "struct S *", "struct S", "union U"
};
static const char *const int_types[] = {
    "int", "unsigned", "char", "unsigned char", "short", "long", "unsigned long long",
    "_Bool", "__int128", "unsigned __int128", "enum E", "T"
};
static const char *const int_consts[] = {
    "0", "1", "7", "-1", "255", "0x7fffffff", "2147483647", "0xffffffff", "1u", "1ul",
    "0x7fffffffffffffff", "18446744073709551615u", "'a'", "'\\377'", "L'w'", "31", "32",
    "63", "64", "127", "128", "K1", "K2", "sizeof(int)", "sizeof(struct S)", "(int)2.5",
    "(char)1e3", "(_Bool)0.5"
};
static const char *const binops[] = {
    "+", "-", "*", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=", "&", "^", "|",
    "&&", "||"
};
static const char *const unops[] = { "-", "~", "!", "+" };
static const char *const assignops[] = {
    "=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", "&=", "^=", "|="
};

/* For the __atomic_* builtins: objects and a pointer to an expected value of their type. */
static const struct { const char *object, *expected; } atomic_objects[] = {
    { "&gi", "&li" }, { "pi", "&gi" }, { "arr", "pi" }, { "&st.a", "arr" }, { "&gt", "&gi" },
    { "&li", "&gi" }, { "&gu", "&gu" }, { "&gc", "pc" }, { "&guc", "&guc" }, { "&gs", "&gs" },
    { "&gl", "&gl" }, { "&gul", "&gul" }, { "&gll", "&gll" }, { "&gv", "&gi" }, { "&sv.a", "&gi" }
};
static const char *const atomic_bad_objects[] = {
    "&gb", "&ge", "&ga", "&gd", "&gi128", "cs", "pv", "ps", "gi", "&gts", "&pi",
    "&gk"
};
static const char *const orders[] = {
    "0", "2", "3", "4", "5", "1", "6", "gi", "K1", "__ATOMIC_ACQUIRE"
};

static void gen_iexpr(unsigned depth);
static void gen_expr(unsigned depth);

/* An integer constant expression (sometimes with overflow or a bad shift). */
static void gen_const(unsigned depth)
{
    if (depth == 0 || below(3) == 0) {
        emit(PICK(int_consts));
        return;
    }
    switch (below(5)) {
    case 0:
        emit("(");
        emit(PICK(unops));
        gen_const(depth - 1);
        emit(")");
        break;
    case 1:
        emit("((");
        emit(PICK(int_types));
        emit(")");
        gen_const(depth - 1);
        emit(")");
        break;
    case 2:
        emit("(");
        gen_const(depth - 1);
        emit(" ? ");
        gen_const(depth - 1);
        emit(" : ");
        gen_const(depth - 1);
        emit(")");
        break;
    default:
        emit("(");
        gen_const(depth - 1);
        emit(" ");
        emit(PICK(binops));
        emit(" ");
        gen_const(depth - 1);
        emit(")");
        break;
    }
}

static void gen_ptr(unsigned depth)
{
    if (depth == 0 || below(2) == 0) {
        emit(PICK(ptr_names));
        return;
    }
    switch (below(4)) {
    case 0:
        emit("(");
        gen_ptr(depth - 1);
        emit(below(2) ? " + " : " - ");
        gen_iexpr(depth - 1);
        emit(")");
        break;
    case 1:
        emit("(");
        gen_iexpr(depth - 1);
        emit(" ? ");
        gen_ptr(depth - 1);
        emit(" : ");
        emit(below(2) ? "0" : "pi");
        emit(")");
        break;
    case 2:
        emit("((");
        emit(PICK(types));
        emit(")");
        gen_ptr(depth - 1);
        emit(")");
        break;
    default:
        emit("&");
        emit(PICK(lvalues));
        break;
    }
}

/* A memory order, valid for the operation unless wrong(). */
static void gen_order(const char *valid)
{
    emit(wrong() ? PICK(orders) : valid);
}

/* The object; the result is a pointer to an expected value for it. */
static const char *gen_atomic_object(void)
{
    unsigned i = below(sizeof atomic_objects / sizeof atomic_objects[0]);

    emit(wrong() ? PICK(atomic_bad_objects) : atomic_objects[i].object);
    return atomic_objects[i].expected;
}

/* An __atomic_* call with an integer result, or an assignment to an atomic object. */
static void gen_atomic(unsigned depth)
{
    const char *expected;

    switch (below(7)) {
    case 0:
        emit("__atomic_load_n(");
        gen_atomic_object();
        emit(", ");
        gen_order(below(2) ? "0" : "2");
        break;
    case 1:
        emit("__atomic_exchange_n(");
        gen_atomic_object();
        emit(", ");
        gen_expr(depth);
        emit(", ");
        gen_order(below(2) ? "2" : "3");
        break;
    case 2:
        emit("__atomic_compare_exchange_n(");
        expected = gen_atomic_object();
        emit(", ");
        emit(wrong() ? PICK(ptr_names) : expected);
        emit(", ");
        gen_iexpr(depth);
        emit(wrong() ? ", 1, " : ", 0, ");
        gen_order("2");
        emit(", ");
        gen_order(below(2) ? "0" : "2");
        break;
    case 3:
        emit(below(2) ? "__atomic_add_fetch(" : "__atomic_sub_fetch(");
        gen_atomic_object();
        emit(", ");
        gen_iexpr(depth);
        emit(", ");
        gen_order(below(2) ? "0" : "4");
        break;
    case 4:
        emit("(__atomic_store_n(");
        gen_atomic_object();
        emit(", ");
        gen_iexpr(depth);
        emit(", ");
        gen_order("3");
        emit("), 1");
        break;
    case 5:
        emit("(__atomic_load_n(&pi, 2) == __builtin_thread_pointer()");
        break;
    default: {
        static const char *const objects[] = { "ga", "gal", "gae", "sa.s", "*pga", "gt" };

        emit("(");
        emit(PICK(objects));
        emit(wrong() ? " += " : " = ");
        gen_iexpr(depth);
        break;
    }
    }
    emit(")");
}

/* An expression meant to have integer type. */
static void gen_iexpr(unsigned depth)
{
    if (depth == 0 || below(4) == 0) {
        emit(wrong() ? PICK(float_names) : PICK(int_names));
        return;
    }
    switch (below(11)) {
    case 10:
        gen_atomic(depth - 1);
        break;
    case 0:
        emit("(");
        emit(PICK(unops));
        gen_iexpr(depth - 1);
        emit(")");
        break;
    case 1:
        emit("((");
        emit(wrong() ? PICK(types) : PICK(int_types));
        emit(")");
        gen_expr(depth - 1);
        emit(")");
        break;
    case 2:
        emit("(");
        gen_iexpr(depth - 1);
        emit(" ? ");
        gen_iexpr(depth - 1);
        emit(" : ");
        gen_iexpr(depth - 1);
        emit(")");
        break;
    case 3:
        emit("(");
        emit(PICK(lvalues));
        emit(" ");
        emit(PICK(assignops));
        emit(" ");
        gen_expr(depth - 1);
        emit(")");
        break;
    case 4:
        emit("(");
        gen_ptr(depth - 1);
        emit(wrong() ? " + " : " - ");
        gen_ptr(depth - 1);
        emit(")");
        break;
    case 5:
        emit(below(2) ? "f(" : "g(");
        gen_iexpr(depth - 1);
        if (below(4) == 0) {
            emit(", ");
            gen_expr(depth - 1);
        }
        emit(")");
        break;
    case 6:
        emit("_Generic(");
        gen_expr(depth - 1);
        emit(", int: 1, double: 2, ");
        emit(below(2) ? "default: 3)" : "char *: 4)");
        break;
    case 7:
        if (below(2)) {
            emit("sizeof(");
            emit(below(2) ? "st.a" : "st.u.x");
        } else {
            emit("__builtin_offsetof(struct S, ");
            emit(below(2) ? "a" : "u.x");
        }
        emit(")");
        break;
    case 8:
        emit("arr[");
        gen_iexpr(depth - 1);
        emit("]");
        break;
    default:
        emit("(");
        gen_iexpr(depth - 1);
        emit(" ");
        emit(PICK(binops));
        emit(" ");
        gen_iexpr(depth - 1);
        emit(")");
        break;
    }
}

static void gen_expr(unsigned depth)
{
    switch (below(8)) {
    case 0:
        gen_ptr(depth);
        break;
    case 1:
        emit(PICK(float_names));
        break;
    case 2:
        emit("(struct S){ ");
        gen_iexpr(depth > 0 ? depth - 1 : 0);
        emit(", .d = 1.5 }");
        if (below(2))
            emit(".a");
        break;
    case 3:
        if (wrong()) {
            emit("st"); /* a struct where a scalar is expected */
            break;
        }
        emit("(gd * ");
        gen_iexpr(depth > 0 ? depth - 1 : 0);
        emit(")");
        break;
    default:
        gen_iexpr(depth);
        break;
    }
}

static void gen_member(unsigned *n, int union_ok)
{
    switch (below(7)) {
    case 0: {
        static const char *const bft[] = { "int", "unsigned", "_Bool", "signed int" };
        const char *t = PICK(bft);
        unsigned max = strcmp(t, "_Bool") == 0 ? 1 : 32;

        emit(wrong() ? "long" : t);
        if (below(5) == 0) {
            emit(" : "); /* unnamed */
        } else {
            emit(" m");
            emitu((*n)++);
            emit(" : ");
        }
        emitu(below(max + (wrong() ? 3 : 1)));
        emit(";");
        break;
    }
    case 1:
        if (union_ok) {
            emit(below(2) ? "union { int m" : "struct { char m");
            emitu((*n)++);
            emit("; long m");
            emitu((*n)++);
            emit("; };");
            break;
        }
        /* fall through */
    case 2:
        emit(below(6) == 0 ? "_Alignas(16) " : "");
        emit(PICK(types));
        emit(" m");
        emitu((*n)++);
        if (below(4) == 0) {
            emit("[");
            emitu(1 + below(4));
            emit("]");
        }
        if (below(8) == 0)
            emit(" __attribute__((packed))");
        if (below(8) == 0)
            emit(" __attribute__((aligned(8)))");
        emit(";");
        break;
    default:
        emit(PICK(int_types));
        emit(" m");
        emitu((*n)++);
        emit(";");
        break;
    }
}

static void gen_tags(void)
{
    unsigned k, n = 0, count = 1 + (unsigned)below(4);

    emit("struct S { int a; unsigned bf : 3; double d; union { int x; char y; } u; };\n");
    emit("union U { int i; double d; };\n");
    emit("enum K { K1 = 3, K2 = -2 };\n");
    emit("enum E { E1 = ");
    gen_const(2);
    emit(", E2, E3 = -4 };\n");
    for (k = 0; k < count; k++) {
        emit(below(3) == 0 ? "union R" : "struct R");
        emitu(k);
        emit(" { ");
        do {
            gen_member(&n, 1);
            emit(" ");
        } while (below(3) != 0);
        if (below(6) == 0)
            emit("char tail[];");
        emit(" }");
        if (below(8) == 0)
            emit(" __attribute__((packed))");
        emit(";\n");
    }
}

static void gen_prelude(void)
{
    emit("typedef int T;\n");
    gen_tags();
    emit("int gi; unsigned gu; char gc; unsigned char guc; short gs; long gl;\n"
         "unsigned long gul; long long gll; _Bool gb; enum E ge; __int128 gi128;\n"
         "float gf; double gd; long double gld; struct S st, *ps; int *pi; char *pc;\n"
         "void *pv; const char *cs = \"str\"; int arr[4]; int m2[2][3]; int **pp;\n"
         "int f(int); double g(int, ...);\n"
         "int li, pa; long double ld; /* hidden in f() by its own */\n"
         "_Atomic int ga; static _Atomic unsigned long gal = 1; _Atomic enum E gae;\n"
         "_Atomic int *pga; struct SA { int n; _Atomic short s; } sa = { .s = 2 };\n"
         "_Thread_local int gt; static _Thread_local _Atomic int gts = 3;\n"
         "volatile int gv; const int gk = 1; volatile struct S sv;\n");
}

static void gen_initializer(unsigned depth, int braced_ok)
{
    if (!braced_ok || below(4) != 0) {
        if (below(3) == 0)
            gen_const(3);
        else
            gen_expr(depth);
        return;
    }
    emit("{ ");
    if (below(3) == 0) {
        emit(below(2) ? ".a = " : "[1] = ");
        gen_const(2);
    } else {
        gen_initializer(depth > 0 ? depth - 1 : 0, depth > 0);
        if (below(2)) {
            emit(", ");
            gen_initializer(depth > 0 ? depth - 1 : 0, 0);
        }
    }
    emit(" }");
}

static void gen_global(unsigned k)
{
    switch (below(8)) {
    case 0:
        emit("_Static_assert(");
        gen_const(3);
        emit(", \"s\");\n");
        return;
    case 1:
        emit("char buf");
        emitu(k);
        emit("[");
        gen_const(3);
        emit("];\n");
        return;
    case 2:
        emit(below(3) == 0 ? "static _Thread_local " : "static ");
        break;
    case 3:
        emit(below(3) == 0 ? "extern _Thread_local " : "extern ");
        break;
    case 4:
        if (below(4) == 0) {
            emit(wrong() ? "__asm__(L\"nop\");\n" : "__asm__(\"nop\");\n");
            return;
        }
        break;
    default:
        break;
    }
    emit(PICK(types));
    emit(" v");
    emitu(k % 6);
    if (below(2)) {
        emit(" = ");
        gen_initializer(2, 1);
    }
    emit(";\n");
}

static void gen_stmt(unsigned depth, int in_switch);

static void gen_block(unsigned depth, int in_switch)
{
    unsigned k, n = 1 + (unsigned)below(4);

    emit("{\n");
    if (below(2)) {
        emit(PICK(types));
        emit(" l");
        emitu(below(3));
        if (below(2)) {
            emit(" = ");
            gen_initializer(1, 1);
        }
        emit(";\n");
    }
    for (k = 0; k < n; k++)
        gen_stmt(depth, in_switch);
    emit("}\n");
}

static void gen_stmt(unsigned depth, int in_switch)
{
    switch (depth == 0 ? 0 : below(11)) {
    case 0: case 1: case 2:
        gen_expr(3);
        emit(";\n");
        break;
    case 3:
        emit("if (");
        gen_expr(2);
        emit(") ");
        gen_stmt(depth - 1, in_switch);
        if (below(2)) {
            emit("else ");
            gen_stmt(depth - 1, in_switch);
        }
        break;
    case 4:
        emit("switch (");
        gen_expr(2);
        emit(") {\n");
        {
            unsigned k, n = 1 + (unsigned)below(4);

            for (k = 0; k < n; k++) {
                emit("case ");
                if (below(3) == 0)
                    gen_const(2);
                else
                    emitu(below(6));
                emit(":\n");
                gen_stmt(depth - 1, 1);
            }
            if (below(2))
                emit("default: break;\n");
        }
        emit("}\n");
        break;
    case 5: {
        int loop = (int)below(2);

        emit(loop ? "while (" : "for (int i = 0; ");
        gen_expr(2);
        emit(loop ? ") " : "; i++) ");
        gen_stmt(depth - 1, in_switch);
        break;
    }
    case 6:
        emit("do ");
        gen_block(depth - 1, in_switch);
        emit("while (");
        gen_expr(1);
        emit(");\n");
        break;
    case 7:
        /* L0-L2 are defined at the end of f(): a label here duplicates one, and a
         * goto to L3 has no label */
        if (below(2)) {
            emit("goto L");
            emitu(below(4));
            emit(";\n");
        } else {
            emit("L");
            emitu(below(4) + 2);
            emit(": ;\n");
        }
        break;
    case 8:
        emit(below(3) == 0 ? "continue;\n" : in_switch || below(2) ? "break;\n" : "return gi;\n");
        break;
    case 9:
        gen_block(depth - 1, in_switch);
        break;
    default:
        emit("return");
        if (below(4) != 0) {
            emit(" ");
            gen_expr(2);
        }
        emit(";\n");
        break;
    }
}

static void program(void)
{
    unsigned k, n = 2 + (unsigned)below(6);

    gen_len = 0;
    clean = (int)below(2);
    gen_prelude();
    for (k = 0; k < n; k++)
        gen_global(k);
    emit("int f(int pa)\n{\n    int li = pa;\n    long double ld = li;\n");
    for (k = 0; k < 1 + below(4); k++)
        gen_stmt(3, 0);
    emit("L0: L1: L2: return li;\n}\n");
    emit("double g(int n, ...)\n{\n    __builtin_va_list ap;\n    double r;\n"
         "    __builtin_va_start(ap, n);\n    r = __builtin_va_arg(ap, double);\n"
         "    __builtin_va_end(ap);\n    (void)__builtin_memcpy(&r, &n, sizeof n);\n"
         "    return r + __builtin_isnan(r) + __builtin_clz(n) + __builtin_ctzl(n);\n}\n");
}

/* ------------------------------------------------------------- mutations */

static const char *const frags[] = {
    " + ", " * ", "(", ")", "{", "}", ";", ",", " = ", " 0 ", " x ", "[", "]", ".", "->",
    " int ", " struct S ", " (void *)", " sizeof ", " : 3", " case 1: ", " goto L; ",
    " 2147483647 + 1 ", " 1 << 40 ", " (char)1e9 ", " const ", " static ", " extern ",
    " _Alignas(3) ", " __attribute__((packed)) ", " [-1] ", " = { [5] = 1 } ", " \"s\" ",
    " _Atomic ", " _Thread_local ", " __atomic_load_n(&x, 2) ", " __asm__(\"nop\"); ",
    " &", " *", " _Generic(1, int: 2) ", " (struct S){0} ", " return; ", " break; "
};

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
    int parse_rc;
    int sema_rc;
    int dump_rc;
    uint64_t digest;
    char diag[MAX_DIAG + 1];
    size_t diag_len;
};

static uint64_t digest;

static int sink(void *ctx, const char *data, size_t len)
{
    size_t i;

    (void)ctx;
    for (i = 0; i < len; i++) {
        digest ^= (unsigned char)data[i];
        digest *= 1099511628211ull;
    }
    return 0;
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

static int run_one(const char *name, const char *text, size_t len, struct result *r)
{
    struct cc_buf out = { NULL, 0, 0 };
    struct parser parser;
    struct sema *sema = NULL;
    char dir[MAX_PATH];
    struct pp pp;
    FILE *diag;
    int k;

    memset(r, 0, sizeof *r);
    r->parse_rc = r->sema_rc = r->dump_rc = -2;
    digest = 1469598103934665603ull;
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
            if (r->parse_rc == 0) {
                r->sema_rc = cc_sema(&parser, &sema);
                if (r->sema_rc == 0)
                    r->dump_rc = cc_dump_types(sema, &out, sink, NULL);
            }
        }
    }
    if (pp.arena.used > peak)
        peak = pp.arena.used;
    if (pp.arena.used > FUZZ_MEMORY)
        fail("the arena exceeded its limit", -1);
    r->errors = pp.errors;
    r->digest = digest;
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
    if (r->parse_rc == 0 && (r->sema_rc < 0) != (r->errors != 0))
        fail("cc_sema result disagrees with the error count", input);
    if (r->parse_rc < 0 && r->errors == 0)
        fail("cc_parse failed without an error", input);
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

#define SAVE_EVERY 4

/* Writes `len` bytes to WORKDIR/gcc/pNUMBER-VERDICT.EXT. 0, or -1. */
static int save(const char *dir, long number, const char *verdict, const char *ext,
                const char *data, size_t len)
{
    char path[MAX_PATH];
    FILE *f;

    if (snprintf(path, sizeof path, "%s/gcc/p%06ld-%s.%s", dir, number, verdict, ext) >=
        (int)sizeof path)
        return -1;
    f = fopen(path, "w");
    if (f == NULL)
        return -1;
    if (fwrite(data, 1, len, f) != len) {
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
    long count = 0, i, accepted = 0, rejected = 0, analysed = 0, repeats = 0, saved = 0;
    long programs = 0;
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
        if (run_one(files[a].path, files[a].data, files[a].len, &first) < 0)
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

        if (i % 3 != 2) {
            program();
        } else {
            mutate(in);
            name = in->path;
        }
        start = seconds();
        if (run_one(name, gen, gen_len, &first) < 0)
            return 1;
        if (seconds() - start > INPUT_BUDGET)
            fail("took longer than the time budget", i);
        check_result(&first, i);
        if (first.parse_rc == 0)
            analysed++;
        if (first.errors == 0)
            accepted++;
        else
            rejected++;
        if (i % 3 != 2 && programs++ % SAVE_EVERY == 0) {
            const char *v = first.errors == 0 ? "acc" : "rej";

            if (save(work, i, v, "c", gen, gen_len) < 0 ||
                (first.errors != 0 && save(work, i, v, "err", first.diag, first.diag_len) < 0)) {
                fail("cannot save a program for the GCC check", i);
                return 1;
            }
            saved++;
        }
        if (i % 97 == 0) {
            repeats++;
            if (run_one(name, gen, gen_len, &again) < 0)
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
    (void)printf("%s: PASS (%d unmodified files analysed; %ld generated inputs: %ld parsed "
                 "and analysed, %ld accepted, %ld rejected with located diagnostics; %ld "
                 "saved for the GCC check; %ld repeated runs equal; peak arena %lu bytes, "
                 "limit %lu)\n",
                 NAME, nfiles, count, analysed, accepted, rejected, saved, repeats,
                 (unsigned long)peak, (unsigned long)FUZZ_MEMORY);
    return 0;
}
