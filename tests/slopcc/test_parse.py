#!/usr/bin/env python3
"""slopcc parser cases (make slopcc-parse-test; docs/slopcc/README.md §5).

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
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
BINARIES = [os.path.join(TOOLS_DIR, "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "parse")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "parse-cases")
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
           err="slopcc: one of -E (preprocess), --dump-tree (parse), -fsyntax-only, "
               "--dump-types (analyse), -S (compile to assembly), -c (compile to an "
               "object) and --dump-ir is required; slopcc does not link: run slopld "
               "(docs/slopcc/README.md)\n" +
               USAGE)
    expect("-P with --dump-tree", ["--dump-tree", "-P", ok_c], 2,
           err="slopcc: -P is only valid with -E\n" + USAGE)
    expect("-E and --dump-tree", ["-E", "--dump-tree", ok_c], 2,
           err="slopcc: -E and --dump-tree cannot be combined\n" + USAGE)
    expect("no input", ["--dump-tree"], 2, err="slopcc: no input file\n" + USAGE)
    # only -E reads assembly source, even where the file would also parse as C (D-214)
    ok_s = os.path.join(d, "ok.S")
    write(ok_s, "int v;\n")
    expect("--dump-tree of a .S file", ["--dump-tree", ok_s], 2, out="",
           err="slopcc: only -E reads assembly source (.S): %s\n" % ok_s + USAGE)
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
    # Every type specifier counter holds CC_MAX_TOKENS: a repeated specifier must stay
    # invalid after 255, when an unsigned char counter used to wrap to zero (issue #363).
    specifiers = [
        ("void", "two or more data types in declaration specifiers"),
        ("char", "two or more data types in declaration specifiers"),
        ("short", "invalid combination of 'short' and 'long'"),
        ("int", "two or more data types in declaration specifiers"),
        ("long", "'long long long' is too long"),
        ("float", "two or more data types in declaration specifiers"),
        ("double", "two or more data types in declaration specifiers"),
        ("signed", "duplicate 'signed' or 'unsigned'"),
        ("unsigned", "duplicate 'signed' or 'unsigned'"),
        ("_Bool", "two or more data types in declaration specifiers"),
        ("__int128", "two or more data types in declaration specifiers"),
        ("struct S", "two or more data types in declaration specifiers"),
        ("union U", "two or more data types in declaration specifiers"),
    ]
    for spec, message in specifiers:
        for n in (255, 256, 257, 258):
            limit("specifiers-%s-%d" % (spec.replace(" ", "-"), n),
                  " ".join([spec] * n) + " x;\n", message)
    p = os.path.join(d, "huge.c")
    write(p, "int a[] = {\n" + "0,\n" * 3000000 + "0 };\n")
    expect("memory limit", ["--dump-tree", p], 1, out="",
           err_contains="error: memory limit of 268435456 bytes exceeded")
    os.remove(p)
    deep_recursion(binary, d)
    sequences(binary, d)
    depth_boundaries(binary, d)
    linear(binary, d)


DEEP = 200000
NESTED = re.compile(r"^[^\n]*:1: error: [^\n]* nested too deeply \(limit 512 levels of nesting\)\n$")

# Every recursive construct of the parser (docs/slopcc/README.md §5, "Limits"): its opening
# text, the innermost text and its closing text. Each is repeated DEEP times (far past
# the nesting limit, inside the 16 MiB file limit); the parser must stop with one
# located "nested too deeply" diagnostic, never crash.
RECURSIVE = [
    ("parenthesis", "int x = ", "(", "1", ")", ";"),
    ("unary-minus", "int x = ", "- ", "1", "", ";"),
    ("not", "int x = ", "!", "1", "", ";"),
    ("complement", "int x = ", "~", "1", "", ";"),
    ("dereference", "int *p; int x = ", "*", "p", "", ";"),
    ("address", "int x; int *p = ", "& ", "x", "", ";"),
    ("increment", "int x; void f(void) { ", "++", "x", "", "; }"),
    ("sizeof-expression", "unsigned long x = ", "sizeof ", "1", "", ";"),
    ("sizeof-parenthesis", "unsigned long x = ", "sizeof(", "1", ")", ";"),
    ("sizeof-type", "unsigned long x = ", "sizeof(int[", "1", "])", ";"),
    ("alignof", "unsigned long x = ", "_Alignof(int[", "1", "])", ";"),
    ("cast", "int x = ", "(int)", "1", "", ";"),
    ("conditional", "int x = ", "1 ? 1 : ", "1", "", ";"),
    ("assignment", "int x; void f(void) { ", "x = ", "1", "", "; }"),
    ("compound-literal", "int x = ", "(int){", "1", "}", ";"),
    ("generic", "int x = ", "_Generic(", "1", ", int: 1)", ";"),
    ("call", "int f(int); int x = ", "f(", "1", ")", ";"),
    ("subscript", "int a[1]; int x = ", "a[", "0", "]", ";"),
    ("builtin", "int x = ", "__builtin_clzl(", "1", ")", ";"),
    ("offsetof", "struct S { int m[1]; }; unsigned long x = ",
     "__builtin_offsetof(struct S, m[", "0", "])", ";"),
    ("alignas", "", "_Alignas(", "int", ")", " char c;"),
    ("declarator", "int ", "(", "x", ")", ";"),
    ("parameters", "void f(", "void (*)(", "int", ")", ");"),
    ("initializer", "int x = ", "{", "1", "}", ";"),
    ("designator", "int a[1] = { [", "(", "0", ")", "] = 1 };"),
    ("struct", "", "struct { ", "int m;", " } m;", ""),
    ("enum-value", "enum { A = ", "(", "1", ")", " };"),
    ("attribute-argument", "int x __attribute__((aligned(", "(", "8", ")", "))); "),
    ("block", "void f(void) ", "{", ";", "}", ""),
    ("if", "void f(void) { ", "if (1) ", ";", "", " }"),
    ("while", "void f(void) { ", "while (1) ", ";", "", " }"),
    ("for", "void f(void) { ", "for (;;) ", ";", "", " }"),
    ("do", "void f(void) { ", "do ", ";", " while (1);", " }"),
    ("switch", "void f(void) { ", "switch (1) ", ";", "", " }"),
    ("asm-operand", "int x; void f(void) { __asm__(\"\" : : \"r\"(", "(", "x", ")", ")); }"),
    ("bit-field", "struct s { int b : ", "(", "1", ")", "; };"),
    ("static-assert", "_Static_assert(", "(", "1", ")", ", \"\");"),
    ("labelled", "void f(void) { ", "L: { ", ";", " }", " }"),
]


def deep_recursion(binary, d):
    name = os.path.basename(binary)
    for tag, head, open_, inner, close, tail in RECURSIVE:
        p = os.path.join(d, "deep-%s.c" % tag)
        write(p, head + open_ * DEEP + inner + close * DEEP + tail + "\n")
        rc, out, err = run(binary, ["--dump-tree", p])
        check(rc == 1 and out == "" and NESTED.match(err.replace(p, "")) is not None,
              "%s deep %s (%d levels)" % (name, tag, DEEP),
              "status %d\n--- stderr:\n%s" % (rc, err[:500]))
        os.remove(p)


# Sequences that are not nesting are read in loops and stay flat in the tree.
SEQUENCES = [
    ("else-if", "void f(int x) { if (x) ;", " else if (x) ;", " }", "  else if "),
    ("case-labels", "void f(int x) { switch (x) {", " case 1:", " ; } }", "  case "),
    ("labels", "void f(void) {", " L%d:", " ; }", "  label "),
]


def sequences(binary, d):
    name = os.path.basename(binary)
    n = 100000
    for tag, head, item, tail, marker in SEQUENCES:
        p = os.path.join(d, "seq-%s.c" % tag)
        body = "".join(item % i if "%d" in item else item for i in range(n))
        write(p, head + body + tail + "\n")
        rc, out, err = run(binary, ["--dump-tree", p])
        check(rc == 0 and err == "" and out.count(marker) == n,
              "%s sequence %s (%d)" % (name, tag, n),
              "status %d, %d markers\n--- stderr:\n%s" % (rc, out.count(marker), err[:500]))
        os.remove(p)


def depth_boundaries(binary, d):
    """The tree depth limit (1024) at its boundary for each kind of tree. `chain(k)`
    is an expression of depth k + 1."""
    name = os.path.basename(binary)

    def chain(k):
        return "0" + " + 0" * k

    cases = [
        # (tag, source for the accepted size, for the refused size, message)
        ("binary", "int x = %s;" % chain(1023), "int x = %s;" % chain(1024),
         "expression too complex (limit 1024 levels)"),
        ("designator", "int a[1] = { [%s] = 0 };" % chain(1020),
         "int a[1] = { [%s] = 0 };" % chain(1021), "initializer too complex (limit 1024 levels)"),
        ("offsetof", "struct S { int m[1]; }; unsigned long x = __builtin_offsetof(struct S, m[%s]);"
         % chain(1021), "struct S { int m[1]; }; unsigned long x = "
         "__builtin_offsetof(struct S, m[%s]);" % chain(1022),
         "expression too complex (limit 1024 levels)"),
        ("generic", "int x = _Generic(0, int: %s);" % chain(1021),
         "int x = _Generic(0, int: %s);" % chain(1022), "expression too complex (limit 1024 levels)"),
        ("pointer-type", "int %sx;" % ("*" * 1023), "int %sx;" % ("*" * 1024),
         "type too complex (limit 1024 levels)"),
        ("array-size", "int a[%s];" % chain(1022), "int a[%s];" % chain(1023),
         "type too complex (limit 1024 levels)"),
        ("cast", "int x = (int %s)0;" % ("*" * 1022), "int x = (int %s)0;" % ("*" * 1023),
         "expression too complex (limit 1024 levels)"),
        ("alignas", "_Alignas(int %s) char c;" % ("*" * 1022),
         "_Alignas(int %s) char c;" % ("*" * 1023), "_Alignas too complex (limit 1024 levels)"),
    ]
    for tag, ok_src, bad_src, message in cases:
        p = os.path.join(d, "depth-%s.c" % tag)
        write(p, ok_src + "\n")
        rc, out, err = run(binary, ["--dump-tree", p])
        check(rc == 0 and err == "", "%s depth %s at the limit" % (name, tag),
              "status %d\n--- stderr:\n%s" % (rc, err[:500]))
        write(p, bad_src + "\n")
        rc, out, err = run(binary, ["--dump-tree", p])
        check(rc == 1 and out == "" and err == "%s:1: error: %s\n" % (p, message),
              "%s depth %s past the limit" % (name, tag), "status %d\n--- stderr:\n%s" % (rc, err[:500]))
        os.remove(p)


def linear(binary, d):
    """Inputs that took quadratic time before: long _Alignas and attribute lists (each
    item used to walk the list). Linear now; quadratic time would exceed TIMEOUT."""
    name = os.path.basename(binary)
    for tag, src, marker in [
        ("alignas", "_Alignas(1) " * 200000 + "char c;\n", "_Alignas(1) "),
        ("attributes", "void f(void)" + " __attribute__((noreturn))" * 200000 + ";\n",
         "noreturn"),
        ("specifier-attributes", "__attribute__((noinline)) " * 200000 + "void g(void);\n",
         "noinline"),
    ]:
        p = os.path.join(d, "linear-%s.c" % tag)
        write(p, src)
        rc, out, err = run(binary, ["--dump-tree", p])
        check(rc == 0 and err == "" and out.count(marker) == 200000,
              "%s linear %s (200000)" % (name, tag), "status %d\n--- stderr:\n%s" % (rc, err[:500]))
        os.remove(p)


# The parser's source files and the two recursions that need no level of their own:
# parse_binary calls itself once per precedence level (at most 10 between two
# parse_cast calls), and parse_declaration calls function_definition only at file
# scope, so a definition never nests in a definition.
PARSER_SOURCES = ["builtin.c", "decl.c", "expr.c", "gnu.c", "init.c", "literal.c",
                  "parse.c", "stmt.c", "tag.c", "type.c"]
COUNTING = ["declarator", "function_suffix", "init_list", "parse_alignas", "parse_assign",
            "parse_cast", "parse_cond", "parse_const_expr", "parse_statement",
            "parse_type_name", "parse_unary", "struct_body"]
BOUNDED_CYCLES = [["parse_binary"], ["function_definition", "parse_compound",
                                     "parse_declaration"]]
FUNCTION = re.compile(r"^(?:static )?[a-z_][a-z_0-9 ]*[ *]([a-z_][a-z_0-9]*)\(([^;{]*?)\)\n"
                      r"\{(.*?)^\}", re.S | re.M)


def recursion_counted():
    """Every cycle of the parser's call graph passes through a call made while a level
    of nesting is counted — between a function's enter() (CC_MAX_NEST) and its last
    leave() — apart from BOUNDED_CYCLES: the C stack is then bounded by construction
    (docs/slopcc/README.md §5, Limits). Calls before enter() or after the last leave() do not
    count, so a function that counts only on some paths does not hide a cycle."""
    bodies = {}
    for name in PARSER_SOURCES:
        text = re.sub(r"/\*.*?\*/", "", read(os.path.join("slopcc", name)), flags=re.S)
        for m in FUNCTION.finditer(text):
            bodies[m.group(1)] = m.group(3)
    counting = sorted(f for f, b in bodies.items() if "enter(p," in b)
    graph = {}
    for f, b in bodies.items():
        start = b.find("enter(p,")
        end = b.rfind("leave(p);")
        if start >= 0 and end > start:
            b = b[:start] + b[end:]  # only the calls outside the counted region
        graph[f] = {c for c in re.findall(r"\b([a-z_][a-z_0-9]*)\s*\(", b) if c in bodies}
    # strongly connected components (Tarjan, iterative) of the uncounted calls
    index, low, stack, on, cycles = {}, {}, [], set(), []
    for root in sorted(graph):
        if root in index:
            continue
        work = [(root, iter(sorted(graph[root])))]
        index[root] = low[root] = len(index)
        stack.append(root)
        on.add(root)
        while work:
            v, it = work[-1]
            w = next(it, None)
            if w is None:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[v])
                if low[v] == index[v]:
                    comp = []
                    while True:
                        x = stack.pop()
                        on.discard(x)
                        comp.append(x)
                        if x == v:
                            break
                    if len(comp) > 1 or v in graph[v]:
                        cycles.append(sorted(comp))
            elif w not in index:
                index[w] = low[w] = len(index)
                stack.append(w)
                on.add(w)
                work.append((w, iter(sorted(graph[w]))))
            elif w in on:
                low[v] = min(low[v], index[w])
    check(len(bodies) > 100 and counting == COUNTING,
          "recursion: call graph read (%d functions)" % len(bodies),
          "functions calling enter(): %r" % counting)
    check(sorted(cycles) == sorted(BOUNDED_CYCLES), "recursion: every cycle counts a level",
          "cycles of uncounted calls: %r" % sorted(cycles))
    return len(counting)


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-parse-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    counting = recursion_counted()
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
          "generated cases, each on slopcc and slopcc-ubsan; every recursion through one of "
          "%d counting functions)" % (checks, ntrees, len(cases), counting))
    return 0


if __name__ == "__main__":
    sys.exit(main())
