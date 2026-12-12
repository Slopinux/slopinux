#!/usr/bin/env python3
"""slopas hand-written cases (make slopas-test; docs/slopcc/README.md §10).

Run on slopas and on slopas-ubsan (the UBSan trap build); both must give the same
result.

  tests/slopcc/as/encode.txt   instructions with their exact bytes
  tests/slopcc/as/obj/NAME.s   whole objects: NAME.dump is the expected dump
                               (tests/slopcc/as_elf.py dump(): sections with their
                               contents, symbols, relocations)
  tests/slopcc/as/err/NAME.s   wrong inputs: NAME.err is the exact standard error
                               ("FILE" stands for the input path); no object may be left
  GENERATED below              wrong inputs too large to keep (the limits)
  OPTIONS below                the command line

With SLOPAS_TEST_GAS=1 every encode line and every object case is also assembled by
GNU as and compared (as_elf.compare), to recheck the expectations on a new GNU as.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import as_elf  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
CASES = os.path.join(HERE, "as")
SCRATCH = os.path.join(BUILD, "test", "slopas", "cases")
USE_GAS = os.environ.get("SLOPAS_TEST_GAS") == "1"
BINARIES = [os.path.join(BUILD, "bin", "slopas"), os.path.join(BUILD, "bin", "slopas-ubsan")]

checks = 0
failures = []

USAGE = "usage: slopas [--64] -o out.o file.s\n"

# (arguments with IN for an existing input file and OUT for the output path,
#  exit status, standard error with FILE for the input path)
OPTIONS = [
    ([], 2, "slopas: no input file\n" + USAGE),
    (["IN"], 2, "slopas: no output file (-o)\n" + USAGE),
    (["-o"], 2, "slopas: option requires an argument: -o\n" + USAGE),
    (["-o", "OUT", "-o", "OUT", "IN"], 2, "slopas: more than one output file: OUT\n" + USAGE),
    (["-o", "", "IN"], 2, "slopas: empty output file name\n" + USAGE),
    (["-o", "OUT", "IN", "IN"], 2, "slopas: more than one input file: IN\n" + USAGE),
    (["-o", "OUT", "-"], 2, "slopas: standard input is not read; name a file\n" + USAGE),
    (["-o", "OUT", ""], 2, "slopas: empty input file name\n" + USAGE),
    (["-o", "OUT", "-g", "IN"], 2, "slopas: unknown option: -g\n" + USAGE),
    (["-o", "OUT", "--32", "IN"], 2, "slopas: unknown option: --32\n" + USAGE),
    (["-o", "OUT", "/nonexistent/x.s"], 1,
     "slopas: cannot open /nonexistent/x.s: No such file or directory\n"),
    (["-o", "OUT", "DIR"], 1, "slopas: DIR: not a regular file\n"),
    (["-o", "/nonexistent/x.o", "IN"], 1,
     "slopas: cannot create /nonexistent/x.o: No such file or directory\n"),
    (["--64", "-o", "OUT", "IN"], 0, ""),
    (["IN", "-o", "OUT", "--64"], 0, ""),
]


def check(ok, what, detail=""):
    global checks
    checks += 1
    if not ok:
        failures.append(what)
        print("slopas-test: FAIL: %s" % what)
        if detail:
            print("  " + detail.replace("\n", "\n  "))
    return ok


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def read_obj(path):
    with open(path, "rb") as f:
        return as_elf.Obj(f.read())


def text_of(path):
    o = read_obj(path)
    return next(s.data for s in o.sections if s.name == ".text")


def encode_cases(binary, tag):
    lines = []
    with open(os.path.join(CASES, "encode.txt")) as f:
        for n, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip() if not line.lstrip().startswith("#") else ""
            if not line:
                continue
            insn, hexbytes = (x.strip() for x in line.split("|"))
            lines.append((n, insn, bytes.fromhex(hexbytes)))
    src = os.path.join(SCRATCH, "encode.s")
    with open(src, "w") as f:
        f.write("".join("\t%s\n" % insn for _, insn, _ in lines))
    obj = os.path.join(SCRATCH, "encode-%s.o" % tag)
    rc, _, err = run([binary, "-o", obj, src])
    if not check(rc == 0 and err == "", "%s: encode.txt assembles" % tag, err):
        return
    got = text_of(obj)
    off = 0
    for n, insn, want in lines:
        check(got[off:off + len(want)] == want, "%s: encode.txt:%d %s" % (tag, n, insn),
              "expected %s, got %s" % (want.hex(" "), got[off:off + len(want)].hex(" ")))
        if got[off:off + len(want)] != want:
            return
        off += len(want)
    check(off == len(got), "%s: encode.txt: %d bytes expected, %d written" % (tag, off, len(got)))
    if USE_GAS and tag == "slopas":
        gobj = os.path.join(SCRATCH, "encode-gas.o")
        rc, _, err = run(["as", "--64", "-o", gobj, src])
        check(rc == 0, "GNU as: encode.txt assembles", err)
        if rc == 0:
            g = text_of(gobj)
            off = 0
            for n, insn, want in lines:
                check(g[off:off + len(want)] == want, "GNU as: encode.txt:%d %s" % (n, insn),
                      "expected %s, GNU as %s" % (want.hex(" "), g[off:off + len(want)].hex(" ")))
                off += len(want)


def obj_cases(binary, tag):
    d = os.path.join(CASES, "obj")
    for name in sorted(f[:-2] for f in os.listdir(d) if f.endswith(".s")):
        src = os.path.join(d, name + ".s")
        obj = os.path.join(SCRATCH, "obj-%s-%s.o" % (name, tag))
        rc, _, err = run([binary, "--64", "-o", obj, src])
        if not check(rc == 0 and err == "", "%s: obj/%s.s assembles" % (tag, name), err):
            continue
        got = as_elf.dump(read_obj(obj))
        with open(os.path.join(d, name + ".dump")) as f:
            want = f.read()
        check(got == want, "%s: obj/%s.dump" % (tag, name), diff_text(want, got))
        if USE_GAS and tag == "slopas":
            gobj = os.path.join(SCRATCH, "obj-%s-gas.o" % name)
            rc, _, err = run(["as", "--64", "-o", gobj, src])
            if check(rc == 0, "GNU as: obj/%s.s" % name, err):
                d2 = as_elf.compare_files(gobj, obj)
                check(not d2, "GNU as: obj/%s.s gives the same object" % name, "\n".join(d2))


def diff_text(want, got):
    w, g = want.splitlines(), got.splitlines()
    for i in range(max(len(w), len(g))):
        a = w[i] if i < len(w) else "<end>"
        b = g[i] if i < len(g) else "<end>"
        if a != b:
            return "line %d: expected %r\n         got      %r" % (i + 1, a, b)
    return ""


def err_cases(binary, tag):
    d = os.path.join(CASES, "err")
    for name in sorted(f[:-2] for f in os.listdir(d) if f.endswith(".s")):
        src = os.path.join(d, name + ".s")
        obj = os.path.join(SCRATCH, "err-%s-%s.o" % (name, tag))
        if os.path.exists(obj):
            os.unlink(obj)
        rc, out, err = run([binary, "-o", obj, src])
        with open(os.path.join(d, name + ".err")) as f:
            want = f.read().replace("FILE", src)
        check(rc == 1 and out == "" and err == want, "%s: err/%s" % (tag, name),
              "status %d\n%s" % (rc, diff_text(want, err)))
        check(not os.path.exists(obj), "%s: err/%s leaves no object" % (tag, name))


# Inputs too large to keep in the repository: (name, text, expected standard error).
GENERATED = [
    ("longline", "\t.byte 1\n\t.ascii \"" + "a" * 70000 + "\"\n\t.byte 2\n",
     "FILE:2: error: line longer than 65536 bytes\n"),
    ("sections", "".join("\t.section .s%d,\"a\"\n" % i for i in range(4000)),
     "FILE:3998: error: too many sections (more than 4000)\n"),
    ("bigzero", "\t.zero 200000000\n\t.zero 100000000\n",
     "FILE:2: error: section .text too large (more than 268435456 bytes in all sections)\n"),
]


def generated_cases(binary, tag):
    for name, text, want in GENERATED:
        src = os.path.join(SCRATCH, "gen-%s.s" % name)
        with open(src, "w") as f:
            f.write(text)
        obj = os.path.join(SCRATCH, "gen-%s-%s.o" % (name, tag))
        if os.path.exists(obj):
            os.unlink(obj)
        rc, out, err = run([binary, "-o", obj, src])
        want = want.replace("FILE", src)
        check(rc == 1 and out == "" and err == want, "%s: generated %s" % (tag, name),
              "status %d\n%s" % (rc, diff_text(want, err)))
        check(not os.path.exists(obj), "%s: generated %s leaves no object" % (tag, name))


def option_cases(binary, tag):
    src = os.path.join(SCRATCH, "options.s")
    with open(src, "w") as f:
        f.write("\tnop\n")
    out = os.path.join(SCRATCH, "options-%s.o" % tag)
    for args, status, want in OPTIONS:
        if os.path.exists(out):
            os.unlink(out)
        argv = [src if a == "IN" else out if a == "OUT" else SCRATCH if a == "DIR" else a
                for a in args]
        rc, so, se = run([binary] + argv)
        w = want.replace("IN", src).replace("OUT", out).replace("DIR", SCRATCH)
        check(rc == status and so == "" and se == w, "%s: options %s" % (tag, " ".join(args)),
              "status %d, stderr %r (expected %d, %r)" % (rc, se, status, w))
        if status == 0:
            check(os.path.exists(out) and text_of(out) == b"\x90",
                  "%s: options %s writes the object" % (tag, " ".join(args)))


def main():
    os.makedirs(SCRATCH, exist_ok=True)
    for binary in BINARIES:
        tag = os.path.basename(binary)
        encode_cases(binary, tag)
        obj_cases(binary, tag)
        err_cases(binary, tag)
        generated_cases(binary, tag)
        option_cases(binary, tag)
    print("slopas-test: %d checks, %d failures" % (checks, len(failures)))
    if failures:
        print("slopas-test: FAIL")
        return 1
    print("slopas-test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
