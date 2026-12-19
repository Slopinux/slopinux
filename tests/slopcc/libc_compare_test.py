#!/usr/bin/env python3
"""Negative test of the comparison of the slopcc build with the GCC build (make
slopcc-libc-compare-test; Stage 8 #14i, D-145, docs/slopcc/README.md §15).

Each case makes a small pair of builds in the layout tests/slopcc/libc_compare.py reads
(BUILD/obj, lib, bin from GCC, binutils' as and ar, and GNU ld through gcc; BUILD/slop
from slopcc, slopas, sloparc and slopld): four objects (m1.c, m2.c, netdb.c, main.c: copies of
tests/slopcc/libccompare/NAME.c.in, kept as .c.in because `make analyze` and
`slopcc-diff` take every *.c in the tree as a project source), the two archives of m1.o and m2.o, the two programs. "good"
must pass. Every other case puts one difference into the slopcc build (a MUT_ macro for
slopcc, a changed archive, a changed link) or leaves out a GCC file, and the comparison
must fail it and say why (the messages of the case); a case that a disabled check would
let through therefore fails this test.

Environment: BUILD (where bin/slopcc and the other tools are), CC (the host compiler,
also the linker driver), AR, AS.
"""

import concurrent.futures
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
BIN = os.path.join(BUILD, "bin")
CC = os.environ.get("CC", "gcc")
AR = os.environ.get("AR", "ar")
WORK = os.path.join(BUILD, "test", "slopcc", "libc-compare-test")
FIXTURES = os.path.join(ROOT, "tests", "slopcc", "libccompare")
SRC = os.path.join(WORK, "src")
CFLAGS = ["-std=c17", "-O2", "-ffreestanding", "-fno-builtin", "-nostdinc",
          "-fno-stack-protector", "-fno-pie", "-fno-asynchronous-unwind-tables"]
LDFLAGS = ["-static", "-no-pie", "-nostdlib", "-nostartfiles", "-nodefaultlibs"]
OBJECTS = [("m1", "sloplibc/src/m1.o"), ("m2", "sloplibc/src/m2.o"),
           ("netdb", "sloplibc/src/netdb.o"), ("main", "tests/sloplibc/main.o")]
LIBS = ["libsloplibc.a", "libsloplibc-debug.a"]
PROGS = [("libc-test", "libsloplibc.a"), ("libc-test-debug", "libsloplibc-debug.a")]

# (case, the MUT_ macro slopcc compiles m1.c and netdb.c with, what else the case changes, the
# messages the comparison must print, or None for a case that must pass)
CASES = [
    ("good", None, None, None),
    ("undefined", "MUT_UNDEF", None, ["undefined symbols differ"]),
    ("assembler", None, "asm-changed", ["slopas's object differs from GNU as's"]),
    ("members", None, "member-order", ["members differ"]),
    ("object-size", "MUT_SIZE", None, ["sizes of global objects differ"]),
    ("binding", "MUT_BIND", None, ["defined symbols differ", "local objects differ"]),
    ("static-size", "MUT_STATIC", None, ["block-scope statics (section kind"]),
    ("local-function", "MUT_LOCAL", None, ["is not in slopcc's object"]),
    ("data", "MUT_DATA", None, ["initial contents of named objects differ"]),
    ("relocation", "MUT_RELOC", None, ["initial contents of named objects differ"]),
    ("constant-static", "MUT_CONST", None,
     ["not in the list of constant statics GCC folds away"]),
    ("linked", None, "gnu-pulls-m1", ["linked archive members differ",
                                      "global symbols differ"]),
    ("no-gcc-archive", None, "no-gcc-archive", ["no GCC-built archive"]),
    ("bss", "MUT_BSS", None, ["initial contents of named objects differ"]),
    ("initialised", "MUT_INIT", None, ["initial contents of named objects differ"]),
    ("global-bss", "MUT_GBSS", None, ["defined symbols differ"]),
    ("tls-data", "MUT_TLS", None, ["initial contents of named objects differ"]),
    ("tls-size", "MUT_TLSSIZE", None, ["local objects differ"]),
    ("tls-block", "MUT_TLSBLOCK", None, ["block-scope statics (section kind"]),
    # GCC_CALLS: the listed call in another object, the listed one no longer there, another
    # name missing in the listed object, a source that calls the function itself.
    ("call-elsewhere", None, "netdb-as-m3", ["m3.o: undefined symbols differ"]),
    ("call-stale", "MUT_CALL=memset", None, ["GCC_CALLS expects"]),
    ("call-other", "MUT_OTHER", None, ["undefined symbols differ: only GCC ['bc_other']"]),
    ("call-in-source", None, "source-names-memset", ["names memset itself"]),
]


def run(argv, env=None):
    p = subprocess.run(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    if p.returncode != 0 and env is None:
        print("slopcc-libc-compare-test: FAIL: %s:\n%s" %
              (" ".join(argv), p.stdout.decode("utf-8", "replace")))
        sys.exit(1)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def make_builds(t, mut, change):
    shutil.rmtree(t, ignore_errors=True)
    objects = OBJECTS + ([("netdb", "sloplibc/src/m3.o")] if change == "netdb-as-m3" else [])
    for name, rel in objects:
        src = "%s/%s.c" % (SRC, name)
        # The text libc_compare.py reads for GCC_CALLS, where the object's name puts it.
        text = os.path.join(t, "tree", rel[:-2] + ".c")
        os.makedirs(os.path.dirname(text), exist_ok=True)
        shutil.copyfile(src, text)
        if change == "source-names-memset" and name == "netdb":
            with open(text, "a") as f:
                f.write("void bc_clear(int *p) { memset(p, 0, 4); }\n")
        gcc_obj = os.path.join(t, "obj", rel)
        slop_obj = os.path.join(t, "slop", "obj", rel)
        os.makedirs(os.path.dirname(gcc_obj), exist_ok=True)
        os.makedirs(os.path.dirname(slop_obj), exist_ok=True)
        run([CC] + CFLAGS + ["-c", "-o", gcc_obj, src])
        defs = ["-D" + mut] if mut and name in ("m1", "netdb") else []
        run([os.path.join(BIN, "slopcc"), "-S"] + defs + ["-o", slop_obj[:-2] + ".s", src])
        run([os.path.join(BIN, "slopas"), "-o", slop_obj, slop_obj[:-2] + ".s"])
        if change == "asm-changed" and name == "m1":
            with open(slop_obj[:-2] + ".s", "a") as f:
                f.write("\t.text\n\tnop\n")
    members = [rel for _name, rel in OBJECTS[:2]]
    slop_members = members[::-1] if change == "member-order" else members
    for lib in LIBS:
        for side, tool, objs in (("", [AR, "rcs"], members),
                                 ("slop", [os.path.join(BIN, "sloparc"), "rcs"],
                                  slop_members)):
            path = os.path.join(t, side, "lib", lib)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            run(tool + [path] + [os.path.join(t, side, "obj", o) for o in objs])
    for prog, lib in PROGS:
        for side in ("", "slop"):
            out = os.path.join(t, side, "bin", prog)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            main_obj = os.path.join(t, side, "obj", OBJECTS[-1][1])
            archive = os.path.join(t, side, "lib", lib)
            if side == "":
                extra = []
                if change == "gnu-pulls-m1":
                    extra = [os.path.join(t, "pull.o")]
                    run([CC] + CFLAGS + ["-c", "-o", extra[0], SRC + "/pull.c"])
                run([CC] + LDFLAGS + ["-Wl,-Map=" + out + ".map", "-o", out, main_obj] +
                    extra + [archive])
            else:
                run([os.path.join(BIN, "slopld"), "-static", "-Map=" + out + ".map",
                     "-o", out, main_obj, archive])
    if change == "no-gcc-archive":
        os.remove(os.path.join(t, "lib", LIBS[1]))


def copy_sources():
    """The fixtures under their .c names, so both compilers see NAME.c."""
    shutil.rmtree(SRC, ignore_errors=True)
    os.makedirs(SRC)
    for name in ("m1", "m2", "netdb", "main", "pull"):
        shutil.copyfile(os.path.join(FIXTURES, name + ".c.in"),
                        os.path.join(SRC, name + ".c"))


def run_case(c):
    """The comparison's status and output for one case; each has a directory of its own."""
    case, mut, change, _messages = c
    t = os.path.join(WORK, case)
    make_builds(t, mut, change)
    return run([sys.executable, os.path.join(HERE, "libc_compare.py")],
               env=dict(os.environ, BUILD=t, SOURCE_ROOT=os.path.join(t, "tree")))


def main():
    copy_sources()
    wrong = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 1) as pool:
        results = list(pool.map(run_case, CASES))
    for (case, _mut, change, messages), (status, out) in zip(CASES, results):
        problems = []
        if messages is None:
            if status != 0 or "slopcc-libc-compare: PASS" not in out:
                problems.append("must pass")
        else:
            if status == 0:
                problems.append("must fail")
            problems += ["does not say \"%s\"" % m for m in messages if m not in out]
        if "Traceback" in out:
            problems.append("crashes instead of reporting")
        if change == "asm-changed":
            m = re.search(r"(\d+) objects: (\d+) equal", out)
            if not m or int(m.group(2)) != int(m.group(1)) - 1:
                problems.append("counts the differing object as equal to GNU as's (%s)" %
                                (m.group(0) if m else "no count"))
        print("slopcc-libc-compare-test: %-16s %s%s" %
              (case, "PASS" if status == 0 else "FAIL",
               "" if not problems else "  <-- WRONG: " + "; ".join(problems)))
        if problems:
            wrong.append(case)
            for line in out.splitlines()[-12:]:
                print("    " + line[:300])
    if wrong:
        print("slopcc-libc-compare-test: FAIL (%d cases: %s)" % (len(wrong), " ".join(wrong)))
        return 1
    print("slopcc-libc-compare-test: PASS (%d cases)" % len(CASES))
    return 0


if __name__ == "__main__":
    sys.exit(main())
