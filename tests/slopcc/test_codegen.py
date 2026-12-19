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

and generated cases: %al before calls without a prototype, the driver (-S writes BASE.s in the current directory, -o, -c
refused, -S with --dump-ir, the output file equal to the input, an output that cannot
be written), a frame larger than the limit, and the same output on every run.

Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import resource
import shutil
import signal
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
BINARIES = [os.path.join(BUILD, "bin", "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "codegen")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "codegen")
AS = os.environ.get("AS", "as")
READELF = os.environ.get("READELF", "readelf")
TIMEOUT = 300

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
        rc, out, err = run([binary, "-S", "-o", asm, src])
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
        rc, out, err = run([binary, "-S", "-o", asm, path])
        check(rc == 1 and out == "" and err == want and want != "", tag,
              "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))
        check(os.path.exists(os.path.join(ROOT, asm)) and read(asm) == "old contents\n",
              tag + ": a refusal leaves an existing output file as it was")
        fresh = os.path.join(d, name + ".new.s")
        rc, out, err = run([binary, "-S", "-o", fresh, path])
        check(rc == 1 and not os.path.lexists(os.path.join(ROOT, fresh)),
              tag + ": a refusal creates no output file")
        rc, out, err = run([binary, "--dump-ir", path])
        check(rc == 1 and out == "" and err == want, tag + " (--dump-ir)",
              "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, out[:500], err))


def generated(binary, d):
    b = os.path.basename(binary)

    def expect(tag, args, status, err=None, err_contains=None, out=None, cwd=ROOT):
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

    usage_err = "slopcc: -c needs the assembler slopas (sub-item 14g), which does not exist yet: " \
                "compile with -S and assemble the output\n"
    expect("-c refused", ["-c", src], 2, err_contains=usage_err)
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
    write(bad, "int g(int n, ...) { return n; }\n")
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

    # a frame larger than the limit (IR_MAX_FRAME, 2^30 bytes) is an error at the function
    big = os.path.join(d, "bigframe.c")
    write(big, "void use(char *);\n"
               "void f(void)\n{\n    char a[1073741825];\n    use(a);\n}\n"
               "void g(void)\n{\n    char a[536870912], b[536870912];\n    use(a);\n    use(b);\n}\n"
               "void h(void)\n{\n    char a[1000000];\n    use(a);\n}\n")
    expect("frames larger than 2^30 bytes", ["-S", "-o", os.path.join(d, "bigframe.s"), big], 1,
           err="%s:2: error: function frame too large: more than 1073741824 bytes\n"
               "%s:7: error: function frame too large: more than 1073741824 bytes\n" % (big, big))
    expect("frames larger than 2^30 bytes in --dump-ir", ["--dump-ir", big], 1, out="",
           err="%s:2: error: function frame too large: more than 1073741824 bytes\n"
               "%s:7: error: function frame too large: more than 1073741824 bytes\n" % (big, big))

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
        p = subprocess.run([binary, "-S", "-o", dst, big], cwd=ROOT, stdout=subprocess.PIPE,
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
        rc, o, e = run([binary, "-S", "-o", "/dev/stdout", mem])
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
          "int later(int n, ...) { return n; }\n")
    expect("a late frame error writes nothing to a pipe", ["-S", "-o", "/dev/stdout", late], 1,
           out="", err="%s:3002: error: function frame too large: more than 1073741824 bytes\n"
                       "%s:3003: error: not supported yet: variadic function definitions (sub-item 14f)\n"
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
                       ("at5", "\tmovl\tatom(%rip), %eax\n")):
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
        al_counts(b, d)
        atomic_stores(b, d)
        decl_alignments(b, d)
    if failures:
        print("slopcc-codegen-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-codegen-test: PASS (%d checks: %d IR dump cases, %d refused programs and the "
          "generated cases, each on slopcc and slopcc-ubsan)" % (checks, nir, len(cases)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
