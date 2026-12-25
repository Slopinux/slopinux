#!/usr/bin/env python3
"""libc-test with sloplibc's maths compiled by slopcc (make slopcc-libc-math;
docs/slopcc/README.md §13 and §14: the second acceptance test of sub-item 14e, which
needed 14f's variadic functions, structures by value and __asm__).

sloplibc's maths and number formatting (MATH_SRCS: every sloplibc/src/math*.c,
intmath.c, printf.c and printf-float.c) are compiled by `slopcc -S` (slopcc-ubsan must
give the same assembly) and assembled by GNU as; a copy of libsloplibc.a gets these
objects in place of GCC's, and libc-test is linked against it like the project's
libc-test (LDFLAGS, start.o, a linker map, the ELF audit). Two binaries:

  libc-test-slopcc-math    libc-test's own objects as GCC builds them;
  libc-test-slopcc-parts   besides, libc-test's float, math, mtrans (the extended
                           pairs) and printf parts compiled by slopcc as well.

Each runs like the default run of scripts/tests/libc-test.sh (an empty environment
but SLOP_TEST_ENV and SLOP_SECOND, the fixed standard input, a fresh working directory
under build/, a timeout): it must exit 0, write nothing to standard error and write
exactly the expected standard output, whose `libc-test: PASS` line means every check
of every part passed (libc-test stops counting nothing: one failed check prints a FAIL
line and makes it exit 1).
"""

import os
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import childrun  # noqa: E402


def root_path(path):
    """An absolute path; a relative path is taken from the repository root."""
    return os.path.abspath(os.path.join(ROOT, path))


BUILD = root_path(os.environ.get("BUILD", os.path.join(ROOT, "build")))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = root_path(os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin"))
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
CC = os.environ.get("CC", "gcc")
AR = os.environ.get("AR", "ar")
AS = os.environ.get("AS", "as")
PYTHON = sys.executable or "python3"
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = root_path(os.environ.get("SLOPLIBC_START", os.path.join(
    BUILD, "obj", "sloplibc", "arch", "x86_64", "start.o")))
LIBC = root_path(os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib",
                                                              "libsloplibc.a")))
TEST_OBJS = [root_path(p) for p in shlex.split(os.environ.get("LIBC_TEST_OBJS", ""))]
WORK = os.path.join(BUILD, "test", "slopcc", "libc-math")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", "slopinit",
            "-I", "sloplogd"]
TIMEOUT = 300
MATH_SRCS = sorted(["sloplibc/src/" + f for f in os.listdir(os.path.join(ROOT, "sloplibc",
                                                                         "src"))
                    if f.endswith(".c") and (f.startswith("math") or
                                             f in ("intmath.c", "printf.c",
                                                   "printf-float.c"))])
TEST_PARTS = ["tests/sloplibc/libc-test-float.c", "tests/sloplibc/libc-test-math.c",
              "tests/sloplibc/libc-test-mtrans.c", "tests/sloplibc/libc-test-printf.c"]
EXPECTED = (b"libc-test: stdout 42 ok puts\nlibc-test: line-buffered\n"
            b"libc-test: prompt-order AB\nlibc-test: PASS\nlibc-test: exit-flush")

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-libc-math: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    ")[:4000])
    return ok


def run(args, timeout=TIMEOUT, cwd=ROOT, **kw):
    """(status, stdout, stderr) of a child without core dumps; childrun.TIMED_OUT, which
    is no status, on a time-out (test_run_selftest.py checks both)."""
    try:
        p = subprocess.run(args, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout, preexec_fn=childrun._no_core, **kw)
    except subprocess.TimeoutExpired:
        return childrun.TIMED_OUT, b"", b"timed out (limit %d s)" % timeout
    return p.returncode, p.stdout, p.stderr


def slopcc(src, extra=()):
    base = os.path.join(WORK, src.replace("/", "_")[:-2])
    s, obj = base + ".s", base + ".o"
    args = S_OPT + INCLUDES + list(extra) + [src]
    rc, _, se = run([SLOPCC] + args + ["-o", s])
    if not check(rc == 0 and se == b"", "slopcc -S %s" % src, se.decode("utf-8", "replace")):
        return None
    rc, _, se = run([SLOPCC_UBSAN] + args + ["-o", s + ".ubsan.s"])
    with open(s, "rb") as f1, open(s + ".ubsan.s", "rb") as f2:
        check(rc == 0 and f1.read() == f2.read(), "slopcc-ubsan -S %s: same assembly" % src,
              se.decode("utf-8", "replace"))
    rc, _, se = run([AS, "--64", "-o", obj, s])
    if not check(rc == 0, "as %s" % s, se.decode("utf-8", "replace")):
        return None
    return obj


def run_libc_test(exe, tag):
    d = os.path.join(WORK, tag + ".d")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    with open(os.path.join(WORK, "stdin.txt"), "wb") as f:
        f.write(b"slop-stdin\nline 2\n")
    with open(os.path.join(WORK, "stdin.txt"), "rb") as stdin:
        rc, so, se = run([exe], cwd=d, stdin=stdin,
                         env={"SLOP_TEST_ENV": "ok", "SLOP_SECOND": "yes"})
    how = se.decode() if rc == childrun.TIMED_OUT else "status %d" % rc
    check(rc == 0, "%s: exit status 0" % tag, "%s\n%s" % (
        how, "\n".join(l for l in so.decode("utf-8", "replace").split("\n")
                       if "FAIL" in l)[:3000]))
    check(se == b"", "%s: nothing on standard error" % tag, se.decode("utf-8", "replace"))
    check(so == EXPECTED, "%s: standard output" % tag, so.decode("utf-8", "replace")[-3000:])


def main():
    if not TEST_OBJS:
        print("slopcc-libc-math: FAIL: LIBC_TEST_OBJS is empty (run through make)")
        return 1
    os.makedirs(WORK, exist_ok=True)
    math_objs = [slopcc(src) for src in MATH_SRCS]
    part_objs = {src: slopcc(src, ["-I", "sloplibc/src"]) for src in TEST_PARTS}
    if None in math_objs or None in part_objs.values():
        print("slopcc-libc-math: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    # the library: libsloplibc.a with the maths objects replaced by slopcc's (ar matches
    # members by file name, so each object takes its source's name)
    lib = os.path.join(WORK, "libsloplibc-slopcc-math.a")
    shutil.copyfile(LIBC, lib)
    named = []
    for src, obj in zip(MATH_SRCS, math_objs):
        n = os.path.join(WORK, "members", os.path.basename(src)[:-2] + ".o")
        os.makedirs(os.path.dirname(n), exist_ok=True)
        shutil.copyfile(obj, n)
        named.append(n)
    rc, so, se = run([AR, "t", lib])
    members = set(so.decode().split())
    check(all(os.path.basename(n) in members for n in named),
          "every maths object is a member of libsloplibc.a",
          " ".join(sorted(os.path.basename(n) for n in named
                          if os.path.basename(n) not in members)))
    rc, _, se = run([AR, "r", lib] + named)
    if not check(rc == 0, "ar r", se.decode("utf-8", "replace")):
        return 1
    for tag, objs in (("libc-test-slopcc-math", TEST_OBJS),
                      ("libc-test-slopcc-parts",
                       [part_objs.get(o, o) for o in
                        [next((s for s in TEST_PARTS if os.path.basename(s)[:-2] ==
                               os.path.basename(t)[:-2]), t) for t in TEST_OBJS]])):
        exe = os.path.join(WORK, tag)
        rc, _, se = run([CC] + LDFLAGS + ["-Wl,-Map=" + exe + ".map", "-o", exe, START] + objs +
                        [lib])
        if not check(rc == 0, "%s: link" % tag, se.decode("utf-8", "replace")):
            continue
        rc, so, se = run([PYTHON, "scripts/elf-audit.py", "--map", exe + ".map", exe])
        if not check(rc == 0, "%s: ELF audit" % tag, (so + se).decode("utf-8", "replace")):
            continue
        with open(exe + ".map", encoding="utf-8", errors="replace") as f:
            text = f.read()
        check(all(("libsloplibc-slopcc-math.a(%s)" % os.path.basename(n)) in text
                  for n in named if os.path.basename(n) != "math-consts.o"),
              "%s: the maths objects linked are slopcc's" % tag)
        run_libc_test(exe, tag)
    if failures:
        print("slopcc-libc-math: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-libc-math: PASS (%d sloplibc sources and %d libc-test parts compiled by "
          "slopcc; libc-test passes with them in 2 builds; %d checks)" %
          (len(MATH_SRCS), len(TEST_PARTS), checks))
    return 0


if __name__ == "__main__":
    sys.exit(main())
