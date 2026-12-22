#!/usr/bin/env python3
"""slopcc preprocessor cases (make slopcc-test; docs/slopcc/README.md "Tests").

Every tests/slopcc/cases/NAME.c.in (C source) and NAME.S (assembly source, D-214; the
mode depends on the name, so no .in) is preprocessed with `slopcc -E -P` (no -P when
NAME.args contains @markers; other words of NAME.args are extra arguments, split like
a shell would) from the repository root, by build/bin/slopcc and by its UBSan trap
build build/bin/slopcc-ubsan, and compared with:

  NAME.out   exact standard output, exit status 0, nothing on standard error
  NAME.tok   the same preprocessing tokens (white space ignored), status 0
  NAME.err   exact standard error, exit status 1, nothing on standard output

The C17 6.10.3.5 examples use .tok files holding the standard's own results. Every
case that is accepted is also read back: its `slopcc -E` output (with line markers),
preprocessed again, must give the same tokens (the -E output is re-readable). The -E -P
output of every accepted NAME.S must also be that of `$CC -E -P` with the build's
options, line by line, apart from indentation, repeated spaces and empty lines. Further
cases are generated here: command-line usage, -o, bytes phases 1-2 reject, the limits
(file size, #include depth, #include count, #if depth, macro parameters, argument
nesting, expression depth, runaway expansion, error count) and include sources that
are not regular files. Two limits cannot be reached through the command line and are
tested in-process by slopcc-pp-fuzz instead: the macro expansion count (the 256 MiB
memory cap stops every input first) and "macro replacement list too long" (see
docs/slopcc/README.md, "Memory and limits").
"""

import os
import re
import shlex
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import pptokens  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
BINARIES = [os.path.join(TOOLS_DIR, "slopcc"), os.path.join(BUILD, "bin", "slopcc-ubsan")]
CASES = os.path.join("tests", "slopcc", "cases")
SCRATCH = os.path.join(BUILD, "test", "slopcc")
TIMEOUT = 300
CC = os.environ.get("CC", "gcc")
CFLAGS = os.environ.get("CFLAGS", "-std=c17")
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

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-test: FAIL: %s" % what)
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
    mode = "wb" if isinstance(data, bytes) else "w"
    with open(path, mode) as f:
        f.write(data)


def case_files(binary):
    sources = sorted(n for n in os.listdir(os.path.join(ROOT, CASES))
                     if n.endswith((".c.in", ".S")))
    for source in sources:
        name = source[:-len(".S" if source.endswith(".S") else ".c.in")]
        base = os.path.join(CASES, name)
        source = os.path.join(CASES, source)
        tag = "%s %s" % (os.path.basename(binary), name)
        args = []
        markers = False
        if os.path.exists(os.path.join(ROOT, base + ".args")):
            for word in shlex.split(read(base + ".args")):
                if word == "@markers":
                    markers = True
                else:
                    args.append(word)
        cmd = ["-E"] + ([] if markers else ["-P"]) + args + [source]
        rc, out, err = run(binary, cmd)
        if rc == 0:
            read_back(binary, tag, args, source)
            if source.endswith(".S"):
                same_as_gcc(tag, args, source, out)
        if os.path.exists(os.path.join(ROOT, base + ".out")):
            want = read(base + ".out")
            check(rc == 0 and err == "" and out == want, tag,
                  "status %d\n--- stderr:\n%s--- stdout:\n%s--- expected:\n%s" % (rc, err, out, want))
        elif os.path.exists(os.path.join(ROOT, base + ".tok")):
            want = pptokens.tokens(read(base + ".tok"))
            got = pptokens.tokens(out)
            i = pptokens.first_difference(got, want)
            check(rc == 0 and err == "" and i is None, tag,
                  "status %d, stderr %r\n%s" % (rc, err, "" if i is None else
                                                 pptokens.describe(got, want, i, "slopcc", "expected")))
        elif os.path.exists(os.path.join(ROOT, base + ".err")):
            want = read(base + ".err")
            check(rc == 1 and out == "" and err == want, tag,
                  "status %d\n--- stdout:\n%s--- stderr:\n%s--- expected:\n%s" % (rc, out, err, want))
        else:
            check(False, tag, "no .out, .tok or .err file")
    return len(sources)


def build_cflags():
    return [f for f in shlex.split(CFLAGS) if f not in ("-MMD", "-MP")]


def same_as_gcc(tag, args, source, out):
    """`out`, the -E -P output of an assembly source, has $(CC)'s lines: unlike the token
    comparison of slopcc-diff this sees a space between '$' and what follows it."""
    g = subprocess.run([CC] + build_cflags() + ["-E", "-P"] + args + [source], cwd=ROOT,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    want, got = ([" ".join(line.split()) for line in text.splitlines() if line.strip()]
                 for text in (g.stdout.decode("utf-8", "replace"), out))
    check(g.returncode == 0 and got == want, "%s (%s -E)" % (tag, CC),
          "status %d %s\n--- slopcc:\n%s\n--- %s:\n%s" % (
              g.returncode, g.stderr.decode("utf-8", "replace"), "\n".join(got), CC,
              "\n".join(want)))


def read_back(binary, tag, args, source):
    """The -E output of `source` (with markers), preprocessed again, gives the same tokens."""
    d = os.path.join(SCRATCH, os.path.basename(binary), "read-back")
    os.makedirs(d, exist_ok=True)
    name = os.path.basename(source)
    if not name.endswith(".S"):  # assembly output is read back as assembly source
        name = name[:-len(".in")] + ".i"
    first = os.path.join(d, name)
    rc1, out1, err1 = run(binary, ["-E", "-o", first] + args + [source])
    rc2, out2, err2 = run(binary, ["-E", first])
    a = pptokens.tokens(read(first)) if rc1 == 0 else []
    b = pptokens.tokens(out2)
    i = pptokens.first_difference(b, a)
    check(rc1 == 0 and rc2 == 0 and err2 == "" and i is None, tag + " (read back)",
          "status %d/%d, stderr %r%r\n%s" % (rc1, rc2, err1, err2, "" if i is None else
                                             pptokens.describe(b, a, i, "again", "first")))


# The literal values (prefix, quote and value with escapes decoded) and the #line file
# name of the trigraph-splice case, in output order (C17 5.1.1.2 phases 1-2).
TRIGRAPH_VALUES = [
    '"??="', '"??("', '"??/"', '"??)"', "\"??'\"", '"??<"', '"??!"', '"??>"', '"??-"',
    '"a??/n"', '"???="', '"??="', '"\\??="', "'??='", "'??'", 'L"??="', 'u8"??="',
    "U'??-'", '"??="', '""??=""', '"??="', '"x??=y.c"', '"??="', '"??)"',
]
TRIGRAPH_FILE = "x??=y.c"
# The trigraph-file-name case: each name is also the value of the __FILE__ after it.
TRIGRAPH_NAMES = ["a??=", "b??(", "c??/", "d??)", "e??'", "f??<", "g??!", "h??>", "i??-",
                  "j???=x", "k?=??"]
TWO_PASS_CASES = [
    ("trigraph-splice", TRIGRAPH_VALUES, [TRIGRAPH_FILE]),
    ("trigraph-file-name", ['"%s"' % n for n in TRIGRAPH_NAMES], TRIGRAPH_NAMES),
]
_SIMPLE_ESCAPES = {"'": "'", '"': '"', "?": "?", "\\": "\\", "a": "\a", "b": "\b",
                   "f": "\f", "n": "\n", "r": "\r", "t": "\t", "v": "\v"}
_MARKER_NAME = re.compile(r'^#\s*(?:line\s+)?[0-9]+\s+("(?:[^"\\]|\\.)*")')


def literal_value(spelling):
    """A string literal or character constant with its escape sequences decoded (no
    translation phase 1: the spelling is a token's, as -E output holds it)."""
    q = spelling.index(spelling[-1])
    body, out, i = spelling[q + 1:-1], [], 0
    while i < len(body):
        if body[i] != "\\":
            out.append(body[i])
            i += 1
        elif body[i + 1] in _SIMPLE_ESCAPES:
            out.append(_SIMPLE_ESCAPES[body[i + 1]])
            i += 2
        elif body[i + 1] in "01234567":
            j = i + 1
            while j < len(body) and j < i + 4 and body[j] in "01234567":
                j += 1
            out.append(chr(int(body[i + 1:j], 8)))
            i = j
        elif body[i + 1] == "x":
            j = i + 2
            while j < len(body) and body[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(chr(int(body[i + 2:j], 16)))
            i = j
        else:  # not a C17 escape sequence: kept as spelled, so the values differ
            out.append(body[i:i + 2])
            i += 2
    return spelling[:q + 1] + "".join(out) + spelling[-1]


def literal_values(text):
    """The values of the literals of preprocessed text and the file names of its line
    markers (slopcc's `#line N "F"` and GCC's `# N "F"`)."""
    values = [literal_value(t) for t, _ in pptokens.tokens(text) if t[-1] in "'\""]
    names = [literal_value(m.group(1))[1:-1] for m in map(_MARKER_NAME.match, text.split("\n"))
             if m]
    return values, names


def two_pass_values(binary):
    """The -E output of each TWO_PASS_CASES case, preprocessed again by slopcc and by $(CC)
    with the build's options, keeps every literal's value and the #line file names."""
    for name, want_values, want_names in TWO_PASS_CASES:
        base = os.path.join(CASES, name)
        tag = "%s %s two passes" % (os.path.basename(binary), name)
        d = os.path.join(SCRATCH, os.path.basename(binary), "two-pass")
        os.makedirs(d, exist_ok=True)
        first = os.path.join(d, name + ".i")
        args = [w for w in shlex.split(read(base + ".args")) if w != "@markers"]
        rc1, _, err1 = run(binary, ["-E", "-o", first] + args + [base + ".c.in"])
        rc2, out2, err2 = run(binary, ["-E", first])
        g = subprocess.run([CC] + build_cflags() + ["-E", "-x", "c", first], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        passes = [("first", rc1, err1, read(first) if rc1 == 0 else ""),
                  ("slopcc again", rc2, err2, out2),
                  (CC + " -E", g.returncode, g.stderr.decode("utf-8", "replace"),
                   g.stdout.decode("utf-8", "replace"))]
        for what, rc, err, text in passes:
            values, names = literal_values(text)
            check(rc == 0 and err == "" and values == want_values and
                  all(n in names for n in want_names), "%s (%s)" % (tag, what),
                  "status %d, stderr %r\n  values: %s\n  wanted: %s\n  marker file names: %s"
                  "\n  wanted among them: %s" % (rc, err, values, want_values, names, want_names))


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
            ok = ok and err_contains in e
        check(ok, "%s %s" % (name, tag), "status %d\n--- stdout:\n%s--- stderr:\n%s" % (rc, o, e))
        return rc, o, e

    ok_c = os.path.join(d, "ok.c")
    write(ok_c, "#define V 7\nint v = V;\n")

    # Command line.
    expect("no arguments", [], 2,
           err="slopcc: one of -E (preprocess), --dump-tree (parse), -fsyntax-only, "
               "--dump-types (analyse), -S (compile to assembly), -c (compile to an "
               "object) and --dump-ir is required; slopcc does not link: run slopld "
               "(docs/slopcc/README.md)\n" +
               USAGE)
    expect("no -E", [ok_c], 2, err_contains="one of -E (preprocess), --dump-tree (parse), "
           "-fsyntax-only, --dump-types (analyse), -S (compile to assembly), -c (compile to "
           "an object) and --dump-ir is required")
    expect("no input", ["-E"], 2, err="slopcc: no input file\n" + USAGE)
    expect("unknown option", ["-E", "-q", ok_c], 2, err="slopcc: unknown option: -q\n" + USAGE)
    expect("unknown long option", ["-E", "-std=c17", ok_c], 2, err_contains="unknown option: -std=c17")
    expect("two inputs", ["-E", ok_c, ok_c], 2, err_contains="more than one input file")
    expect("two -o", ["-E", "-o", "a", "-o", "b", ok_c], 2, err_contains="more than one -o")
    expect("bad -D", ["-E", "-D", "3x", ok_c], 2, err_contains="-D needs a macro name: 3x")
    expect("bad -U", ["-E", "-U", "a=b", ok_c], 2, err_contains="-U takes a single identifier: a=b")
    expect("-I without value", ["-E", ok_c, "-I"], 2, err_contains="missing value for option: -I")
    expect("standard input", ["-E", "-"], 2, err_contains="reading standard input is not supported")
    expect("new-line in -D", ["-E", "-DA=1\n2", ok_c], 2, err_contains="new-line in a macro option")
    expect("unterminated comment in -D", ["-E", "-DA=1", "-DB=/*", ok_c], 1,
           err="<command line>:2: error: unterminated comment\n", out="")
    expect("missing input", ["-E", os.path.join(d, "missing.c")], 1,
           err="slopcc: error: cannot open %s: No such file or directory\n" % os.path.join(d, "missing.c"))
    expect("ok", ["-E", "-P", ok_c], 0, out="int v = 7;\n", err="")
    expect("ok with markers", ["-E", ok_c], 0, out='#line 2 "%s"\nint v = 7;\n' % ok_c, err="")

    # -o writes the file; an input error leaves no output file.
    out_file = os.path.join(d, "out.i")
    if os.path.exists(out_file):
        os.remove(out_file)
    expect("-o", ["-E", "-P", "-o", out_file, ok_c], 0, out="", err="")
    check(os.path.exists(out_file) and open(out_file).read() == "int v = 7;\n",
          name + " -o file content")
    bad_c = os.path.join(d, "bad.c")
    write(bad_c, "#error stop\n")
    os.remove(out_file)
    expect("-o after an error", ["-E", "-o", out_file, bad_c], 1,
           err="%s:1: error: #error stop\n" % bad_c, out="")
    check(not os.path.exists(out_file), name + " no output file after an error")

    # Assembly source is a main file named *.S and nothing else (D-214).
    p = os.path.join(d, "empty.S")
    write(p, "#define E\n#define F()\n#define G(x) x\n#define P(x,y) x y\n"
             ".text\njmp E.L\njmp F().L\nP(jmp,).L\nG(jmp F()).L\n"
             "G(jmp)P(,).L\nG(jmp)G(P(,)).L\nG(jmp)G(E E).L\n"
             "G(jmp)G(E .L)\n.L:\nret\n")
    rc, text, err = run(binary, ["-E", "-P", p])
    same_as_gcc(name + " empty macros", [], p, text)
    obj = subprocess.run([CC, "-x", "assembler", "-c", "-o", os.path.join(d, "empty.o"), "-"],
                         input=text, text=True, capture_output=True, timeout=TIMEOUT)
    check(rc == 0 and obj.returncode == 0 and text.count("jmp .L") == 8,
          name + " assemble empty expansions", err + text + obj.stderr)
    asm = "#define N 5\n$N __ASSEMBLER__\n"
    for base in ("asm.S", "asm.c.S"):
        p = os.path.join(d, base)
        write(p, asm)
        expect("assembly source " + base, ["-E", "-P", p], 0, out="$5 1\n", err="")
    for base in ("asm.c", "asm.s", "asm.sx", "asm.S.c", "asmS"):
        p = os.path.join(d, base)
        write(p, asm)
        expect("not assembly source " + base, ["-E", "-P", p], 1, out="",
               err="%s:2: error: '$' in an identifier is not supported\n" % p)

    # The -E writer's spacing does not depend on the length of the tokens: what stands
    # together in the source stays together, and what macro replacement puts together but
    # would lex differently is kept apart.
    for n in (1, 125, 126, 127, 128, 129, 130, 5000):
        ident, num, string = "n" * n, "1" * n, '"%s"' % ("s" * n)
        joined = ["$" + string, "." + ident, ".L" + ident + ":", "%" + ident, "(" + ident,
                  "-" + num, "," + ident, "(" + string, ident + ",", num + ")", string + ",",
                  ident + string, string + string, string + ident, num + "e+("]
        apart = [(ident, ident), (ident, num), (num, ident), (num, num), (num + "e", "+"),
                 (num, ".1"), (".", "." + num), ("L", string), ("u8", string), ("\\", "u" + ident)]
        text = "#define G(x) x\n" + "\n".join(joined + ["G(%s)G(%s)" % p for p in apart]) + "\n"
        want = "\n".join(joined + ["%s %s" % p for p in apart]) + "\n"
        for ext in ("c", "S"):
            p = os.path.join(d, "long." + ext)
            write(p, text)
            expect("spacing of %d-byte tokens in .%s" % (n, ext), ["-E", "-P", p], 0, out=want,
                   err="")

    # Phases 1-2.
    p = os.path.join(d, "nul.c")
    write(p, b"int a;\n\0\n")
    expect("NUL byte", ["-E", p], 1, err="%s:2: error: null character in source file\n" % p)
    p = os.path.join(d, "cr.c")
    write(p, b"a\rb\n")
    expect("lone CR", ["-E", p], 1,
           err="%s:1: error: carriage return not followed by a new-line\n" % p)
    p = os.path.join(d, "crlf.c")
    write(p, b"#define X 1\r\nX \\\r\nY\r\n")
    expect("CR LF", ["-E", "-P", p], 0, out="1 Y\n", err="")
    p = os.path.join(d, "nonl.c")
    write(p, b"#define X 2\nX")
    expect("no final new-line", ["-E", "-P", p], 0, out="2\n", err="")
    p = os.path.join(d, "splice-eof.c")
    write(p, b"a \\\n")
    expect("backslash-newline at EOF", ["-E", p], 1,
           err="%s:1: error: backslash-newline at end of file\n" % p)
    p = os.path.join(d, "backslash-eof.c")
    write(p, b"a \\")
    expect("backslash at EOF without a new-line", ["-E", p], 1,
           err="%s:1: error: backslash at end of file\n" % p)
    p = os.path.join(d, "empty.c")
    write(p, b"")
    expect("empty file", ["-E", p], 0, out="", err="")

    # Limits and hostile input.
    p = os.path.join(d, "huge.c")
    write(p, b"\n" * (16 * 1024 * 1024 + 1))
    expect("file over 16 MiB", ["-E", p], 1,
           err="slopcc: error: %s: larger than the limit of 16777216 bytes\n" % p)
    os.remove(p)
    p = os.path.join(d, "if-depth.c")
    write(p, "#if 1\n" * 300 + "#endif\n" * 300)
    expect("#if depth", ["-E", p], 1, err="%s:257: error: #if nested too deeply (limit 256)\n" % p)
    write(os.path.join(d, "empty.h"), "")
    p = os.path.join(d, "includes.c")
    write(p, '#include "empty.h"\n' * 4097)
    expect("#include count", ["-E", p], 1,
           err="%s:4097: error: more than 4096 #include directives executed\n" % p)
    p = os.path.join(d, "params.c")
    names = ["p%d" % i for i in range(257)]
    write(p, "#define ok(%s) p255\nok(%s)\n#define m(%s) p0\n" % (
        ", ".join(names[:256]), ",".join(str(i) for i in range(256)), ", ".join(names)))
    expect("macro parameters", ["-E", p], 1,
           err="%s:3: error: more than 256 macro parameters\n" % p)
    p = os.path.join(d, "arg-depth.c")
    write(p, "#define f(x) x\n" + "f(" * 300 + "1" + ")" * 300 + "\n")
    expect("argument nesting", ["-E", p], 1,
           err="%s:2: error: macro arguments nested too deeply (limit 256)\n" % p)
    p = os.path.join(d, "expr-depth.c")
    write(p, "#if " + "(" * 300 + "1" + ")" * 300 + "\n#endif\n")
    expect("expression depth", ["-E", p], 1,
           err="%s:1: error: expression nested too deeply in #if expression\n" % p)
    p = os.path.join(d, "blowup.c")
    write(p, "".join("#define m%d m%d m%d\n" % (i, i + 1, i + 1) for i in range(60)) + "m0\n")
    start = time.monotonic()
    expect("runaway expansion", ["-E", p], 1, err_contains="error: memory limit of 268435456 bytes exceeded")
    print("slopcc-test: %s runaway expansion stopped after %.1f s" % (name, time.monotonic() - start))
    p = os.path.join(d, "many-errors.c")
    write(p, "#error x\n" * 30)
    rc, o, e = run(binary, ["-E", p])
    lines = e.splitlines()
    check(rc == 1 and len(lines) == 21 and lines[-1] == "slopcc: error: too many errors (20), stopping",
          name + " error limit", e)

    # Include sources that are not regular files: no hang, a diagnostic.
    fifo = os.path.join(d, "fifo.h")
    if not os.path.exists(fifo):
        os.mkfifo(fifo)
    os.makedirs(os.path.join(d, "dir.h"), exist_ok=True)
    p = os.path.join(d, "special.c")
    write(p, '#include "fifo.h"\n')
    expect("FIFO include", ["-E", p], 1, err="%s:1: error: %s: not a regular file\n" % (p, fifo))
    write(p, '#include "dir.h"\n')
    expect("directory include", ["-E", p], 1,
           err="%s:1: error: %s: not a regular file\n" % (p, os.path.join(d, "dir.h")))


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    # Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the
    # tree as a program source, and this runner would skip the file (docs/slopcc/README.md §6).
    for dirpath, _, files in sorted(os.walk(os.path.join(ROOT, CASES))):
        for n in sorted(f for f in files if f.endswith(".c")):
            check(False, "case input named *.c",
                  "%s: name it %s.in" % (os.path.relpath(os.path.join(dirpath, n), ROOT), n))
    ncases = 0
    for b in BINARIES:
        ncases = case_files(b)
        generated(b)
        two_pass_values(b)
    if failures:
        print("slopcc-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-test: PASS (%d checks: %d case files and the generated cases, each on "
          "slopcc and slopcc-ubsan)" % (checks, ncases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
