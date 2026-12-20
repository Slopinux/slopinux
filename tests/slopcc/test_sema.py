#!/usr/bin/env python3
"""slopcc semantic analysis cases (make slopcc-sema-test; docs/slopcc/README.md §6).

Run on build/bin/slopcc and on its UBSan trap build build/bin/slopcc-ubsan, from the
repository root:

  tests/slopcc/sema/NAME.c.in  analysed with `slopcc --dump-types` and compared with
      NAME.types  the exact analysed tree, exit status 0, nothing on standard error
  tests/slopcc/sema/constraints.cases
      translation units that violate a constraint (or a rule slopcc enforces), each
      `### NAME`, its source, then `>>>` and the exact diagnostics (FILE stands for the
      case's path); each must end with exit status 1 and no output
  tests/slopcc/sema/valid.cases
      programs slopcc must accept (`### NAME`, then the source); sema_sources.py checks
      that GCC accepts them too
  tests/slopcc/sema/gcc-differences.cases
      programs where slopcc differs from GCC by the owner's decision: `>>> accept` or
      `>>> reject LINE` is slopcc's verdict; sema_sources.py checks GCC's opposite one

and generated cases: the command line of -fsyntax-only and --dump-types, -o, and the
limits and sizes semantic analysis must handle without a crash, a hang, a deep
recursion or quadratic time: aggregate nesting (the 1024-level limit, and brace elision
through 1023 levels), array sizes that overflow, every input-controlled sequence with
200,000 items (cases, case and label runs, else-if arms, labels and gotos, typedef
chains, redeclarations, statements, tentative definitions, initializer elements, an
initializer frame oscillating at depth 16), 150,000 designated elements, 50,000
overriding initializers in scattered order, and at the parser's lower limits 16,384
enumerators and members (accessed, initialized, designated 100,000 times, enumerators
sized by struct definitions) and 1024 parameters; _Generic
at its 1024-association limit.

Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
BINARIES = [os.path.join(TOOLS_DIR, "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "sema")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "sema-cases")
TIMEOUT = 300
USAGE = ("usage: slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c|file.S\n"
         "       slopcc --dump-tree [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n"
         "       slopcc -fsyntax-only [-I dir] [-D name[=value]] [-U name] file.c\n"
         "       slopcc --dump-types [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n"
         "       slopcc -S [-I dir] [-D name[=value]] [-U name] [-o out.s] file.c\n"
         "       slopcc -c [-I dir] [-D name[=value]] [-U name] [-o out.o] file.c\n"
         "       slopcc --dump-ir [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n"
         "       -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all: "
         "-S, -c and --dump-ir add the checks\n"
         "       -O1 (or -O): -S, -c and --dump-ir optimise; -O0 (the default) does not; "
         "--opt-passes=fold,dce,regalloc selects the transformations of -O1\n")
DEPTH = 1024

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-sema-test: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    "))


def run(binary, args):
    p = subprocess.run([binary] + args, cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT)
    return (p.returncode, p.stdout.decode("utf-8", "replace"),
            p.stderr.decode("utf-8", "replace"))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8", newline="") as f:
        return f.read()


def write(path, data):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(data)


def type_cases(binary):
    names = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                   if n.endswith(".c.in"))
    for name in names:
        base = os.path.join(CASES, name)
        tag = "%s %s" % (os.path.basename(binary), name)
        rc, out, err = run(binary, ["--dump-types", base + ".c.in"])
        if os.path.exists(os.path.join(ROOT, base + ".types")):
            want = read(base + ".types")
            check(rc == 0 and err == "" and out == want, tag,
                  "status %d\n--- stderr:\n%s--- stdout:\n%s--- expected:\n%s" % (rc, err, out, want))
            rc2, out2, err2 = run(binary, ["-fsyntax-only", base + ".c.in"])
            check(rc2 == 0 and out2 == "" and err2 == "", tag + " -fsyntax-only",
                  "status %d\n%s%s" % (rc2, out2, err2))
        else:
            check(False, tag, "no .types file")
    return len(names)


def constraint_cases():
    text = read(os.path.join(CASES, "constraints.cases"))
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        if "\n>>>\n" not in "\n" + rest:
            raise SystemExit("slopcc-sema-test: constraints.cases: %s has no >>> line" % name)
        source, expected = ("\n" + rest).split("\n>>>\n", 1)
        out.append((name.strip(), source[1:] + ("\n" if source[1:] else ""), expected))
    return out


def constraints(binary, cases):
    d = os.path.join(SCRATCH, os.path.basename(binary))
    os.makedirs(d, exist_ok=True)
    for name, source, expected in cases:
        path = os.path.join(d, name + ".c")
        write(path, source)
        want = expected.replace("FILE", path)
        rc, out, err = run(binary, ["-fsyntax-only", path])
        check(rc == 1 and out == "" and err == want and want != "",
              "%s constraint %s" % (os.path.basename(binary), name),
              "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))
        rc, out, err = run(binary, ["--dump-types", path])
        check(rc == 1 and out == "" and err == want,
              "%s constraint %s (--dump-types)" % (os.path.basename(binary), name),
              "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, out[:500], err))


def difference_cases(path):
    """sema/gcc-differences.cases: (name, source, None to accept or the line of the
    first error) of each program where slopcc differs from GCC by the owner's decision;
    `#` lines after a verdict are comments."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        source, verdict = ("\n" + rest).split("\n>>> ", 1)
        verdict = verdict.split("\n", 1)[0].strip()
        line = None if verdict == "accept" else int(verdict.split()[1])
        out.append((name.strip(), source[1:] + "\n", line))
    return out


def valid_cases():
    """sema/valid.cases: programs GCC and slopcc must accept (### NAME, then source)."""
    text = read(os.path.join(CASES, "valid.cases"))
    return [(b.split("\n", 1)[0].strip(), b.split("\n", 1)[1])
            for b in re.split(r"^### ", text, flags=re.M)[1:]]


def valid(binary, cases):
    d = os.path.join(SCRATCH, os.path.basename(binary), "valid")
    os.makedirs(d, exist_ok=True)
    for name, source in cases:
        path = os.path.join(d, name + ".c")
        write(path, source)
        rc, out, err = run(binary, ["-fsyntax-only", path])
        check(rc == 0 and out == "" and err == "",
              "%s valid %s" % (os.path.basename(binary), name),
              "status %d\n--- stderr:\n%s" % (rc, err))
        rc, out, err = run(binary, ["--dump-types", path])
        check(rc == 0 and err == "" and out != "",
              "%s valid %s (--dump-types)" % (os.path.basename(binary), name),
              "status %d\n--- stderr:\n%s" % (rc, err))


def differences(binary, cases):
    d = os.path.join(SCRATCH, os.path.basename(binary), "differences")
    os.makedirs(d, exist_ok=True)
    for name, source, line in cases:
        path = os.path.join(d, name + ".c")
        write(path, source)
        rc, out, err = run(binary, ["-fsyntax-only", path])
        if line is None:
            ok = rc == 0 and out == "" and err == ""
        else:
            ok = rc == 1 and out == "" and err.startswith("%s:%d: error: " % (path, line))
        check(ok, "%s gcc-difference %s" % (os.path.basename(binary), name),
              "status %d\n--- stderr:\n%s" % (rc, err))


def generated(binary):
    name = os.path.basename(binary)
    d = os.path.join(SCRATCH, name)
    os.makedirs(d, exist_ok=True)

    def expect(tag, args, status, out=None, err=None, err_contains=None):
        rc, o, e = run(binary, args)
        ok = rc == status
        if out is not None:
            ok = ok and o == out
        if err is not None:
            ok = ok and e == err
        if err_contains is not None:
            ok = ok and err_contains in e and o == ""
        check(ok, "%s %s" % (name, tag), "status %d\n--- stdout:\n%s--- stderr:\n%s" %
              (rc, o[:2000], e[:2000]))

    def source(tag, text):
        p = os.path.join(d, tag + ".c")
        write(p, text)
        return p

    ok_c = source("ok", "#define V 7\nint v = V;\n")
    ok_types = "var 2 v: int [external, static, definition]\n  init @0: int\n    int 7: int = 7\n"
    expect("no mode", [ok_c], 2,
           err="slopcc: one of -E (preprocess), --dump-tree (parse), -fsyntax-only, "
               "--dump-types (analyse), -S (compile to assembly), -c (compile to an "
               "object) and --dump-ir is required; slopcc does not link: run slopld "
               "(docs/slopcc/README.md)\n" +
               USAGE)
    expect("-fsyntax-only", ["-fsyntax-only", ok_c], 0, out="", err="")
    expect("--dump-types", ["--dump-types", ok_c], 0, out=ok_types, err="")
    expect("-fsyntax-only -o", ["-fsyntax-only", "-o", os.path.join(d, "x"), ok_c], 2,
           err="slopcc: -o is not valid with -fsyntax-only (it writes no output)\n" + USAGE)
    expect("-E and -fsyntax-only", ["-E", "-fsyntax-only", ok_c], 2,
           err="slopcc: -E and -fsyntax-only cannot be combined\n" + USAGE)
    expect("--dump-types and --dump-tree", ["--dump-types", "--dump-tree", ok_c], 2,
           err="slopcc: --dump-types and --dump-tree cannot be combined\n" + USAGE)
    expect("-P with --dump-types", ["--dump-types", "-P", ok_c], 2,
           err="slopcc: -P is only valid with -E\n" + USAGE)
    # only -E reads assembly source, even where the file would also pass as C (D-214)
    ok_s = os.path.join(d, "ok.S")
    write(ok_s, "int v;\n")
    for mode in ("-fsyntax-only", "--dump-types"):
        expect("%s of a .S file" % mode, [mode, ok_s], 2, out="",
               err="slopcc: only -E reads assembly source (.S): %s\n" % ok_s + USAGE)
    expect("no input", ["-fsyntax-only"], 2, err="slopcc: no input file\n" + USAGE)
    expect("-D", ["--dump-types", "-DV=8", source("d", "int v = V;\n")], 0,
           out="var 1 v: int [external, static, definition]\n  init @0: int\n    int 8: int = 8\n",
           err="")
    out_file = os.path.join(d, "out.types")
    if os.path.exists(out_file):
        os.remove(out_file)
    expect("-o", ["--dump-types", "-o", out_file, ok_c], 0, out="", err="")
    check(os.path.exists(out_file) and read(out_file) == ok_types, name + " -o file content")
    os.remove(out_file)
    bad_c = source("bad", "int a[0];\n")
    expect("-o after an error", ["--dump-types", "-o", out_file, bad_c], 1, out="",
           err="%s:1: error: array size must be greater than zero (C17 6.7.6.2p1)\n" % bad_c)
    check(not os.path.exists(out_file), name + " no output file after an error")
    parse_c = source("parse-error", "int a[0];\nint b = ;\n")
    expect("parse errors stop before analysis", ["-fsyntax-only", parse_c], 1, out="",
           err="%s:2: error: expected an expression before ';'\n" % parse_c)

    # Aggregate nesting: 1024 levels are accepted (brace elision through all of them),
    # the 1025th is an error.
    chain = "struct s0 { int a; };\n" + "".join(
        "struct s%d { struct s%d m; };\n" % (i, i - 1) for i in range(1, DEPTH))
    p = source("nest-ok", chain + "struct s%d v = { 1 };\nint n = sizeof v;\n" % (DEPTH - 1))
    rc, o, e = run(binary, ["--dump-types", p])
    check(rc == 0 and e == "" and "init @0: int" in o and "var %d n" % (DEPTH + 2) in o,
          name + " brace elision through 1024 levels", "status %d\n%s" % (rc, e[:2000]))
    p = source("nest-limit", chain + "struct s%d { struct s%d m; };\n" % (DEPTH, DEPTH - 1))
    expect("nesting limit", ["-fsyntax-only", p], 1, out="",
           err="%s:%d: error: struct or union nested too deeply (limit 1024 levels)\n" %
           (p, DEPTH + 1))
    p = source("array-overflow", "int a[1ULL << 62][1ULL << 62];\n"
                                 "struct big { char x[0x4000000000000000]; char y[0x4000000000000000]; };\n")
    expect("array size overflow", ["-fsyntax-only", p], 1, out="",
           err="%s:1: error: array is too large (more than 9223372036854775807 bytes)\n"
               "%s:2: error: struct is too large\n" % (p, p))

    # 200,000 items of every input-controlled sequence the analysis walks (D-113: none
    # is walked recursively or from its head for each item)
    n = 200000
    p = source("switch", "int f(int x)\n{\n    switch (x) {\n" +
               "".join("case %d:;\n" % i for i in range(n)) +
               "    }\n    return -1;\n}\n")
    expect("switch with 200000 cases", ["-fsyntax-only", p], 0, out="", err="")
    p = source("switch-dup", "int f(int x)\n{\n    switch (x) {\n" +
               "".join("case %d:;\n" % i for i in range(n)) +
               "    case 77777: return 0;\n    }\n    return -1;\n}\n")
    p2 = source("case-run", "int f(int x)\n{\n    switch (x) {\n" +
                "".join("    case %d:\n" % i for i in range(n)) +
                "    default: return 1;\n    }\n    return 0;\n}\n")
    expect("one run of 200000 case labels", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("label-run", "void f(void)\n{\n" + "".join("l%d:\n" % i for i in range(n)) +
                "    ;\n    goto l199999;\n}\n")
    expect("one run of 200000 labels", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("else-if", "int f(int x)\n{\n    if (x)\n        ;\n" +
                "else if(x);\n" * (n - 1) + "    else\n        return -1;\n    return 0;\n}\n")
    expect("else-if chain of 200000 arms", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("typedefs", "typedef int T0;\n" + "".join(
        "typedef T%d T%d;\n" % (i - 1, i) for i in range(1, n)) +
        "T%d v = 1;\n_Static_assert(sizeof v == 4, \"size\");\n" % (n - 1))
    expect("chain of 200000 typedefs", ["-fsyntax-only", p2], 0, out="", err="")
    # the parser allows 16384 enumerators, members and 1024 parameters (docs/slopcc/README.md §5)
    p2 = source("enumerators", "enum e { A0,\n" + "".join(
        "A%d = A%d + 1,\n" % (i, i - 1) for i in range(1, 16384)) +
        "};\n_Static_assert(A16383 == 16383, \"last\");\n")
    expect("16384 enumerators each from the last", ["-fsyntax-only", p2], 0, out="",
           err="")
    p2 = source("redeclarations", "int x;\n" * n + "int x = 1;\n")
    expect("200000 redeclarations of an object", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("fn-redeclarations", "int f();\n" * n + "int f(int a) { return a; }\n")
    expect("200000 redeclarations of a function", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("parameters", "int f(" + ", ".join("int p%d" % i for i in range(1024)) +
                ");\nint f(" + ", ".join(["int"] * 1024) + ");\nint g(void) { return f(" +
                ", ".join(["1"] * 1024) + "); }\n")
    expect("1024 parameters compared and passed", ["-fsyntax-only", p2], 0, out="", err="")
    # 200,000 designated elements are 1.2 million tokens, more than the preprocessor's
    # token buffer holds in the 256 MiB arena (also with --dump-tree)
    p2 = source("designators", "int a[150000]={\n" + "".join(
        "[%d]=1,\n" % (149999 - i) for i in range(150000)) + "};\n")
    expect("150000 designated elements in reverse order", ["-fsyntax-only", p2], 0, out="",
           err="")
    # brace elision popping and pushing a frame at depth 16 for every element: the
    # frame stack must not be reallocated each time (it grew by 16 without a capacity)
    p2 = source("frame-oscillation", "struct U { int a; };\nstruct U x" + "[1]" * 15 +
                "[%d] = " % n + "{" * 16 + "1," * n + "}" * 16 + ";\n")
    expect("200000 elements elided at frame depth 16", ["-fsyntax-only", p2], 0, out="",
           err="")
    # _Generic: at most SEMA_MAX_GENERIC (1024) associations, compared pairwise
    assoc = ", ".join("int (*)[%d]: %d" % (i + 1, i) for i in range(1024))
    p2 = source("generic-1024", "int (*q)[7];\nint f(void) { return _Generic(q, %s); }\n"
                "_Static_assert(_Generic((int (*)[7])0, %s) == 6, \"selected\");\n" %
                (assoc, assoc))
    expect("_Generic with 1024 associations", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("generic-1025", "int (*q)[7];\nint f(void) { return _Generic(q, %s,\n"
                "default: 0); }\n" % assoc)
    expect("_Generic with 1025 associations", ["-fsyntax-only", p2], 1, out="",
           err="%s:3: error: more than 1024 associations in one _Generic selection\n" % p2)
    p2 = source("statements", "int f(int x)\n{\n" + "x++;\n" * n + "    return x;\n}\n")
    expect("200000 statements", ["-fsyntax-only", p2], 0, out="", err="")
    p2 = source("tentatives", "".join("int t%d;\n" % i for i in range(n)))
    expect("200000 tentative definitions", ["-fsyntax-only", p2], 0, out="", err="")
    expect("duplicate among 200000 cases", ["-fsyntax-only", p], 1, out="",
           err="%s:%d: error: duplicate case value 77777 (C17 6.8.4.2p3)\n" % (p, n + 4))
    p = source("labels", "void f(void)\n{\n" + "".join(
        "l%d: goto l%d;\n" % (i, n - 1 - i) for i in range(n)) + "}\n")
    expect("200000 labels and gotos", ["-fsyntax-only", p], 0, out="", err="")
    m = 16384
    p = source("members", "struct s {\n" + "".join("    int m%d;\n" % i for i in range(m)) +
               "};\nlong f(struct s *p)\n{\n    long t = 0;\n" +
               "".join("    t += p->m%d;\n" % i for i in range(m)) + "    return t;\n}\n")
    expect("16384 members accessed", ["-fsyntax-only", p], 0, out="", err="")
    p = source("member-init", "struct s {\n" + "".join("    int m%d;\n" % i for i in range(m)) +
               "} v = { 1, 2, .m16383 = 3, .m7 = 4 };\n"
               "_Static_assert(sizeof v == 65536, \"size\");\n")
    expect("16384 members initialized", ["-fsyntax-only", p], 0, out="", err="")
    # designators are found through the sorted member index, not by walking the members
    p = source("member-designators", "struct s {\n" + "".join("    int m%d;\n" % i for i in range(m)) +
               "} v = {\n" + "".join(".m%d = 1,\n" % ((i * 7919) % m) for i in range(100000)) +
               "};\n")
    expect("100000 designators into 16384 members", ["-fsyntax-only", p], 0, out="", err="")
    # overriding initializers in scattered order: each override is a search in the
    # element index, not a walk over the elements before it (sinit.c)
    forms = ["[%d].s.y = 1", "[%d] = { .l = 2 }", "[%d].s = { 3 }", "[%d].s.x = 4"]
    p = source("overrides", "struct pt { int x, y; };\nunion pu { struct pt s; long l; };\n"
               "union pu a[%d] = {\n" % m + "".join(
                   forms[i % 4] % ((i * 7919) % m) + ",\n" for i in range(50000)) + "};\n")
    expect("50000 overriding initializers into 16384 unions", ["-fsyntax-only", p], 0, out="",
           err="")
    # enumerators asked for one by one (struct sizes using the previous one) resume
    # where evaluation stopped instead of walking from the first
    p = source("enumerator-structs", "enum E { A0 = 0,\n" + "".join(
        "A%d = sizeof(struct S%d { char x[A%d + 1]; }),\n" % (i, i, i - 1)
        for i in range(1, m)) + "};\n_Static_assert(A16383 == 16383, \"last\");\n")
    expect("16384 enumerators sized by struct definitions", ["-fsyntax-only", p], 0, out="",
           err="")
    p = source("initializer", "int a[] = {\n" + "0,\n" * 200000 + "};\n"
               "_Static_assert(sizeof a == 800000, \"count\");\n")
    expect("200000-element initializer", ["-fsyntax-only", p], 0, out="", err="")


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-sema-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    for n in os.listdir(os.path.join(ROOT, CASES)):
        if n.endswith(".c"):
            print("slopcc-sema-test: FAIL: %s/%s: test inputs are NAME.c.in" % (CASES, n))
            return 1
    cases = constraint_cases()
    good = valid_cases()
    diff = difference_cases(os.path.join(CASES, "gcc-differences.cases"))
    ntypes = 0
    for b in BINARIES:
        ntypes = type_cases(b)
        constraints(b, cases)
        valid(b, good)
        differences(b, diff)
        generated(b)
    if failures:
        print("slopcc-sema-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-sema-test: PASS (%d checks: %d analysed-tree cases, %d constraint cases, %d "
          "valid programs, %d recorded differences from GCC and the generated cases, "
          "each on slopcc and slopcc-ubsan)" % (checks, ntypes, len(cases), len(good), len(diff)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
