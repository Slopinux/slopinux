#!/usr/bin/env python3
"""Whole-source parse test of slopcc (make slopcc-parse; docs/slopcc/README.md §5).

Every C source of every component and every C test program is preprocessed and
parsed by `slopcc --dump-tree` with the -I, -D and -U options of its real compile
command. The runs are the ones of `make slopcc-diff` (tests/slopcc/diff_gcc.py) without
those of assembly sources (`.S`), which `--dump-tree` refuses (D-214): they
are derived from `make -n -B` of every ELF-audit stamp, so a new source or a changed
option is covered without editing a list. The sources no audited binary compiles
(diff_gcc.NOT_BUILT) are parsed too, with the options their own build uses.

Each run must exit 0 with nothing on standard error: the whole tree is built and
dumped (to a file under build/test/slopcc/parse, which a failing run's diagnostics
name). There are no exceptions; a source that cannot be parsed is a failure, and
"not supported yet" diagnostics are counted and must be zero (owner decision of
2026-12-06: slopcc supports the GCC constructs the sources use).

The number of runs must be at least diff_gcc.MIN_RUNS, less the assembly runs, plus
the NOT_BUILT C files.

GCC as an oracle for the declarations (tests/slopcc/oracle.py): every file-scope
declaration and typedef and every member of a file-scope struct or union that a name
reaches is checked by the build compiler on the preprocessed source with
`_Static_assert(__builtin_types_compatible_p(...))` on pointers to the types, so
qualifiers count. Each (source, name, type) is checked once. Every class of type that
is not checked (block scope, type names inside expressions, bit-fields, ...) is
counted and printed. At least MIN_ORACLE checks must run.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import diff_gcc  # noqa: E402
import oracle as oracle_mod  # noqa: E402

CC = os.environ.get("CC", "gcc")
MIN_ORACLE = 43000

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
OUT = os.path.join(BUILD, "test", "slopcc", "parse")
TIMEOUT = 300

# The options the NOT_BUILT sources are compiled with outside the audited builds:
# probe.c with the production CFLAGS (Makefile toolchain-check), the audit fixtures
# with the host compiler's defaults (scripts/tests/elf-audit-test.sh; they include
# no headers).
CFLAGS_PP = ["-Isloplibc/include", "-Isloplibc/arch/x86_64", "-Islopinit", "-Isloplogd",
             "-U_FORTIFY_SOURCE"]
NOT_BUILT_OPTIONS = {
    "tests/toolchain/probe.c": CFLAGS_PP,
    "tests/toolchain/audit/dynamic.c": [],
    "tests/toolchain/audit/large-symbol.c": [],
    "tests/toolchain/audit/static-libgcc.c": [],
}


def oracle(label, src, gcc_opts, tree, done):
    """Checks the declarations of one run with GCC (oracle.py); returns (checks,
    unchecked counts, error text or None). A check already made for the same source
    is not repeated (the key includes the source: a name can mean different things in
    different translation units)."""
    checks, unchecked = oracle_mod.checks(tree)
    asserts = []
    for key, test in checks:
        key = (src,) + key
        if key in done:
            continue
        done.add(key)
        asserts.append("_Static_assert(%s, \"slopcc type of %s\");" % (test, key[2]))
    if not asserts:
        return 0, unchecked, None
    pre = subprocess.run([CC, "-E", "-P"] + gcc_opts + [src], cwd=ROOT,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    if pre.returncode != 0:
        return 0, unchecked, "%s -E failed: %s" % (CC, pre.stderr.decode("utf-8", "replace"))
    flags = [o for o in gcc_opts if o[:2] not in ("-I", "-D", "-U") and o != "-Werror"]
    probe = pre.stdout + ("\n" + "\n".join(asserts) + "\n").encode()
    p = subprocess.run([CC, "-fsyntax-only", "-w"] + flags + ["-x", "c", "-"], cwd=ROOT,
                       input=probe, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    if p.returncode != 0:
        return len(asserts), unchecked, p.stderr.decode("utf-8", "replace")[:3000]
    return len(asserts), unchecked, None


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-parse: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    jobs = diff_gcc.jobs()
    runs = [(label, src, pp) for label, src, _, pp in jobs if src.endswith(".c")]
    min_runs = diff_gcc.MIN_RUNS - (len(jobs) - len(runs)) + len(NOT_BUILT_OPTIONS)
    gcc_opts = {label: opts for label, _, opts, _ in jobs}
    failures = 0
    for problem in diff_gcc.coverage(jobs):
        print("slopcc-parse: FAIL: " + problem)
        failures += 1
    if set(NOT_BUILT_OPTIONS) != {f for f in diff_gcc.NOT_BUILT if f.endswith(".c")}:
        print("slopcc-parse: FAIL: NOT_BUILT_OPTIONS does not match diff_gcc.NOT_BUILT's C files")
        failures += 1
    for src in sorted(NOT_BUILT_OPTIONS):
        label = src + " (not built by an audited binary)"
        runs.append((label, src, NOT_BUILT_OPTIONS[src]))
        # GCC options for the oracle: the toolchain probe's build is freestanding with
        # the production flags; the audit fixtures use the host compiler's defaults
        gcc_opts[label] = (["-std=c17", "-ffreestanding", "-nostdinc"] + NOT_BUILT_OPTIONS[src]
                           if NOT_BUILT_OPTIONS[src] else [])
    os.makedirs(OUT, exist_ok=True)
    unsupported = 0
    tree_bytes = 0
    done = set()
    oracle_checked = 0
    unchecked = {}
    for n, (label, src, pp) in enumerate(runs):
        out = os.path.join(OUT, "%03d-%s.tree" % (n, src.replace("/", "_")))
        p = subprocess.run([SLOPCC, "--dump-tree", "-o", out] + pp + [src], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        err = p.stderr.decode("utf-8", "replace")
        unsupported += err.count("error: not supported yet")
        if p.returncode != 0 or err != "" or p.stdout != b"":
            print("slopcc-parse: FAIL %s: status %d\n%s" % (label, p.returncode, err))
            failures += 1
            continue
        tree_bytes += os.path.getsize(out)
        if label in gcc_opts:
            with open(out, encoding="utf-8", errors="replace") as f:
                checked, classes, problem = oracle(label, src, gcc_opts[label], f.read(), done)
            oracle_checked += checked
            for cls, k in classes.items():
                unchecked[cls] = unchecked.get(cls, 0) + k
            if problem is not None:
                print("slopcc-parse: FAIL %s: %s disagrees with a type slopcc read:\n%s" %
                      (label, CC, problem))
                failures += 1
    if unsupported:
        print("slopcc-parse: FAIL: %d \"not supported yet\" diagnostics" % unsupported)
        failures += 1
    if len(runs) < min_runs:
        print("slopcc-parse: FAIL: only %d runs, expected at least %d" %
              (len(runs), min_runs))
        failures += 1
    if oracle_checked < MIN_ORACLE:
        print("slopcc-parse: FAIL: only %d declaration types checked by %s, expected at "
              "least %d" % (oracle_checked, CC, MIN_ORACLE))
        failures += 1
    if failures:
        print("slopcc-parse: FAIL (%d problems; %d runs)" % (failures, len(runs)))
        return 1
    print("slopcc-parse: types not checked by %s, by class (summed over the runs):" % CC)
    for cls in sorted(unchecked):
        print("slopcc-parse:   %8d %s" % (unchecked[cls], cls))
    print("slopcc-parse: PASS (%d parse runs of %d sources with the build's options, "
          "%d bytes of syntax tree; 0 not-supported diagnostics; %d declaration types "
          "equal to %s's)" %
          (len(runs), len({r[1] for r in runs}), tree_bytes, oracle_checked, CC))
    return 0


if __name__ == "__main__":
    sys.exit(main())
