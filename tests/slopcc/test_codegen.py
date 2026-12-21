#!/usr/bin/env python3
"""slopcc code generation cases (make slopcc-codegen-test; docs/slopcc/README.md §10).

On both builds (slopcc and slopcc-ubsan):

  tests/slopcc/codegen/NAME.c.in with NAME.ir
      `--dump-ir` must give exactly NAME.ir (checked by hand), and `-S` must give
      assembly that GNU as accepts;
  tests/slopcc/codegen/refused.cases
      `### NAME`, a program, `>>>`, and the exact diagnostics: what 14d does not do
      yet (README §10 "The border") gives `FILE:LINE: error: not supported
      yet: ...` with status 1, with -S and with --dump-ir; an existing output file is
      left as it was and none is created;

and generated cases: %al before calls without a prototype, the driver (-S writes BASE.s in the current directory, -o,
-S with --dump-ir, the output file equal to the input, an output that cannot
be written), -c (objects(): the object slopas makes of the -S output, with the slopas of
slopcc's own directory and no other; a missing, failing, killed or silent slopas), a frame larger than the limit, and the same output on every run.

Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.

SLOPCC_OPT (make slopcc-opt-suites, 14l, README §18) adds options such as -O1 to every
-S and --dump-ir run except the two that pin unoptimised output: the --dump-ir golden
files NAME.ir and the exact instruction text of choices() and al_counts(), which stay
-O0 tests; tests/slopcc/test_opt.py checks what of them must hold with -O1.
"""

import os
import re
import resource
import shlex
import shutil
import signal
import subprocess
import sys

import limits

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
# The driver cases run the compilers with cwd set to a scratch directory.
BUILD = os.path.abspath(os.path.join(ROOT, os.environ.get("BUILD", "build")))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.path.abspath(os.path.join(ROOT, os.environ.get("SLOPCC_TOOLS") or
                                         os.path.join(BUILD, "bin")))
BINARIES = [os.path.join(TOOLS_DIR, "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "codegen")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "codegen")
AS = os.environ.get("AS", "as")
READELF = os.environ.get("READELF", "readelf")
TIMEOUT = limits.limit("slopcc-codegen-test")
OPTS = shlex.split(os.environ.get("SLOPCC_OPT", ""))
OPTIMISED = [o for o in OPTS if o.startswith("-O")][-1:] not in ([], ["-O0"])
UMASK = os.umask(0o022)
os.umask(UMASK)

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-codegen-test: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    "))
    return ok


def run(argv, cwd=ROOT):
    p = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return (p.returncode, p.stdout.decode("utf-8", "replace"),
            p.stderr.decode("utf-8", "replace"))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8", newline="") as f:
        return f.read()


def write(path, data):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(data)


def assembles(asm, tag):
    obj = asm + ".o"
    rc, out, err = run([AS, "--64", "-o", obj, asm])
    check(rc == 0 and err == "", "%s: GNU as accepts the assembly" % tag, err)


def ir_cases(binary, d):
    names = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                   if n.endswith(".c.in"))
    for name in names:
        src = os.path.join(CASES, name + ".c.in")
        tag = "%s %s" % (os.path.basename(binary), name)
        want_path = os.path.join(CASES, name + ".ir")
        if not check(os.path.exists(os.path.join(ROOT, want_path)), tag, "no .ir file"):
            continue
        want = read(want_path)
        rc, out, err = run([binary, "--dump-ir", src])
        check(rc == 0 and err == "" and out == want, tag + " --dump-ir",
              "status %d\n--- stderr:\n%s--- stdout:\n%s--- expected:\n%s" % (rc, err, out, want))
        asm = os.path.join(d, name + ".s")
        rc, out, err = run([binary, "-S", *OPTS, "-o", asm, src])
        if check(rc == 0 and out == "" and err == "", tag + " -S", "status %d\n%s%s" % (rc, out, err)):
            assembles(asm, tag)
    return len(names)


def refused_cases():
    text = read(os.path.join(CASES, "refused.cases"))
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        if "\n>>>\n" not in "\n" + rest:
            raise SystemExit("slopcc-codegen-test: refused.cases: %s has no >>> line" % name)
        source, expected = ("\n" + rest).split("\n>>>\n", 1)
        out.append((name.strip(), source[1:] + ("\n" if source[1:] else ""), expected))
    return out


def refused(binary, d, cases):
    for name, source, expected in cases:
        path = os.path.join(d, name + ".c")
        write(path, source)
        want = expected.replace("FILE", path)
        tag = "%s refused %s" % (os.path.basename(binary), name)
        asm = os.path.join(d, name + ".s")
        write(asm, "old contents\n")
        rc, out, err = run([binary, "-S", *OPTS, "-o", asm, path])
        check(rc == 1 and out == "" and err == want and want != "", tag,
              "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))
        check(os.path.exists(os.path.join(ROOT, asm)) and read(asm) == "old contents\n",
              tag + ": a refusal leaves an existing output file as it was")
        fresh = os.path.join(d, name + ".new.s")
        rc, out, err = run([binary, "-S", *OPTS, "-o", fresh, path])
        check(rc == 1 and not os.path.lexists(os.path.join(ROOT, fresh)),
              tag + ": a refusal creates no output file")
        rc, out, err = run([binary, "--dump-ir", *OPTS, path])
        check(rc == 1 and out == "" and err == want, tag + " (--dump-ir)",
              "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, out[:500], err))


def generated(binary, d):
    b = os.path.basename(binary)

    def expect(tag, args, status, err=None, err_contains=None, out=None, cwd=ROOT):
        if "-S" in args or "--dump-ir" in args:
            args = OPTS + args
        rc, o, e = run([binary] + args, cwd=cwd)
        ok = rc == status
        if err is not None:
            ok = ok and e == err
        if err_contains is not None:
            ok = ok and err_contains in e
        if out is not None:
            ok = ok and o == out
        check(ok, "%s %s" % (b, tag), "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, o[:2000], e))
        return o

    src = os.path.join(d, "prog.c")
    write(src, "int f(int x) { return x + 1; }\n")
    abs_src = os.path.abspath(os.path.join(ROOT, src))

    # -S writes BASE.s in the current directory
    cwd = os.path.join(ROOT, d, "cwd")
    shutil.rmtree(cwd, ignore_errors=True)
    os.makedirs(cwd)
    expect("-S default output", ["-S", abs_src], 0, err="", out="", cwd=cwd)
    check(os.listdir(cwd) == ["prog.s"], "%s -S writes prog.s in the current directory" % b,
          " ".join(os.listdir(cwd)))
    text = read(os.path.join(cwd, "prog.s")) if os.path.exists(os.path.join(cwd, "prog.s")) else ""
    check(text.startswith("\t.text\n") and
          text.endswith("\t.section\t.note.GNU-stack,\"\",@progbits\n"),
          "%s -S output starts with .text and ends with the GNU-stack note" % b, text[:300])
    write(os.path.join(cwd, "two.c.in"), "int g;\n")
    expect("-S default output of NAME.c.in", ["-S", "two.c.in"], 0, err="", cwd=cwd)
    check(os.path.exists(os.path.join(cwd, "two.c.s")), "%s -S two.c.in writes two.c.s" % b)

    # the output goes to -o, the same text every time and from both builds
    a1 = os.path.join(d, "a1.s")
    a2 = os.path.join(d, "a2.s")
    expect("-S -o", ["-S", "-o", a1, src], 0, err="", out="")
    expect("-S -o again", ["-S", "-o", a2, src], 0, err="", out="")
    check(os.path.exists(os.path.join(ROOT, a1)) and read(a1) == read(a2) and read(a1) == text,
          "%s the same output on every run and in every directory" % b)
    ir = expect("--dump-ir to standard output", ["--dump-ir", src], 0, err="")
    check(ir.startswith("function f [global] params 1 "), "%s --dump-ir text" % b, ir[:200])

    expect("-S with --dump-ir", ["-S", "--dump-ir", src], 2, err_contains="slopcc: ")
    # only -E reads assembly source, even where the file would also compile as C (D-214);
    # nothing is written, also not to the default output
    write(os.path.join(cwd, "ok.S"), "int v;\n")
    before = os.listdir(cwd)
    for args in (["-S"], ["-S", "-o", "out.s"], ["--dump-ir"]):
        expect("%s of a .S file" % " ".join(args), args + ["ok.S"], 2, out="",
               err_contains="slopcc: only -E reads assembly source (.S): ok.S\n", cwd=cwd)
    check(sorted(os.listdir(cwd)) == sorted(before), "%s no output from a .S file" % b,
          " ".join(os.listdir(cwd)))
    expect("-o is the input", ["-S", "-o", src, src], 2,
           err_contains="slopcc: the output file is the input file: %s\n" % src)
    same = os.path.join(d, "same.s")
    write(same, "int f(void) { return 0; }\n")
    expect("default output is the input", ["-S", "same.s"], 2,
           err_contains="slopcc: the output file is the input file: same.s\n", cwd=os.path.join(ROOT, d))
    expect("default output is the input by another name", ["-S", os.path.abspath(same)], 2,
           err_contains="slopcc: the output file is the input file: same.s\n", cwd=os.path.join(ROOT, d))
    expect("-o names the input by another name", ["-E", "-o", "./same.s", "same.s"], 2,
           err_contains="slopcc: the output file is the input file: ./same.s\n", cwd=os.path.join(ROOT, d))
    check(read(same) == "int f(void) { return 0; }\n", "%s the input is not overwritten" % b)
    if os.path.exists("/dev/full"):
        expect("output that cannot be written", ["-S", "-o", "/dev/full", src], 1,
               err_contains="slopcc: cannot write /dev/full: ")
    expect("output in a missing directory", ["-S", "-o", os.path.join(d, "no", "x.s"), src], 1,
           err_contains="slopcc: cannot create ")

    # an address constant converted to _Bool is 1 (6.3.1.2), also where GCC cannot fold
    # it ("not computable at load time"); run/initializers.c.in has the forms GCC takes
    bsrc = os.path.join(d, "boolptr.c")
    bout = os.path.join(d, "boolptr.s")
    write(bsrc, "int w[4];\n_Bool b = &w[2];\n_Bool c = (char *)w + 3;\n_Bool e = \"abc\";\n"
                "struct S { int i; _Bool m; } s = { 1, &w[1] };\n")
    expect("address constants converted to _Bool", ["-S", "-o", bout, bsrc], 0, err="", out="")
    btext = read(bout) if os.path.exists(os.path.join(ROOT, bout)) else ""
    check(re.search(r"^b:\n\t\.size\tb, 1\n\t\.byte\t1\n", btext, re.M) is not None and
          re.search(r"^c:\n\t\.size\tc, 1\n\t\.byte\t1\n", btext, re.M) is not None and
          re.search(r"^e:\n\t\.size\te, 1\n\t\.byte\t1\n", btext, re.M) is not None and
          re.search(r"^s:\n\t\.size\ts, 8\n\t\.byte\t1,0,0,0\n\t\.byte\t1\n", btext, re.M)
          is not None,
          "%s address constants converted to _Bool are 1" % b, btext[:600])

    # what needs no floating or 128-bit code is compiled although the types are
    # involved (README §10 "The border"): pointers to them, copies of structures with
    # such members through pointers, sizes, zero-initialized static objects
    fsrc = os.path.join(d, "floatfree.c")
    fout = os.path.join(d, "floatfree.s")
    write(fsrc, "struct P { double x, y; __int128 w; };\n"
                "void cp(struct P *a, struct P *b) { *a = *b; }\n"
                "double *k(double *p, long i) { return p + i; }\n"
                "long n(long double *p, long double *q) { return p - q; }\n"
                "unsigned long z(void) { static double sd; static __int128 sw; "
                "(void)&sd; (void)&sw; return sizeof(long double) + _Alignof(__int128); }\n")
    expect("floating and __int128 types that need no such code", ["-S", "-o", fout, fsrc], 0,
           err="", out="")

    # a refusal does not touch the output even through a symbolic link, and a
    # successful compilation writes the link's target
    tgt = os.path.join(d, "target.s")
    lnk = os.path.join(d, "link.s")
    bad = os.path.join(d, "refused.c")
    write(tgt, "precious\n")
    write(bad, "void g(void) { _Alignas(32) char c = 0; (void)c; }\n")
    if os.path.lexists(os.path.join(ROOT, lnk)):
        os.unlink(os.path.join(ROOT, lnk))
    os.symlink("target.s", os.path.join(ROOT, lnk))
    expect("refused with -o a symbolic link", ["-S", "-o", lnk, bad], 1,
           err_contains="not supported yet")
    check(os.path.islink(os.path.join(ROOT, lnk)) and read(tgt) == "precious\n",
          "%s a refusal leaves a symbolic link and its target alone" % b)
    expect("-S -o a symbolic link", ["-S", "-o", lnk, src], 0, err="", out="")
    check(os.path.islink(os.path.join(ROOT, lnk)) and read(tgt) == text,
          "%s -S -o a symbolic link writes its target" % b)

    # a frame larger than the limit (IR_MAX_FRAME, 2^30 bytes) is an error at the function;
    # with -O1 g's frame is its two arrays alone, exactly 2^30 bytes (its values are in
    # registers, 14l), and is accepted
    big = os.path.join(d, "bigframe.c")
    write(big, "void use(char *);\n"
               "void f(void)\n{\n    char a[1073741825];\n    use(a);\n}\n"
               "void g(void)\n{\n    char a[536870912], b[536870912];\n    use(a);\n    use(b);\n}\n"
               "void h(void)\n{\n    char a[1000000];\n    use(a);\n}\n")
    want = "".join("%s:%d: error: function frame too large: more than 1073741824 bytes\n"
                   % (big, line) for line in ((2,) if OPTIMISED else (2, 7)))
    expect("frames larger than 2^30 bytes", ["-S", "-o", os.path.join(d, "bigframe.s"), big], 1,
           err=want)
    expect("frames larger than 2^30 bytes in --dump-ir", ["--dump-ir", big], 1, out="",
           err=want)

    # every error is found before anything is written: a frame error after more than
    # a write error part way (the file size limit, RLIMIT_FSIZE, with SIGXFSZ ignored):
    # a file this run created is removed, an existing regular file is left empty
    big = os.path.join(d, "bigout.c")
    write(big, "".join("int f%d(int a) { int b = a * 3 + %d; return b / 7 - a; }\n" % (k, k)
                       for k in range(3000)))

    def small_files():
        resource.setrlimit(resource.RLIMIT_FSIZE, (65536, 65536))
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)

    for what, before in (("a file it created", None), ("an existing file", "precious\n")):
        dst = os.path.join(d, "fsize.s")
        if os.path.exists(dst):
            os.remove(dst)
        if before is not None:
            write(dst, before)
        p = subprocess.run([binary, "-S", *OPTS, "-o", dst, big], cwd=ROOT, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=TIMEOUT, preexec_fn=small_files)
        e = p.stderr.decode("utf-8", "replace")
        after = read(dst) if os.path.exists(os.path.join(ROOT, dst)) else None
        check(p.returncode == 1 and e.startswith("slopcc: cannot write %s: " % dst) and
              after == (None if before is None else ""),
              "%s a write error removes %s or leaves it empty" % (b, what),
              "status %d, %r, after: %r" % (p.returncode, e, None if after is None else
                                            after[:80]))

    # near the 256 MiB memory limit: the first pass checks that the writing pass will
    # have its memory, so a run either succeeds or writes nothing (51,000 functions with
    # a block-scope static each land, as of 2026-12-13, where the first pass fits and
    # the second would not: without the check slopcc wrote 2 MiB to the pipe and then
    # failed); slopcc only, slopcc-ubsan is too slow for it
    if b == "slopcc":
        mem = os.path.join(d, "memlimit.c")
        write(mem, "".join("int f%d(void){static int s=%d;return s;}\n" % (k, k)
                           for k in range(51000)))
        rc, o, e = run([binary, "-S", *OPTS, "-o", "/dev/stdout", mem])
        check((rc == 0 and e == "" and o.endswith("@progbits\n")) or
              (rc == 1 and o == "" and e == "slopcc: error: memory limit of 268435456 bytes "
               "exceeded\n"),
              "%s near the memory limit a run succeeds or writes nothing" % b,
              "status %d, %d bytes written, %r" % (rc, len(o), e[:200]))
        os.remove(os.path.join(ROOT, mem))

    # 1 MiB of assembly (written in chunks of 1 MiB) sends nothing to a pipe, and comes
    # with the refusals after it
    late = os.path.join(d, "lateframe.c")
    fns = "".join("int f%d(int a) { int b = a * 3 + %d; return b / 7 - a; }\n" % (k, k)
                  for k in range(3000))
    write(late, "int sink(char *);\n" + fns +
          "int big(void) { char a[1100000000]; return sink(a); }\n"
          "int later(void) { _Alignas(32) char c = 0; return c; }\n")
    expect("a late frame error writes nothing to a pipe", ["-S", "-o", "/dev/stdout", late], 1,
           out="", err="%s:3002: error: function frame too large: more than 1073741824 bytes\n"
                       "%s:3003: error: not supported yet: automatic objects aligned to more than 16 bytes\n"
                       % (late, late))


CHOICES_SRC = """int a(void); int b(void); int *p(void); int q(void); int call2(int, int);
int ord1(void) { return call2(a(), b()); }
void ord2(void) { *p() = q(); }
void ord3(void) { *p() += q(); }
int tent;
static int stent;
static inline int unused_helper(void) { return 1; }
struct B { unsigned a : 4, b : 20; };
volatile struct B vb;
unsigned bf(void) { return vb.b; }
const int cz[4];
const int cz2 = 0;
const volatile int cv0 = 0;
const volatile int cv1 = 1;
int ez = 0;
struct CV { int i; volatile int j; };
const struct CV cs = { 1, 2 };
int bs(void) { static int s = 5; return s++; }
struct P2 { int x, y; };
int zi(void) { struct P2 l = { 1, 2 }; return l.x + l.y; }
int nofunc(void) { return 0; }
struct S { int a, b, c; };
volatile struct S vs, vt;
volatile int v;
int r1(void) { return v = 3; }
void e1(void) { v; }
void e2(void) { vs; }
void c1(void) { vs = vt; }
int c2(void) { return (vs = vt).b; }
void g6(void) { extern int f6(void); f6(); }
inline int f6(void) { return 1; }
void h6(void) { extern int f6(void); f6(); }
void asm1(void) { __asm__(""); __asm__("nop\\n\\n\\tpause\\n  mfence\\n"); }
void an1(long i, long *out) { __asm__("leaq 1(%1), %0" : "=r"(*out) : "r"(i)); }
void an2(long *p, long i, long *out) { __asm__("movq (%1,%2,8), %0" : "=r"(*out) : "r"(p), "r"(i)); }
void an3(char *p, long *out) { __asm__("leaq 4(%[base]), %0" : "=r"(*out) : [base] "r"(p)); }
void an4(int i, int *out) { __asm__("movl %1, %0\\n\\taddl %2, %0" : "=&r"(*out) : "r"(i), "r"(i)); }
void an5(int *p, int *out) { __asm__("movl %1, %0" : "=r"(*out) : "m"(*p)); }
void an6(void) { __asm__ volatile("movl (%%ecx), %%eax" : : : "rax", "memory"); }
void cp8(void *d, const void *s) { __builtin_memcpy(d, s, 8); }
void cp15(void *d, const void *s) { __builtin_memcpy(d, s, 15); }
void cp14(void *d, const void *s) { __builtin_memcpy(d, s, 14); }
void cp17(void *d, const void *s) { __builtin_memcpy(d, s, 17); }
void cpn(void *d, const void *s, unsigned long n) { __builtin_memcpy(d, s, n); }
struct s16 { char c[16]; }; struct s17 { char c[17]; };
void sc16(struct s16 *d, struct s16 *s) { *d = *s; }
void sc17(struct s17 *d, struct s17 *s) { *d = *s; }
_Thread_local int tdef = 4;
static _Thread_local const int tconst = 3;
static _Thread_local const int tcz;
extern _Thread_local int text;
static _Thread_local struct mem { long a; int c, b[2]; } tmem;
static _Thread_local struct far { char pad[5000]; int c, b[3]; } tfar;
static _Thread_local _Atomic char tatom;
_Atomic int atom;
int tl1(void) { return tdef + tconst + tcz; }
int tl2(void) { return text; }
void tl3(int x) { tmem.c = x; }
int *tl4(void) { return &text; }
int *tl5(void) { return tmem.b; }
void tl6(const struct mem *p) { tmem = *p; }
int tl7(void) { return tfar.c; }
void tl8(int x) { tfar.c = x; }
int *tl9(void) { return &tfar.c; }
int *tl10(void) { return tfar.b; }
int at1(void) { return atom; }
void at2(int x) { atom = x; }
void at3(int x) { tatom = x; }
int at4(void) { _Atomic int l = 5; return l; }
void at5(void) { atom; }
void *tp1(void) { return __builtin_thread_pointer(); }
void tp2(void) { __builtin_trap(); }
int tp3(void) { return __atomic_add_fetch(&tdef, 1, __ATOMIC_RELAXED); }
void tp4(void) { __asm__("incl %0" : "+m"(tdef)); __asm__("movl %1, %0" : "=m"(tmem.c) : "r"(tdef)); }
void tp5(struct mem *d) { __builtin_memcpy(&tmem, d, 17); __builtin_memcpy(d, &tmem, 8); }
static _Thread_local __int128 wide;
void tp6(__int128 *p) { wide = *p; }
"""


def asm_body(text, name):
    """The lines of function or object NAME, up to the next directive that starts
    another item or section."""
    m = re.search(r"^%s:\n((?:(?!\t\.(?:globl|type|text|data|bss|section)\b).*\n)*)"
                  % re.escape(name), text, re.M)
    return m.group(1) if m else ""


def section_of(text, name):
    sec = None
    for line in text.split("\n"):
        if line in ("\t.text", "\t.data", "\t.bss"):
            sec = line[2:]
        elif line.startswith("\t.section\t"):
            sec = line[len("\t.section\t"):].split(",")[0].lstrip(".")
        elif line == name + ":":
            return sec
    return None


BUILTIN_WIDTHS = [("signed char", "b", "%al", "%dl", "\tmovsbl\t%al, %eax\n"),
                 ("unsigned char", "b", "%al", "%dl", "\tmovzbl\t%al, %eax\n"),
                 ("short", "w", "%ax", "%dx", "\tmovswl\t%ax, %eax\n"),
                 ("unsigned short", "w", "%ax", "%dx", "\tmovzwl\t%ax, %eax\n"),
                 ("int", "l", "%eax", "%edx", ""), ("unsigned", "l", "%eax", "%edx", ""),
                 ("long", "q", "%rax", "%rdx", ""), ("unsigned long", "q", "%rax", "%rdx", ""),
                 ("int *", "q", "%rax", "%rdx", "")]
ATOMIC_LOADS = {"signed char": "movsbl\t(%rcx), %eax", "unsigned char": "movzbl\t(%rcx), %eax",
                "short": "movswl\t(%rcx), %eax", "unsigned short": "movzwl\t(%rcx), %eax",
                "int": "movl\t(%rcx), %eax", "unsigned": "movl\t(%rcx), %eax"}


def atomics(binary, d):
    """The instructions of every __atomic_* builtin at every width with every memory order
    (README §14 "Atomic builtins"): the access itself is one instruction, locked for a
    read-modify-write one, and nothing is fenced."""
    b = os.path.basename(binary)
    src, want = [], []

    def case(result, args, expr, text):
        src.append("%s f%d(%s) { return %s; }" % (result, len(want), args, expr))
        want.append(text)

    widths = [(t, t) + tuple(r) for t, *r in BUILTIN_WIDTHS]
    # the same on volatile objects: not one access more or less
    widths += [(t, t + "volatile" if "*" in t else "volatile " + t) + tuple(r)
               for t, *r in BUILTIN_WIDTHS]
    for t, obj, s, ax, dx, widen in widths:
        for o in ("RELAXED", "ACQUIRE"):
            case(t, "%s *p" % obj, "__atomic_load_n(p, __ATOMIC_%s)" % o,
                 "\t%s\n" % ATOMIC_LOADS.get(t, "movq\t(%rcx), %rax"))
        for o in ("RELAXED", "RELEASE"):
            src.append("void f%d(%s *p, %s v) { __atomic_store_n(p, v, __ATOMIC_%s); }" %
                       (len(want), obj, t, o))
            want.append("\tmov%s\t%s, (%%rcx)\n" % (s, ax))
        for o in ("RELAXED", "ACQUIRE", "RELEASE", "ACQ_REL"):
            case(t, "%s *p, %s v" % (obj, t), "__atomic_exchange_n(p, v, __ATOMIC_%s)" % o,
                 "\txchg%s\t%s, (%%rcx)\n%s" % (s, ax, widen))
            if "*" not in t:
                for op in ("add", "sub"):
                    case(t, "%s *p, %s v" % (obj, t), "__atomic_%s_fetch(p, v, __ATOMIC_%s)" %
                         (op, o), "\tlock xadd%s\t%s, (%%rcx)\n%s" % (s, ax, widen))
        for o, f in (("RELAXED", "RELAXED"), ("ACQUIRE", "RELAXED"), ("ACQUIRE", "ACQUIRE"),
                     ("RELEASE", "RELAXED"), ("ACQ_REL", "RELAXED"), ("ACQ_REL", "ACQUIRE")):
            case("_Bool", "%s *p, %s *e, %s v" % (obj, t, t),
                 "__atomic_compare_exchange_n(p, e, v, 0, __ATOMIC_%s, __ATOMIC_%s)" % (o, f),
                 "\tlock cmpxchg%s\t%s, (%%rcx)\n%s" % (s, dx, widen))
    path = os.path.join(d, "atomics.c")
    write(path, "\n".join(src) + "\n")
    rc, o, e = run([binary, "-S", "-o", path + ".s", path])
    t = read(path + ".s") if rc == 0 else ""
    wrong = []
    for k, text in enumerate(want):
        body = asm_body(t, "f%d" % k)
        rmw = "lock" in text or "xchg" in text
        if body.count(text) != 1 or body.count("lock") != text.count("lock") or \
                body.count("xchg") != text.count("xchg") or "fence" in body or \
                (rmw and body.count("(%rcx)") != (3 if "cmpxchg" in text else 1)):
            wrong.append("%s\nwants %r:\n%s" % (src[k], text, body))
    check(rc == 0 and not wrong, "%s atomics: the instruction of each of %d builtins" %
          (b, len(want)), e + "\n".join(wrong[:3]))
    rc, o, e = run([AS, "--64", "-o", path + ".o", path + ".s"])
    check(rc == 0, "%s atomics: GNU as accepts them" % b, e)


# a call with a structure passed in memory, and how often it copies one before the call
# (an assignment's own copy included)
ARGUMENT_COPIES = [
    ("f(x = mk(), g())", 2, "the value assigned, before g() can change x"),
    ("f(x, g())", 1, "the value of x, before g() can change it"),
    ("f(*(k ? &x : &y), k++)", 1, "before k++ (any later side effect)"),
    ("f(mk(), g())", 0, "a call's result is a temporary of its own"),
    ("f(x, k + y.a[1] - *p)", 0, "nothing later changes an object"),
    ("h(g(), x)", 0, "nothing comes later"),
    ("h(g(), x = mk())", 1, "nothing comes later than the assignment"),
    ("two(x, y, k)", 0, "two objects, nothing changed"),
    ("two(x, y = mk(), k)", 2, "x before the assignment, y not again"),
]


def argument_copies(binary, d):
    """The copy of a structure argument whose object a later argument may change, and no
    copy where none can (D-144 choice 7); run/argvalue checks the values."""
    b = os.path.basename(binary)
    src = os.path.join(d, "argcopies.c")
    write(src, "struct s { long a[5]; };\nextern struct s x, y;\nstruct s mk(void);\n"
               "int g(void);\nint f(struct s a, int k);\nint h(int k, struct s a);\n"
               "int two(struct s a, struct s b, int k);\n" +
          "".join("int t%d(int k, long *p) { (void)k; (void)p; return %s; }\n" % (n, call)
                  for n, (call, _, _) in enumerate(ARGUMENT_COPIES)))
    rc, o, e = run([binary, "--dump-ir", src])
    if not check(rc == 0 and e == "", "%s argument copies: compiled" % b, e):
        return
    for n, (call, copies, why) in enumerate(ARGUMENT_COPIES):
        m = re.search(r"^function t%d .*?(?=^function |\Z)" % n, o, re.M | re.S)
        body = m.group(0) if m else ""
        check(body.count("copymem") == copies, "%s argument copies: %s has %d: %s" %
              (b, call, copies, why), body)


def file_asm(binary, d):
    """An __asm__ outside a function: its text exactly, in .text, where it stands between
    the items of the source, and the section named again after it (D-144)."""
    b = os.path.basename(binary)
    path = os.path.join(d, "fileasm.c")
    write(path, 'int a = 1;\nint f(void) { return a; }\n'
                '__asm__("  # 100% %0 %% as written\\n\\n\\t.section .rodata\\nleft: .byte 1");\n'
                'const int b = 2;\n__asm__("");\n'
                '__asm__("one:\\tnop; nop\\n");\n__asm__("two:" " nop" "\\n");\n'
                'int g(void) { return b; }\nint t;\n')
    rc, o, e = run([binary, "-S", "-o", path + ".s", path])
    t = read(path + ".s") if rc == 0 else ""
    check("\tret\n  # 100% %0 %% as written\n\n\t.section .rodata\nleft: .byte 1\n"
          "\t.section\t.rodata\n\t.balign\t4\n" in t,
          "%s file asm: the text as written, then the next item's section" % b, e + t)
    check("\t.text\none:\tnop; nop\n\t.text\ntwo: nop\n\t.text\n\t.globl\tg\n" in t,
          "%s file asm: each text starts in .text, an empty one is not written" % b, t)
    check(t.find("\na:\n") < t.find("\nf:\n") < t.find("left:") < t.find("\nb:\n") <
          t.find("\none:") < t.find("\ntwo:") < t.find("\ng:\n") < t.find("\nt:\n"),
          "%s file asm: in the order of the source" % b, t)
    rc, o, e = run([AS, "--64", "-o", path + ".o", path + ".s"])
    check(rc == 0, "%s file asm: GNU as accepts it" % b, e)


# C type, xchg with the register that holds a value of its width
ATOMIC_WIDTHS = [("char", "xchgb", "%al"), ("unsigned short", "xchgw", "%ax"),
                 ("int", "xchgl", "%eax"), ("long", "xchgq", "%rax")]
# how the object is reached: parameters besides the value, lvalue, memory operand (%d:
# the size of the type, which is also the offset of member m)
ATOMIC_LVALUES = [("named", "", "o%d", r"o%d\(%%rip\)"),
                  ("tls", "", "t%d", r"%%fs:t%d@tpoff"),
                  ("member", "", "s%d.m", r"s%d\+%d\(%%rip\)"),
                  ("pointer", "_Atomic T *p, ", "*p", r"\(%%rcx\)"),
                  ("arrow", "struct s%d *p, ", "p->m", r"%d\(%%rcx\)"),
                  ("element", "_Atomic T *p, long i, ", "p[i]", r"\(%%rcx\)"),
                  ("array", "long i, ", "a%d[i]", r"\(%%rcx\)"),
                  ("members", "struct s%d *p, long i, ", "p[i].m", r"%d\(%%rcx\)")]


def atomic_stores(binary, d):
    """An `=` to an atomic object is one xchg with memory, whatever the width and however
    the object is reached (D-200, D-140 item 25). The run tests cannot show it: only the
    store-buffering test of run/threads depends on it, for one width and one form."""
    b = os.path.basename(binary)
    src, out = os.path.join(d, "stores.c"), os.path.join(d, "stores.s")
    lines, cases = [], []

    def fill(s):
        return s % ((n,) * len(re.findall("(?<!%)%d", s)))

    for n, (t, mn, reg) in zip((1, 2, 4, 8), ATOMIC_WIDTHS):
        lines.append("_Atomic %s o%d, a%d[4]; _Thread_local _Atomic %s t%d;" % (t, n, n, t, n))
        lines.append("struct s%d { %s before; _Atomic %s m; } s%d;" % (n, t, t, n))
        for form, params, lv, mem in ATOMIC_LVALUES:
            name = "%s%d" % (form, n)
            lines.append("void %s(%s%s v) { %s = v; }" %
                         (name, fill(params.replace("T", t)), t, fill(lv)))
            cases.append((name, mn, reg, fill(mem)))
    write(src, "\n".join(lines) + "\n")
    rc, o, e = run([binary, "-S", "-o", out, src])
    if not check(rc == 0 and o == "" and e == "", "%s atomic stores: compiled" % b, e):
        return
    t = read(out)
    for name, mn, reg, mem in cases:
        body = asm_body(t, name)
        stores = re.findall(r"^\t(\S+)\t(%%\w+), %s$" % mem, body, re.M)
        check(stores == [(mn, reg)], "%s atomic stores: %s is one %s" % (b, name, mn),
              repr(stores) + "\n" + body)


def choices(binary, d):
    """The agent's choices awaiting the owners (D-140) that a program can observe, pinned
    so that a change to any of them is seen (README §10 "What slopcc emits")."""
    b = os.path.basename(binary)
    src = os.path.join(d, "choices.c")
    out = os.path.join(d, "choices.s")
    write(src, CHOICES_SRC)
    rc, o, e = run([binary, "-S", "-o", out, src])
    if not check(rc == 0 and o == "" and e == "", "%s choices: compiled" % b, e):
        return
    t = read(out)

    def order(name, first, second):
        body = asm_body(t, name)
        i, j = body.find("\tcall\t%s\n" % first), body.find("\tcall\t%s\n" % second)
        check(0 <= i < j, "%s choices: %s calls %s before %s" % (b, name, first, second), body)

    order("ord1", "a", "b")        # arguments left to right
    order("ord1", "b", "call2")
    order("ord2", "q", "p")        # simple assignment: right operand first
    order("ord3", "p", "q")        # compound assignment: left operand (loaded) first
    check(".comm" not in t and section_of(t, "tent") == "bss" and
          section_of(t, "stent") == "bss",
          "%s choices: tentative definitions are .bss definitions, no COMMON" % b)
    check("unused_helper:\n" in t, "%s choices: an unused static inline function is emitted" % b)
    body = asm_body(t, "bf")
    check("\tmovzwl\tvb(%rip), %eax\n" in body and "\tmovzbl\tvb+2(%rip), %eax\n" in body,
          "%s choices: a bit-field in 3 bytes is read as 2 + 1 bytes, also volatile" % b, body)
    want = {"cz": "rodata", "cz2": "rodata", "cv0": "bss", "cv1": "data", "ez": "bss",
            "cs": "rodata"}
    got = {n: section_of(t, n) for n in want}
    check(got == want, "%s choices: sections of const, volatile and zero objects" % b,
          repr(got))
    check(".Ls0:\n" in t and "\ns:\n" not in t,
          "%s choices: a block-scope static is a .L name" % b)
    body = asm_body(t, "zi")
    check(body.find("\trep stosb\n") >= 0 and
          body.find("\trep stosb\n") < body.find("%eax, -8(%rbp)"),
          "%s choices: an automatic aggregate is zeroed before its initializer" % b, body)
    check(len(re.findall(r"^\.Ls[0-9]+:$", t, re.M)) == 1,
          "%s choices: no __func__ object for functions that do not use it" % b)
    check("\tmovl\tv(%rip)" not in asm_body(t, "r1"),
          "%s choices: an assignment to a volatile scalar does not read it again" % b,
          asm_body(t, "r1"))
    check("\tmovl\tv(%rip), %eax\n" in asm_body(t, "e1"),
          "%s choices: a volatile scalar as an expression statement is read" % b)
    check("vs" not in asm_body(t, "e2"),
          "%s choices: a volatile structure as an expression statement is not read" % b,
          asm_body(t, "e2"))
    check("\trep movsb\n" in asm_body(t, "c1"),
          "%s choices: a volatile structure is copied with rep movsb" % b)
    body = asm_body(t, "c2")
    check(body.find("\trep movsb\n") >= 0 and
          body.find("leaq\tvs(%rip)", body.find("\trep movsb\n")) >= 0,
          "%s choices: the value of a volatile structure assignment is read again" % b, body)
    check("\nf6:\n" not in t,
          "%s choices: block-scope declarations do not make an inline definition external "
          "(C17 6.7.4p7)" % b)
    body = asm_body(t, "asm1")
    check("\tnop\n\tpause\n\tmfence\n" in body and "\t\n" not in body and
          "\n\n" not in body,
          "%s choices: __asm__ template lines are written as a tab and the line without its "
          "leading blanks, empty ones not at all (D-144 choice 8)" % b, body)
    # a register operand in a base or index position of a memory reference must be 64-bit
    # (the owners' decision of 2026-12-13, D-144; narrow ones are refused cases): 64-bit
    # ones, narrow operands outside parentheses, "m" operands and literal template text
    # are written as before
    for fn, want in (("an1", "\tleaq 1(%rcx), %rax\n"), ("an2", "\tmovq (%rcx,%rdx,8), %rax\n"),
                     ("an3", "\tleaq 4(%rcx), %rax\n"),
                     ("an4", "\tmovl %ecx, %eax\n\taddl %edx, %eax\n"),
                     ("an6", "\tmovl (%ecx), %eax\n")):
        check(want in asm_body(t, fn), "%s choices: __asm__ %s written as %r" % (b, fn, want),
              asm_body(t, fn))
    check(re.search(r"\tmovl (-?[0-9]+\(%rbp\)|\(%r[a-z0-9]+\)|-?[0-9]+\(%r[a-z0-9]+\)), %eax\n",
                    asm_body(t, "an5")) is not None,
          "%s choices: an \"m\" operand is an address slopcc forms itself" % b, asm_body(t, "an5"))
    # small copies of a constant size (D-144 choice 15): loads and stores of 8, 4, 2 and
    # 1 bytes through %rax, the source address in %rcx and the destination's in %rdi;
    # above 16 bytes and for a size known only at run time, rep movsb
    cp8, cp15, cp17 = asm_body(t, "cp8"), asm_body(t, "cp15"), asm_body(t, "cp17")
    check("rep movsb" not in cp8 and "\tmovq\t(%rcx), %rax\n\tmovq\t%rax, (%rdi)\n" in cp8,
          "%s choices: __builtin_memcpy of 8 bytes is one load and one store" % b, cp8)
    check("rep movsb" not in cp15 and "\tmovq\t(%rcx), %rax\n\tmovq\t%rax, (%rdi)\n"
          "\tmovl\t8(%rcx), %eax\n\tmovl\t%eax, 8(%rdi)\n"
          "\tmovzwl\t12(%rcx), %eax\n\tmovw\t%ax, 12(%rdi)\n"
          "\tmovzbl\t14(%rcx), %eax\n\tmovb\t%al, 14(%rdi)\n" in cp15,
          "%s choices: __builtin_memcpy of 15 bytes is 8 + 4 + 2 + 1" % b, cp15)
    cp14 = asm_body(t, "cp14")
    check("rep movsb" not in cp14 and "\tmovl\t8(%rcx), %eax\n\tmovl\t%eax, 8(%rdi)\n"
          "\tmovzwl\t12(%rcx), %eax\n\tmovw\t%ax, 12(%rdi)\n" in cp14 and "movzbl" not in cp14,
          "%s choices: __builtin_memcpy of 14 bytes is 8 + 4 + 2" % b, cp14)
    check("rep movsb" in cp17 and "rep movsb" in asm_body(t, "cpn"),
          "%s choices: __builtin_memcpy above 16 bytes or of a run-time size is rep movsb" % b,
          cp17)
    sc16, sc17 = asm_body(t, "sc16"), asm_body(t, "sc17")
    check("rep movsb" not in sc16 and "\tmovq\t8(%rcx), %rax\n\tmovq\t%rax, 8(%rdi)\n" in sc16
          and "rep movsb" in sc17,
          "%s choices: a structure copy of up to 16 bytes is loads and stores, above that "
          "rep movsb" % b, sc16 + sc17)
    # thread-local objects: local-exec for every one, also external ones (D-200)
    tp = "\tmovq\t%fs:0, %rax\n\taddq\t$"
    for name, text in (("tl1", "\tmovl\t%fs:tdef@tpoff, %eax\n"),
                       ("tl2", "\tmovl\t%fs:text@tpoff, %eax\n"),
                       ("tl3", "%eax, %fs:tmem@tpoff+8\n"),
                       ("tl4", tp + "text@tpoff, %rax\n"),
                       ("tl5", tp + "tmem@tpoff+12, %rax\n"),
                       ("tl6", "\tmovq\t%fs:0, %rdi\n\taddq\t$tmem@tpoff, %rdi\n"),
                       ("tl7", "\tmovl\t%fs:tfar@tpoff+5000, %eax\n"),
                       ("tl8", "\tmovl\t%eax, %fs:tfar@tpoff+5000\n"),
                       ("tl9", tp + "tfar@tpoff+5000, %rax\n"),
                       ("tl10", tp + "tfar@tpoff+5004, %rax\n"),
                       ("at1", "\tmovl\tatom(%rip), %eax\n"),
                       ("at2", "\txchgl\t%eax, atom(%rip)\n"),
                       ("at3", "\txchgb\t%al, %fs:tatom@tpoff\n"),
                       ("at4", "\tmovl\t$5, -16(%rbp)\n"),
                       ("at5", "\tmovl\tatom(%rip), %eax\n"),
                       ("tp1", "\tmovq\t%fs:0, %rax\n"),
                       ("tp2", "\tud2\n"),
                       ("tp3", "\tmovq\t%fs:0, %rax\n\taddq\t$tdef@tpoff, %rax\n"),
                       ("tp4", "\tincl %fs:tdef@tpoff\n"),
                       ("tp4", ", %fs:tmem@tpoff+8\n"),
                       ("tp5", "\tmovq\t%fs:0, %rax\n\taddq\t$tmem@tpoff, %rax\n"),
                       ("tp6", "\tmovq\t%rax, %fs:wide@tpoff+8\n")):
        check(text in asm_body(t, name), "%s threads: %s has %s" % (b, name, repr(text)),
              asm_body(t, name))
    check("xchg" not in asm_body(t, "at1") and "xchg" not in asm_body(t, "at4"),
          "%s threads: neither a read nor an initialization is an xchg" % b)
    want = {"tdef": "tdata", "tconst": "tdata", "tmem": "tbss", "tcz": "tbss", "tatom": "tbss"}
    got = {n: section_of(t, n) for n in want}
    check(got == want, "%s threads: sections of thread-local objects" % b, repr(got))
    check('\t.section\t.tdata,"awT",@progbits\n' in t and
          '\t.section\t.tbss,"awT",@nobits\n' in t and "gottpoff" not in t,
          "%s threads: section flags, and no initial-exec access" % b)
    rc, o, e = run(["readelf", "-sW", out + ".o"]) if run([AS, "--64", "-o", out + ".o", out])[
        0] == 0 else (1, "", "as failed")
    kinds = {l.split()[7]: l.split()[3] for l in o.split("\n") if len(l.split()) == 8}
    check(rc == 0 and all(kinds.get(n) == "TLS" for n in ("tdef", "text", "tmem", "tatom")),
          "%s threads: the symbols are STT_TLS, also the undefined one" % b, o + e)
    # -o - names a file called "-", not standard output
    dash = os.path.join(d, "-")
    rc, o, e = run([binary, "-S", "-o", "-", "choices.c"], cwd=os.path.join(ROOT, d))
    check(rc == 0 and o == "" and os.path.exists(os.path.join(ROOT, dash)) and
          read(dash) == t, "%s choices: -o - writes a file named -" % b, e)


AL_SRC = """double oldf();
void al(double x, float y, long double z, int n, void (*fp)())
{
    oldf();
    oldf(x);
    oldf(n, y, z, x);
    oldf(x, x, x, x, x, x, x, x, x, x);
    fp(y, n, x);
}
"""


def al_counts(binary, d):
    """A call without a prototype sets %al to the number of vector registers its
    arguments use (the callee may be variadic; SysV ABI 3.5.7): a float argument is
    promoted to double, a long double goes on the stack, at most 8. No run test can see
    this (calling a variadic function without a prototype is undefined behaviour)."""
    b = os.path.basename(binary)
    src = os.path.join(d, "al.c")
    out = os.path.join(d, "al.s")
    write(src, AL_SRC)
    rc, o, e = run([binary, "-S", "-o", out, src])
    if not check(rc == 0 and o == "" and e == "", "%s %%al: compiled" % b, e):
        return
    body = asm_body(read(out), "al")
    got = re.findall(r"^\tmovl\t\$([0-9]+), %eax\n\tcall\t(\S+)\n", body, re.M)
    want = [("0", "oldf"), ("1", "oldf"), ("2", "oldf"), ("8", "oldf"), ("2", "*%r11")]
    check(got == want and body.count("\tcall\t") == len(want),
          "%s %%al: the vector registers of calls without a prototype" % b,
          "%r\n%s" % (got, body))


# Redeclared objects, one of whose declarations asks for an alignment of 64 (C17 6.7.5: it
# is the object's, whichever declaration asks for it): the source after an object of 4 bytes
# in the same section, and that section. Named `x`, but for the block-scope static object
# (a `.L` symbol, not in the symbol table).
A64 = "_Alignas(64) "
DECL_ALIGNMENTS = [
    ("the middle one of three", ".bss", "extern int x; " + A64 + "int x; extern int x;"),
    ("the first", ".bss", A64 + "int x; extern int x; extern int x;"),
    ("the last", ".bss", "extern int x; int x; extern " + A64 + "int x;"),
    ("the second of four externs, then the definition", ".bss",
     "extern int x; extern " + A64 + "int x; extern int x; extern int x; int x;"),
    ("the first of two tentative definitions", ".bss", A64 + "int x; int x;"),
    ("the second of two tentative definitions", ".bss", "int x; " + A64 + "int x;"),
    ("the middle one of three tentative definitions", ".bss",
     "int x; " + A64 + "int x; int x;"),
    ("the middle one, an initialized definition", ".data",
     "extern int x; " + A64 + "int x = 5; extern int x;"),
    ("an extern before the initialized definition", ".data",
     "extern int x; extern " + A64 + "int x; int x = 5; extern int x;"),
    ("an extern after the initialized definition", ".data",
     "extern int x; int x = 5; extern " + A64 + "int x; extern int x;"),
    ("the middle one, const", ".rodata",
     "extern const int x; extern const " + A64 + "int x; const int x = 5;"),
    ("the middle one of three static ones", ".bss",
     "static int x; static " + A64 + "int x; static int x; int *g(void) { return &x; }"),
    ("the middle one of three static ones, initialized", ".data",
     "static int x; static " + A64 + "int x; static int x = 5; int *g(void) { return &x; }"),
    ("the middle one, thread-local", ".tbss", "extern _Thread_local int x; _Thread_local " +
     A64 + "int x; extern _Thread_local int x;"),
    ("the middle one, thread-local and initialized", ".tdata", "extern _Thread_local int x; "
     "extern _Thread_local " + A64 + "int x; _Thread_local int x = 5;"),
    ("the aligned attribute on the middle one", ".bss",
     "extern int x; extern int x __attribute__((aligned(64))); int x; extern int x;"),
    ("the middle one, an array completed later", ".bss",
     "extern int x[]; extern " + A64 + "int x[]; int x[3]; extern int x[3];"),
    ("a file-scope one, with a block-scope extern after it", ".bss", "extern int x; " + A64 +
     "int x; int g(void) { extern int x; return x; } extern int x;"),
    ("a block-scope extern before the definition", ".bss",
     "int g(void) { extern " + A64 + "int x; return x; } int x;"),
    ("a block-scope extern after the initialized definition", ".data", "int x = 5; "
     "int g(int k) { for (;;) { if (k) { l: switch (k) { case 1: { extern " + A64 +
     "int x; return x; } } } else goto l; } }"),
    ("the only one, a block-scope static object", ".bss",
     "int *g(void) { static " + A64 + "int y; return &y; }"),
    ("the only one, an initialized block-scope static object", ".data",
     "int *g(void) { static " + A64 + "int y = 5; return &y; }"),
]
DECL_PADS = {".bss": "int pad = 0;", ".data": "int pad = 1;", ".rodata": "const int pad = 1;",
             ".tbss": "_Thread_local int pad;", ".tdata": "_Thread_local int pad = 1;"}


def placed(obj, section):
    """(alignment, size) of the section and the offset of x in it (None: no such symbol)
    in an object file."""
    _, o, _ = run([READELF, "-SW", obj])
    m = re.search(r"\] %s +\S+ +\S+ +\S+ +(\S+) .* (\d+)$" % re.escape(section), o, re.M)
    n = re.search(r"\[ *(\d+)\] %s " % re.escape(section), o)
    _, o, _ = run([READELF, "-sW", obj])
    x = re.search(r": ([0-9a-f]+) .* (\d+) x$", o, re.M)
    at = int(x.group(1), 16) if x and n and x.group(2) == n.group(1) else None
    return (int(m.group(2)), int(m.group(1), 16), at) if m else (None, None, at)


def decl_alignments(binary, d):
    """The strictest alignment any declaration of an object asks for is the object's: its
    offset in the assembled section, and the section's alignment."""
    b = os.path.basename(binary)
    for k, (what, section, src) in enumerate(DECL_ALIGNMENTS):
        base = os.path.join(d, "declalign%d" % k)
        write(base + ".c", DECL_PADS[section] + "\n" + src + "\n")
        rc, _, e = run([binary, "-S", "-o", base + ".s", base + ".c"])
        if not check(rc == 0 and e == "", "%s alignment by %s: compiled" % (b, what), e):
            continue
        run([AS, "--64", "-o", base + ".o", base + ".s"])
        size = 76 if "[3]" in src else 68
        want = (64, size, None if "static %sint y" % A64 in src else 64)
        got = placed(base + ".o", section)
        check(got == want, "%s alignment by %s" % (b, what),
              "(section alignment, size, offset of x) %s, not %s" % (got, want))


def objects(binary, d):
    """slopcc -c (the owners' decision of 2026-12-19, D-145 choice 2)."""
    b = os.path.basename(binary)
    d = os.path.abspath(os.path.join(ROOT, d, "objects"))
    bindir = os.path.dirname(os.path.abspath(os.path.join(ROOT, binary)))
    slopas = os.path.join(bindir, "slopas")
    src = os.path.join(d, "unit.c")
    os.makedirs(d)
    write(src, "#include \"v.h\"\nextern int other(int);\nstatic int n = V;\n"
               "const char *s = NAME;\nint f(int a) { return other(a + n++); }\n")
    os.makedirs(os.path.join(d, "inc"))
    write(os.path.join(d, "inc", "v.h"), "#define V 5\n")
    opts = ["-I" + os.path.join(d, "inc"), "-DNAME=\"x\"", "-UNOTHING"]

    def data(path):
        try:
            with open(path, "rb") as f:
                return f.read()
        except FileNotFoundError:
            return None

    def go(what, args, rc, err=None, has=(), cwd=d, exe=os.path.join(bindir, b), **kw):
        p = subprocess.run([exe] + args, cwd=cwd, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=TIMEOUT, **kw)
        e = p.stderr.decode("utf-8", "replace")
        check(p.returncode == rc and p.stdout == b"" and (err is None or e == err) and
              all(h in e for h in has), "%s -c: %s" % (b, what),
              "status %d, expected %d\n%s" % (p.returncode, rc, e[:1500]))

    # the object is the one slopas makes of the -S output by hand
    write(os.path.join(d, "bits.c"),
          "int x;\nstruct B { unsigned lo:2; _Bool yes:1, no:1; unsigned hi:4; };\n"
          "struct B bits = { 3, &x, (void *)0, 10 };\n")
    go("address and null in boolean bit-fields", ["-c", "bits.c"], 0, err="")
    rc, contents, err = run([READELF, "-x", ".data", os.path.join(d, "bits.o")])
    check(rc == 0 and re.search(r"0x00000000\s+a7000000\b", contents),
          b + " boolean bits and neighbours", err + contents)

    subprocess.run([os.path.join(bindir, b), "-S"] + opts + ["-o", "unit.s", src], cwd=d, check=True)
    subprocess.run([slopas, "-o", "hand.o", "unit.s"], cwd=d, check=True)
    want = data(os.path.join(d, "hand.o"))
    cwd = os.path.join(d, "cwd")
    os.makedirs(cwd)
    go("default output", ["-c"] + opts + [src], 0, err="", cwd=cwd)
    check(os.listdir(cwd) == ["unit.o"] and data(os.path.join(cwd, "unit.o")) == want,
          "%s -c writes unit.o in the current directory, equal to slopas's, and no other file" % b,
          " ".join(os.listdir(cwd)))
    made = os.path.join(cwd, "unit.o")
    check(os.path.exists(made) and os.stat(made).st_mode & 0o7777 == 0o644 & ~UMASK,
          "%s -c: the object's mode is 0644 less the umask" % b)
    out = os.path.join(d, "out.o")
    write(out, "longer than the object " * 400)
    go("-o over an existing file", opts + [src, "-o", out, "-c"], 0, err="")
    check(data(out) == want, "%s -c -o writes the same object" % b)
    os.symlink("target.o", os.path.join(d, "link.o"))
    go("-o a symbolic link", ["-c"] + opts + ["-o", "link.o", src], 0, err="")
    check(os.path.islink(os.path.join(d, "link.o")) and data(os.path.join(d, "target.o")) == want,
          "%s -c -o a symbolic link writes its target" % b)
    # a caller that ignores SIGCHLD: the kernel would then reap slopas unseen
    go("with SIGCHLD ignored", ["-c"] + opts + ["-o", "chld.o", src], 0, err="",
       preexec_fn=lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN))
    check(data(os.path.join(d, "chld.o")) == want, "%s -c with SIGCHLD ignored writes the object" % b)

    # which slopas: the one beside the slopcc binary itself, never PATH's, never one
    # beside a symbolic link to slopcc or in the current directory
    decoy = os.path.join(d, "decoy")
    os.makedirs(decoy)
    fake(decoy, "echo DECOY >&2; exit 7")
    os.symlink(os.path.join(bindir, b), os.path.join(decoy, "slopcc"))
    for what, exe, env in (("through a symbolic link", os.path.join(decoy, "slopcc"), None),
                           ("found through PATH", "slopcc", {"PATH": decoy}),
                           ("by a relative name", "./slopcc", {"PATH": decoy})):
        dst = os.path.join(d, "which.o")
        if os.path.exists(dst):
            os.remove(dst)
        go("%s runs the slopas of slopcc's directory" % what, ["-c"] + opts + ["-o", dst, src],
           0, err="", cwd=decoy, exe=exe, env=env)
        check(data(dst) == want, "%s -c %s writes the object" % (b, what))

    # a copy of slopcc alone: its directory has no slopas, whatever PATH has
    alone = os.path.join(d, "alone")
    os.makedirs(alone)
    copy = os.path.join(alone, "slopcc")
    shutil.copy2(os.path.join(bindir, b), copy)
    mine = os.path.join(alone, "slopas")

    def broken(what, has, args=(), **kw):
        """A failing run: status 1, the messages, an existing output as it was and no
        new file anywhere."""
        dst = os.path.join(d, "broken.o")
        for before in (None, b"precious\n"):
            if os.path.exists(dst):
                os.remove(dst)
            if before is not None:
                write(dst, before.decode())
            files = sorted(os.listdir(d)), sorted(os.listdir(alone))
            go(what, ["-c"] + opts + list(args) + ["-o", dst, src], 1, has=has, exe=copy, **kw)
            check(data(dst) == before and
                  (sorted(os.listdir(d)), sorted(os.listdir(alone))) == files,
                  "%s -c: %s leaves the output as it was and no other file" % (b, what))

    broken("no slopas beside slopcc", ["slopcc: cannot run %s: No such file or directory\n" % mine],
           env={"PATH": bindir})
    fake(alone, "exit 0")
    os.chmod(mine, 0o644)
    broken("a slopas that is not executable", ["slopcc: cannot run %s: Permission denied\n" % mine])
    fake(alone, 'echo partial > "$2"; echo "bad line" >&2; exit 3')
    broken("a slopas that fails", ["bad line\n", "slopcc: %s failed (exit status 3) on the "
                                   "assembly of %s\n" % (mine, src)])
    fake(alone, 'echo partial > "$2"; kill -9 $$')
    broken("a slopas that is killed", ["slopcc: %s failed (killed by signal 9) on the assembly "
                                       "of %s\n" % (mine, src)])
    fake(alone, "exit 0")
    broken("a slopas that writes nothing", ["slopcc: %s wrote no object for %s\n" % (mine, src)])
    os.remove(mine)
    shutil.copy2(slopas, mine)
    go("a copied pair", ["-c"] + opts + ["-o", "pair.o", src], 0, err="", exe=copy)
    check(data(os.path.join(d, "pair.o")) == want, "%s -c: a copied pair writes the object" % b)

    # an error of the C source: slopas does not run; one only slopas finds
    fake(alone, "echo RAN >&2; exit 0")
    write(os.path.join(d, "bad.c"), "int f(void) { return x; }\n")
    go("an error of the source", ["-c", "bad.c"], 1, has=["bad.c:1: error: "], exe=copy)
    p = subprocess.run([copy, "-c", "bad.c"], cwd=d, stderr=subprocess.PIPE, timeout=TIMEOUT)
    check(b"RAN" not in p.stderr and data(os.path.join(d, "bad.o")) is None,
          "%s -c: an error of the source runs no slopas and writes no object" % b)
    write(os.path.join(d, "tmpl.c"), "void f(void) { __asm__ volatile(\"frobnicate\"); }\n")
    go("an __asm__ template slopas refuses", ["-c", "tmpl.c"], 1,
       has=["frobnicate", "slopcc: %s failed (exit status 1) on the assembly of tmpl.c\n" % slopas])
    check(data(os.path.join(d, "tmpl.o")) is None, "%s -c: a refused template writes no object" % b)

    # outputs that cannot be written, and the file size limit, which the assembly in
    # memory meets too
    if os.path.exists("/dev/full"):
        go("an output that cannot be written", ["-c"] + opts + ["-o", "/dev/full", src], 1,
           has=["slopcc: cannot write /dev/full: "])
    go("an output in a missing directory", ["-c"] + opts + ["-o", "no/x.o", src], 1,
       has=["slopcc: cannot create no/x.o: "])
    write(os.path.join(d, "big.c"),
          "".join("int f%d(int a) { return a * %d; }\n" % (k, k) for k in range(3000)))
    go("the file size limit", ["-c", "big.c"], 1, has=["slopcc: cannot write "],
       preexec_fn=lambda: (resource.setrlimit(resource.RLIMIT_FSIZE, (65536, 65536)),
                           signal.signal(signal.SIGXFSZ, signal.SIG_IGN)))
    check(data(os.path.join(d, "big.o")) is None, "%s -c: the file size limit leaves no object" % b)

    # refused: assembly sources, other modes, the input as the output
    before = sorted(os.listdir(d))
    write(os.path.join(d, "a.S"), "int v;\n")
    write(os.path.join(d, "b.s"), "int v;\n")
    write(os.path.join(d, "same.o"), "int v;\n")
    go("a .S file", ["-c", "a.S"], 2, has=["slopcc: only -E reads assembly source (.S): a.S\n"])
    go("a .s file", ["-c", "b.s"], 2, has=["slopcc: -c compiles C; assemble a .s file with slopas: b.s\n"])
    go("with -S", ["-S", "-c", "unit.c"], 2, has=["slopcc: -S and -c cannot be combined\n"])
    go("with -P", ["-c", "-P", "unit.c"], 2, has=["slopcc: -P is only valid with -E\n"])
    go("the default output is the input", ["-c", "same.o"], 2,
       has=["slopcc: the output file is the input file: same.o\n"])
    check(sorted(os.listdir(d)) == sorted(before + ["a.S", "b.s", "same.o"]) and
          read(os.path.join(d, "same.o")) == "int v;\n", "%s -c: a refusal writes nothing" % b)


def fake(where, body):
    """A shell script in slopas's place, called as slopas: -o OBJECT ASSEMBLY."""
    path = os.path.join(where, "slopas")
    if os.path.exists(path):
        os.remove(path)
    write(path, "#!/bin/sh\n%s\n" % body)
    os.chmod(path, 0o755)


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-codegen-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    for n in os.listdir(os.path.join(ROOT, CASES)):
        if n.endswith(".c"):
            print("slopcc-codegen-test: FAIL: %s/%s: test inputs are NAME.c.in" % (CASES, n))
            return 1
    cases = refused_cases()
    nir = 0
    for b in BINARIES:
        d = os.path.join(SCRATCH, os.path.basename(b))
        shutil.rmtree(os.path.join(ROOT, d), ignore_errors=True)
        os.makedirs(os.path.join(ROOT, d))
        nir = ir_cases(b, d)
        refused(b, d, cases)
        generated(b, d)
        choices(b, d)
        atomics(b, d)
        file_asm(b, d)
        argument_copies(b, d)
        al_counts(b, d)
        atomic_stores(b, d)
        decl_alignments(b, d)
        objects(b, d)
    if failures:
        print("slopcc-codegen-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-codegen-test: PASS (%d checks: %d IR dump cases, %d refused programs and the "
          "generated cases, each on slopcc and slopcc-ubsan)" % (checks, nir, len(cases)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
