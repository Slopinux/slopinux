#!/usr/bin/env python3
"""slopcc parser cases (make slopcc-parse-test; docs/SLOPCC.md §5).

Run on build/bin/slopcc and on its UBSan trap build build/bin/slopcc-ubsan, from the
repository root:

  tests/slopcc/parse/NAME.c.in  parsed with `slopcc --dump-tree` and compared with
      NAME.tree   the exact tree dump, exit status 0, nothing on standard error
      NAME.err    the exact diagnostics, exit status 1, nothing on standard output
  tests/slopcc/parse/malformed.cases
      malformed translation units, each `### NAME`, its source, then `>>>` and the
      exact diagnostics (FILE stands for the case's path); each must end with exit
      status 1 and no output

and generated cases: the command line of the parse mode, -o, and every parser limit
(nesting of expressions, statements, declarators, initializers, struct definitions and
parameter lists; expression and type tree depth; parameters, arguments, members,
enumerators; a translation unit larger than the memory limit).

Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
BINARIES = [os.path.join(BUILD, "bin", "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "parse")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "parse-cases")
TIMEOUT = 300
USAGE = ("usage: slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n"
         "       slopcc --dump-tree [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n"
         "       slopcc -fsyntax-only [-I dir] [-D name[=value]] [-U name] file.c\n"
         "       slopcc --dump-types [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n")
NEST = 512

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-parse-test: FAIL: %s" % what)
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


def tree_cases(binary):
    names = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                   if n.endswith(".c.in"))
    for name in names:
        base = os.path.join(CASES, name)
        tag = "%s %s" % (os.path.basename(binary), name)
        rc, out, err = run(binary, ["--dump-tree", base + ".c.in"])
        if os.path.exists(os.path.join(ROOT, base + ".tree")):
            want = read(base + ".tree")
            check(rc == 0 and err == "" and out == want, tag,
                  "status %d\n--- stderr:\n%s--- stdout:\n%s--- expected:\n%s" % (rc, err, out, want))
        elif os.path.exists(os.path.join(ROOT, base + ".err")):
            want = read(base + ".err")
            check(rc == 1 and out == "" and err == want, tag,
                  "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))
        else:
            check(False, tag, "no .tree or .err file")
    return len(names)


def malformed_cases():
    text = read(os.path.join(CASES, "malformed.cases"))
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        if "\n>>>\n" not in "\n" + rest:
            raise SystemExit("slopcc-parse-test: malformed.cases: %s has no >>> line" % name)
        source, expected = ("\n" + rest).split("\n>>>\n", 1)
        out.append((name.strip(), source[1:] + ("\n" if source[1:] else ""), expected))
    return out


def malformed(binary, cases):
    d = os.path.join(SCRATCH, os.path.basename(binary))
    os.makedirs(d, exist_ok=True)
    for name, source, expected in cases:
        path = os.path.join(d, name + ".c")
        write(path, source)
        rc, out, err = run(binary, ["--dump-tree", path])
        want = expected.replace("FILE", path)
        check(rc == 1 and out == "" and err == want, "%s malformed %s" % (os.path.basename(binary), name),
              "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))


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
        check(ok, "%s %s" % (name, tag), "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, o, e[:2000]))

    def limit(tag, source, message, line=1):
        p = os.path.join(d, tag + ".c")
        write(p, source)
        expect("limit " + tag, ["--dump-tree", p], 1, out="",
               err="%s:%d: error: %s\n" % (p, line, message))

    ok_c = os.path.join(d, "ok.c")
    write(ok_c, "#define V 7\nint v = V;\n")
    expect("no mode", [ok_c], 2,
           err="slopcc: only -E (preprocess), --dump-tree (parse), -fsyntax-only and "
               "--dump-types (analyse) are implemented; compiling is not (docs/SLOPCC.md)\n" +
               USAGE)
    expect("-P with --dump-tree", ["--dump-tree", "-P", ok_c], 2,
           err="slopcc: -P is only valid with -E\n" + USAGE)
    expect("-E and --dump-tree", ["-E", "--dump-tree", ok_c], 2,
           err="slopcc: -E and --dump-tree cannot be combined\n" + USAGE)
    expect("no input", ["--dump-tree"], 2, err="slopcc: no input file\n" + USAGE)
    expect("ok", ["--dump-tree", ok_c], 0, out="var 2 v: int\n  = 7\n", err="")
    w_c = os.path.join(d, "w.c")
    write(w_c, "int w = W;\n")
    expect("-D", ["--dump-tree", "-DW=8u", w_c], 0, out="var 1 w: int\n  = 8:unsigned int\n", err="")
    out_file = os.path.join(d, "out.tree")
    if os.path.exists(out_file):
        os.remove(out_file)
    expect("-o", ["--dump-tree", "-o", out_file, ok_c], 0, out="", err="")
    check(os.path.exists(out_file) and open(out_file).read() == "var 2 v: int\n  = 7\n",
          name + " -o file content")
    bad_c = os.path.join(d, "bad.c")
    write(bad_c, "int x = ;\n")
    os.remove(out_file)
    expect("-o after an error", ["--dump-tree", "-o", out_file, bad_c], 1, out="",
           err="%s:1: error: expected an expression before ';'\n" % bad_c)
    check(not os.path.exists(out_file), name + " no output file after an error")

    deep = NEST // 2 + 50
    limit("parentheses", "int x = " + "(" * deep + "1" + ")" * deep + ";\n",
          "expression nested too deeply (limit 512 levels of nesting)")
    limit("unary", "int x = " + "- " * (NEST + 10) + "1;\n",
          "expression nested too deeply (limit 512 levels of nesting)")
    limit("blocks", "void f(void)\n" + "{" * (NEST + 10) + "}" * (NEST + 10) + "\n",
          "statement nested too deeply (limit 512 levels of nesting)", 2)
    limit("declarators", "int " + "(" * (NEST + 10) + "x" + ")" * (NEST + 10) + ";\n",
          "declarator nested too deeply (limit 512 levels of nesting)")
    limit("initializers", "int x = " + "{" * (NEST + 10) + "1" + "}" * (NEST + 10) + ";\n",
          "initializer nested too deeply (limit 512 levels of nesting)")
    limit("structs", "".join("struct s%d {\n" % i for i in range(NEST + 10)),
          "struct or union definition nested too deeply (limit 512 levels of nesting)", 513)
    limit("parameters-nested", "void f(" + "void (*)(" * (NEST // 2) + "int" + ")" * (NEST // 2) + ");\n",
          "declarator nested too deeply (limit 512 levels of nesting)")
    limit("expression-tree", "int x = 1" + " + 1" * 1100 + ";\n",
          "expression too complex (limit 1024 levels)")
    limit("type-tree", "int " + "*" * 1100 + "x;\n", "type too complex (limit 1024 levels)")
    limit("typedef-chain", "typedef int *t0;\n" + "".join(
          "typedef t%d *t%d;\n" % (i, i + 1) for i in range(1100)),
          "type too complex (limit 1024 levels)", 1024)
    limit("parameters", "void f(" + ", ".join("int p%d" % i for i in range(1025)) + ");\n",
          "more than 1024 parameters")
    limit("arguments", "int f(int);\nint x = f(" + ", ".join("1" for _ in range(1025)) + ");\n",
          "more than 1024 arguments in a call", 2)
    limit("members", "struct s {\n" + "".join("int m%d;\n" % i for i in range(16385)) + "};\n",
          "more than 16384 members in one struct or union", 16386)
    limit("enumerators", "enum e {\n" + "".join("E%d,\n" % i for i in range(16385)) + "};\n",
          "more than 16384 enumerators in one enum", 16386)
    p = os.path.join(d, "huge.c")
    write(p, "int a[] = {\n" + "0,\n" * 3000000 + "0 };\n")
    expect("memory limit", ["--dump-tree", p], 1, out="",
           err_contains="error: memory limit of 268435456 bytes exceeded")
    os.remove(p)


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-parse-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    cases = malformed_cases()
    ntrees = 0
    for b in BINARIES:
        ntrees = tree_cases(b)
        malformed(b, cases)
        generated(b)
    if failures:
        print("slopcc-parse-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-parse-test: PASS (%d checks: %d tree cases, %d malformed inputs and the "
          "generated cases, each on slopcc and slopcc-ubsan)" % (checks, ntrees, len(cases)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
