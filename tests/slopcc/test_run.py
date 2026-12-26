#!/usr/bin/env python3
"""slopcc run tests (make slopcc-run-test; docs/slopcc/README.md §10, 14d).

Every program of tests/slopcc/run/ is built twice and run:

  the slopcc build: each translation unit NAME.c.in (and NAME.N.c.in, N = 2, 3, ...)
      compiled by `slopcc -S` (and by `slopcc-ubsan -S`, which must give the same text:
      no trap in the compiler, and the output deterministic), assembled by GNU as;
      NAME.gcc.c.in (if present) compiled by GCC with the project's CFLAGS, so calls go
      between slopcc- and GCC-compiled code in both directions;
  the GCC build: every translation unit compiled by GCC with the project's CFLAGS;

both linked like the project's programs (LDFLAGS, sloplibc's start.o and libsloplibc.a,
a linker map) and checked by the ELF audit (scripts/elf-audit.py). Each binary runs
(they only compute, print and exit) and must write exactly NAME.out on standard output
and exit with the status the first line of NAME.c.in states: `/* status: N */`. The
expected output was checked by hand; that the GCC build gives it too shows that it is
what C requires (the programs have no undefined or unspecified behaviour that would
change it).

Some GCC translation units must keep values in callee-saved registers across calls
into slopcc code: a line `/* callee-saved: FUNCTION */` in NAME.gcc.c.in names a
function whose GCC code must save every callee-saved register (%rbx, %rbp, %r12-%r15),
which is checked on GCC's assembly (so the test really exercises them).

slopcc compiles with RUNTEST_SLOPCC defined, GCC without: a program checks a result
where slopcc's documented behaviour differs from GCC's (an agent's choice awaiting the
owners) against each compiler's own rule, so both builds still print the same line.

Every child runs without core dumps, and a time-out is reported as one, never as a
status or a signal (tests/slopcc/childrun.py; test_run_selftest.py checks both).

Inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import shlex
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import childrun  # noqa: E402
import limits  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
CC = os.environ.get("CC", "gcc")
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "")) if f not in ("-MMD", "-MP")]
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
PYTHON = sys.executable or "python3"
RUN = os.path.join("tests", "slopcc", "run")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "run")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64"]
TIMEOUT = limits.limit("slopcc-run-test")
CALLEE_SAVED = ["%rbx", "%rbp", "%r12", "%r13", "%r14", "%r15"]

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-run-test: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    "))
    return ok


def run(args, timeout=TIMEOUT, cwd=ROOT):
    """(status, stdout, stderr) of a child without core dumps; childrun.TIMED_OUT, which
    is no status, on a time-out. childrun decodes the output, replacing bytes that are not
    UTF-8; the expected outputs have none, so a comparison with them stays exact."""
    rc, so, se, secs = childrun.run_program(args, timeout, cwd=cwd)
    if rc is None:
        return (childrun.TIMED_OUT, b"",
                b"timed out after %.1f s (limit %d s)" % (secs, timeout))
    return rc, so.encode("utf-8"), se.encode("utf-8")


def run_built(argv, want, status, tag, timeout=TIMEOUT):
    """Run a built program: its output must be `want` and its exit status `status`."""
    rc, so, se = run(argv, timeout=timeout)
    if rc == childrun.TIMED_OUT:
        check(False, "%s: the program ends" % tag, se.decode("utf-8"))
        return
    check(so == want, "%s: output" % tag,
          "expected:\n%s\ngot:\n%s" % (want.decode("utf-8", "replace")[:3000],
                                      so.decode("utf-8", "replace")[:3000]))
    check(rc == status, "%s: exit status %s" % (tag, status),
          "got %d (%s) %s" % (rc, childrun.outcome(rc, 0), se.decode("utf-8", "replace")[:500]))


def read(path):
    with open(os.path.join(ROOT, path), "rb") as f:
        return f.read()


def programs():
    names = {}
    for f in sorted(os.listdir(os.path.join(ROOT, RUN))):
        m = re.match(r"^([a-z0-9_-]+)(\.[0-9]+|\.gcc)?\.c\.in$", f)
        if m:
            names.setdefault(m.group(1), []).append(f)
        elif not f.endswith(".out") and not f.endswith(".h"):
            check(False, "unexpected file in %s: %s" % (RUN, f))
    return names


def slopcc_compile(src, out, tag):
    rc, so, se = run([SLOPCC, *S_OPT, "-DRUNTEST_SLOPCC"] + INCLUDES + [src, "-o", out])
    if not check(rc == 0 and se == b"", "%s: slopcc -S %s" % (tag, src),
                 "status %d\n%s" % (rc, se.decode("utf-8", "replace"))):
        return False
    alt = out + ".ubsan.s"
    rc, so, se = run([SLOPCC_UBSAN, *S_OPT, "-DRUNTEST_SLOPCC"] + INCLUDES + [src, "-o", alt])
    same = rc == 0 and se == b"" and read(out) == read(alt)
    check(same, "%s: slopcc-ubsan -S %s gives the same assembly" % (tag, src),
          "status %d\n%s" % (rc, se.decode("utf-8", "replace")))
    rc, so, se = run([AS, "--64", "-o", out[:-2] + ".o", out])
    return check(rc == 0 and se == b"", "%s: as %s" % (tag, out),
                 se.decode("utf-8", "replace"))


def gcc_compile(src, obj, tag, extra=()):
    rc, so, se = run([CC] + CFLAGS + INCLUDES + list(extra) + ["-x", "c", "-c", "-o", obj, src])
    return check(rc == 0, "%s: %s -c %s" % (tag, CC, src), se.decode("utf-8", "replace"))


def link(objs, exe, tag):
    rc, so, se = run([CC] + LDFLAGS + ["-Wl,-Map=" + exe + ".map", "-o", exe, START] + objs +
                     [LIBC])
    if not check(rc == 0, "%s: link" % tag, se.decode("utf-8", "replace")):
        return False
    rc, so, se = run([PYTHON, os.environ.get("ELF_AUDIT", "scripts/elf-audit.py"), "--map", exe + ".map", exe])
    return check(rc == 0, "%s: ELF audit" % tag, (so + se).decode("utf-8", "replace"))


def expected_status(text, tag):
    m = re.match(rb"/\* status: ([0-9]+) \*/\n", text)
    if not check(m is not None, "%s: first line is /* status: N */" % tag):
        return None
    return int(m.group(1))


def callee_saved_check(name, gsrc, tag):
    funcs = re.findall(rb"/\* callee-saved: ([A-Za-z_0-9]+) \*/", read(gsrc))
    if not funcs:
        return
    asm = os.path.join(SCRATCH, name + ".gcc.s")
    rc, so, se = run([CC] + CFLAGS + INCLUDES + ["-x", "c", "-S", "-o", asm, gsrc])
    if not check(rc == 0, "%s: %s -S %s" % (tag, CC, gsrc), se.decode("utf-8", "replace")):
        return
    text = read(asm).decode("utf-8", "replace")
    for fn in funcs:
        fn = fn.decode()
        m = re.search(r"\n%s:\n(.*?)\n\t\.size\t%s," % (re.escape(fn), re.escape(fn)), text,
                      re.S)
        body = m.group(1) if m else ""
        missing = [r for r in CALLEE_SAVED if ("pushq\t" + r) not in body]
        check(m is not None and not missing,
              "%s: GCC keeps values in every callee-saved register in %s" % (tag, fn),
              "not saved: %s" % " ".join(missing))


def one(name, files):
    tag = name
    main = os.path.join(RUN, name + ".c.in")
    if not check(main.split("/")[-1] in files, "%s: has %s.c.in" % (tag, name)):
        return
    status = expected_status(read(main), tag)
    out_path = os.path.join(RUN, name + ".out")
    if not check(os.path.exists(os.path.join(ROOT, out_path)), "%s: has %s.out" % (tag, name)):
        return
    want = read(out_path)
    d = os.path.join(SCRATCH, name)
    os.makedirs(d, exist_ok=True)
    slop_objs, gcc_objs = [], []
    ok = True
    for f in files:
        src = os.path.join(RUN, f)
        base = os.path.join(d, f[:-len(".c.in")])
        if f.endswith(".gcc.c.in"):
            ok = gcc_compile(src, base + ".o", tag) and ok
            slop_objs.append(base + ".o")
            gcc_objs.append(base + ".o")
            callee_saved_check(name, src, tag)
        else:
            ok = slopcc_compile(src, base + ".s", tag) and ok
            slop_objs.append(base + ".o")
            ok = gcc_compile(src, base + ".g.o", tag) and ok
            gcc_objs.append(base + ".g.o")
    if not ok:
        return
    for build, objs in (("slopcc", slop_objs), ("gcc", gcc_objs)):
        exe = os.path.join(d, name + "-" + build)
        if not link(objs, exe, "%s (%s build)" % (tag, build)):
            continue
        run_built([exe], want, status, "%s (%s build)" % (tag, build))


def main():
    os.makedirs(SCRATCH, exist_ok=True)
    only = sys.argv[1:]
    progs = programs()
    for name, files in sorted(progs.items()):
        if only and name not in only:
            continue
        one(name, files)
    print("slopcc-run-test: %d programs, %d checks, %d failures" %
          (len(progs) if not only else len(only), checks, failures))
    if failures:
        print("slopcc-run-test: FAIL")
        return 1
    print("slopcc-run-test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
