#!/usr/bin/env python3
"""libc-test's UBSan build compiled by slopcc (make slopcc-ubsan-libc; 14k,
docs/slopcc/README.md §16).

libc-test's sources (LIBC_TEST_SRCS) are compiled by `slopcc -S` with the project's
UBSAN_FLAGS and the options of their GCC UBSan build (slopcc-ubsan must give the same
assembly), assembled by GNU as and linked like the project's libc-test-ubsan and
libc-test-ubsan-debug (LDFLAGS, a linker map, the ELF audit), in two pairs:

  rest-gcc     against GCC's UBSan sloplibc (libsloplibc-ubsan.a, -ubsan-debug.a and
               start.o): the test program alone is slopcc's;
  libc-slopcc  against copies of those archives whose C members are slopcc's UBSan
               builds as well (every sloplibc/src/*.c and arch C file; the assembly
               files and start.o stay GCC's).

Each pair runs through the project's own scripts/tests/libc-test.sh (every mode of its
run_suite: no arguments, arguments, the limited-memory run, stderr order, the stdin
fread, exit, atexit and abort) in a directory laid out like build/, whose bin/ holds
GCC's UBSan builds (the reference) and slopcc's, named by the tags the script knows
them by: ubsan and ubsan-debug, slopcc-ubsan and slopcc-ubsan-debug, so that each run
has its own build's time limit (D-191). slopcc's builds must behave like GCC's: the
script's FAIL lines for slopcc's binaries must be exactly those for GCC's. On x86-64
Linux both lists are empty and the script passes. RUNNER (e.g. `qemu-x86_64`) runs
every binary through an emulator, for hosts that cannot run them directly.
"""

import os
import re
import shlex
import shutil
import stat
import sys

import childrun

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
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
AR = os.environ.get("AR", "ar")
AS = os.environ.get("AS", "as")
PYTHON = sys.executable or "python3"
UBSAN_FLAGS = shlex.split(os.environ.get("UBSAN_FLAGS", "-fsanitize=undefined,float-cast-overflow "
                                         "-fsanitize-trap=all"))
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_UBSAN_START", os.path.join(BUILD, "obj", "ubsan", "sloplibc",
                                                            "arch", "x86_64", "start.o"))
LIBS = {"": os.environ.get("SLOPLIBC_UBSAN_LIB", os.path.join(BUILD, "lib", "libsloplibc-ubsan.a")),
        "-debug": os.environ.get("SLOPLIBC_UBSAN_DEBUG_LIB",
                                 os.path.join(BUILD, "lib", "libsloplibc-ubsan-debug.a"))}
GCC_BINS = {"": os.path.join(BUILD, "bin", "libc-test-ubsan"),
            "-debug": os.path.join(BUILD, "bin", "libc-test-ubsan-debug")}
TEST_SRCS = shlex.split(os.environ.get("LIBC_TEST_SRCS", ""))
RUNNER = shlex.split(os.environ.get("RUNNER", ""))
WORK = os.path.join(BUILD, "test", "slopcc", "ubsan-libc")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", "slopinit",
            "-I", "sloplogd"]
TIMEOUT = 900
# One run of libc-test.sh, on both builds of a pair: D-081's rule (1,292 s on the D-070 host).
SUITE_TIMEOUT = 5190
# libc-test.sh's tags: GCC's build (the reference) and slopcc's of the same allocator.
TAGS = {"": ("ubsan", "slopcc-ubsan"), "-debug": ("ubsan-debug", "slopcc-ubsan-debug")}
FAIL_RE = re.compile(r"^libc-test: FAIL: (ubsan|ubsan-debug|slopcc-ubsan|slopcc-ubsan-debug) (.*)$")

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-ubsan-libc: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    ")[:4000])
    return ok


def run(args, cwd=ROOT, env=None, limit=TIMEOUT):
    """(status, stdout, stderr), without core dumps (childrun); childrun.TIMED_OUT on a
    timeout. libc-test.sh runs each of its programs under its own `ulimit -c 0`."""
    rc, out, err, secs = childrun.run_program(args, limit, cwd=cwd, env=env)
    if rc is None:
        return childrun.TIMED_OUT, "", "timed out after %.1f s (limit %d s)" % (secs, limit)
    return rc, out, err


def slopcc(src, extra, tag=""):
    """slopcc -S with UBSAN_FLAGS, then GNU as; the object's path or None."""
    base = os.path.join(WORK, "obj", src.replace("/", "_")[:-2] + tag)
    s, obj = base + ".s", base + ".o"
    args = S_OPT + UBSAN_FLAGS + INCLUDES + extra + [src]
    rc, _, se = run([SLOPCC] + args + ["-o", s])
    if not check(rc == 0 and se == "", "slopcc -S %s" % src, se):
        return None
    rc, _, se = run([SLOPCC_UBSAN] + args + ["-o", s + ".ubsan.s"])
    with open(s, "rb") as f1, open(s + ".ubsan.s", "rb") as f2:
        check(rc == 0 and f1.read() == f2.read(), "slopcc-ubsan -S %s: same assembly" % src, se)
    os.unlink(s + ".ubsan.s")
    rc, _, se = run([AS, "--64", "-o", obj, s])
    return obj if check(rc == 0, "as %s" % s, se) else None


def link(exe, objs, lib):
    rc, _, se = run([CC] + LDFLAGS + ["-Wl,-Map=" + exe + ".map", "-o", exe, START] + objs + [lib])
    if not check(rc == 0, "%s: link" % os.path.basename(exe), se):
        return False
    rc, so, se = run([PYTHON, "scripts/elf-audit.py", "--map", exe + ".map", exe])
    return check(rc == 0, "%s: ELF audit" % os.path.basename(exe), so + se)


def slopcc_library(lib, objs, tag):
    """A copy of the GCC UBSan archive lib whose C members are slopcc's objects."""
    out = os.path.join(WORK, "libsloplibc-ubsan%s-slopcc.a" % tag)
    shutil.copyfile(lib, out)
    rc, so, _ = run([AR, "t", out])
    members = set(so.split())
    named = []
    for name, obj in objs:
        if name not in members:
            continue        # malloc.o: in the default archive only
        d = os.path.join(WORK, "members" + tag)
        os.makedirs(d, exist_ok=True)
        shutil.copyfile(obj, os.path.join(d, name))
        named.append(os.path.join(d, name))
    rc, _, se = run([AR, "r", out] + named)
    check(rc == 0, "ar r %s" % out, se)
    return out, len(named)


def install(binary, path):
    """binary as path in the run directory's bin/: a copy, or a script that runs it
    through RUNNER."""
    if not RUNNER:
        shutil.copyfile(binary, path)
    else:
        with open(path, "w") as f:
            f.write("#!/bin/sh\nexec %s %s \"$@\"\n" % (" ".join(shlex.quote(r) for r in RUNNER),
                                                      shlex.quote(os.path.abspath(binary))))
    os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def suite(name, slopcc_bins):
    """Runs libc-test.sh with GCC's and slopcc's UBSan builds (TAGS); compares the FAIL
    lines."""
    b = os.path.join(WORK, "run-" + name)
    shutil.rmtree(b, ignore_errors=True)
    os.makedirs(os.path.join(b, "bin"))
    suites = []
    for tag, names in TAGS.items():
        for build, binary in zip(names, (GCC_BINS[tag], slopcc_bins[tag])):
            path = os.path.join(b, "bin", build)
            install(binary, path)
            suites.append("%s=%s" % (build, path))
    env = dict(os.environ, BUILD=b, LIBC_TEST_SUITES=" ".join(suites))
    rc, so, se = run(["sh", "scripts/tests/libc-test.sh"], env=env, limit=SUITE_TIMEOUT)
    fails = {build: [] for names in TAGS.values() for build in names}
    for line in (so + se).splitlines():
        m = FAIL_RE.match(line)
        if m:
            fails[m.group(1)].append(m.group(2))
    skips = sorted(set(l for l in so.splitlines() if l.startswith("libc-test: SKIP")))
    # each run's standard output and error, byte for byte (libc-test prints a FAIL line
    # per failed check, so equal files mean the same checks failed)
    out = os.path.join(b, "test", "libc")
    for ref, mine in TAGS.values():
        runs = sorted(f[len(ref) + 1:] for f in os.listdir(out)
                      if f.startswith(ref + "-") and f.endswith((".out", ".err")) and
                      not (ref == "ubsan" and f.startswith("ubsan-debug-")))
        check(len(runs) >= 18, "%s: libc-test.sh ran every mode of %s" % (name, ref),
              " ".join(runs))
        for r in runs:
            a, m = os.path.join(out, ref + "-" + r), os.path.join(out, mine + "-" + r)
            same = os.path.exists(m) and open(a, "rb").read() == open(m, "rb").read()
            check(same, "%s: slopcc's %s %s is GCC's %s %s" % (name, mine, r, ref, r),
                  "GCC's:\n%s\nslopcc's:\n%s" % (
                      open(a, errors="replace").read()[-1500:],
                      open(m, errors="replace").read()[-1500:] if os.path.exists(m) else "-"))
    for ref, mine in TAGS.values():
        check(fails[ref] == fails[mine],
              "%s: libc-test.sh fails the same for slopcc's %s as for GCC's %s" % (name, mine, ref),
              "GCC's (%s):\n  %s\nslopcc's (%s):\n  %s" % (ref, "\n  ".join(fails[ref]) or "-",
                                                          mine, "\n  ".join(fails[mine]) or "-"))
    if not RUNNER:
        check(rc == 0, "%s: libc-test.sh passes" % name, (so + se)[-3000:])
    gcc_fails, n = (sum(len(fails[names[i]]) for names in TAGS.values()) for i in (0, 1))
    print("slopcc-ubsan-libc: %s: libc-test.sh status %d; FAIL lines GCC %d, slopcc %d%s" %
          (name, rc, gcc_fails, n,
           "".join("\n    " + s for s in skips)))
    lines = sorted(set(l for f in os.listdir(out) if f.startswith("slopcc-ubsan") and f.endswith((".out", ".err"))
                       for l in open(os.path.join(out, f), errors="replace").read().splitlines()
                       if "FAIL" in l))
    for l in lines:
        print("    failed in slopcc's and GCC's builds alike: " + l)


def main():
    if not TEST_SRCS:
        print("slopcc-ubsan-libc: FAIL: LIBC_TEST_SRCS is empty (run through make)")
        return 1
    shutil.rmtree(os.path.join(WORK, "obj"), ignore_errors=True)
    os.makedirs(os.path.join(WORK, "obj"))
    # the debug allocator's builds define SLOP_MALLOC_DEBUG, as the Makefile's do
    debug = ["-DSLOP_MALLOC_DEBUG=1"]
    test_objs = {"": [slopcc(src, ["-I", "sloplibc/src"]) for src in TEST_SRCS],
                 "-debug": [slopcc(src, debug + ["-I", "sloplibc/src"], "-debug")
                            for src in TEST_SRCS]}
    libc_srcs = sorted(os.path.join(d, f)[len(ROOT) + 1:]
                       for top in ("sloplibc/src", "sloplibc/arch/x86_64")
                       for d, _, fs in os.walk(os.path.join(ROOT, top)) for f in fs
                       if f.endswith(".c"))
    libc_objs = [(os.path.basename(src)[:-2] + ".o", slopcc(src, [])) for src in libc_srcs]
    libc_objs.append(("malloc-debug.o", slopcc("sloplibc/src/malloc.c", debug, "-debug")))
    if None in test_objs[""] + test_objs["-debug"] or any(o is None for _, o in libc_objs):
        print("slopcc-ubsan-libc: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    bins = {"rest-gcc": {}, "libc-slopcc": {}}
    replaced = 0
    for tag in ("", "-debug"):
        exe = os.path.join(WORK, "libc-test-ubsan%s-slopcc" % tag)
        if link(exe, test_objs[tag], LIBS[tag]):
            bins["rest-gcc"][tag] = exe
        lib, n = slopcc_library(LIBS[tag], libc_objs, tag)
        replaced = max(replaced, n)
        exe = os.path.join(WORK, "libc-test-ubsan%s-all-slopcc" % tag)
        if link(exe, test_objs[tag], lib):
            bins["libc-slopcc"][tag] = exe
    for name in ("rest-gcc", "libc-slopcc"):
        if len(bins[name]) == 2:
            suite(name, bins[name])
    if failures:
        print("slopcc-ubsan-libc: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-ubsan-libc: PASS (%d libc-test sources and %d sloplibc sources compiled by "
          "slopcc with UBSAN_FLAGS, %d C members replaced per archive; libc-test.sh on both "
          "pairs behaves like GCC's UBSan builds%s; %d checks)" %
          (len(TEST_SRCS), len(libc_srcs), replaced,
           " (through %s)" % " ".join(RUNNER) if RUNNER else "", checks))
    return 0


if __name__ == "__main__":
    sys.exit(main())
