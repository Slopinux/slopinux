#!/usr/bin/env python3
"""Whole-source parse test of slopcc (make slopcc-parse; docs/SLOPCC.md §5).

Every C source of every component and every C test program is preprocessed and
parsed by `slopcc --dump-tree` with the -I, -D and -U options of its real compile
command. The runs are the ones of `make slopcc-diff` (tests/slopcc/diff_gcc.py): they
are derived from `make -n -B` of every ELF-audit stamp, so a new source or a changed
option is covered without editing a list. The sources no audited binary compiles
(diff_gcc.NOT_BUILT) are parsed too, with the options their own build uses.

Each run must exit 0 with nothing on standard error: the whole tree is built and
dumped (to a file under build/test/slopcc/parse, which a failing run's diagnostics
name). There are no exceptions; a source that cannot be parsed is a failure, and
"not supported yet" diagnostics are counted and must be zero (owner decision of
2026-12-06: slopcc supports the GCC constructs the sources use).

The number of runs must be at least diff_gcc.MIN_RUNS plus the NOT_BUILT files.

GCC as an oracle for the declarations: for every file-scope declaration and typedef
and every member of a file-scope struct or union with a tag, the type slopcc read is
written back as C (treetypes.py) and checked by the build compiler on the
preprocessed source with `_Static_assert(__builtin_types_compatible_p(...))`. Each
distinct (name, type) is checked once, in the first run that declares it. Types that
cannot be written back (array sizes with sizeof, casts or character constants;
anonymous tags; bit-fields) are counted as skipped. At least MIN_ORACLE checks must run.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import diff_gcc  # noqa: E402
import treetypes  # noqa: E402

CC = os.environ.get("CC", "gcc")
MIN_ORACLE = 3750
SPECIFIERS = re.compile(r"^(?:extern |static |auto |register |_Thread_local |inline |"
                        r"_Noreturn |_Alignas\([^()]*(?:\([^()]*\)[^()]*)*\) )*")

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
SLOPCC = os.path.join(BUILD, "bin", "slopcc")
OUT = os.path.join(BUILD, "test", "slopcc", "parse")
TIMEOUT = 300

# The options the NOT_BUILT sources are compiled with outside the audited builds:
# probe.c with the production CFLAGS (Makefile toolchain-check), the audit fixtures
# with the host compiler's defaults (scripts/tests/elf-audit-test.sh; they include
# no headers).
CFLAGS_PP = ["-Isloplibc/include", "-Isloplibc/arch/x86_64", "-Islopinit", "-Isloplog",
             "-U_FORTIFY_SOURCE"]
NOT_BUILT_OPTIONS = {
    "tests/toolchain/probe.c": CFLAGS_PP,
    "tests/toolchain/audit/dynamic.c": [],
    "tests/toolchain/audit/large-symbol.c": [],
    "tests/toolchain/audit/static-libgcc.c": [],
}


def strip_decl(rest):
    """The type of a declaration line's text after 'NAME: '."""
    if rest.endswith("]") and " [" in rest:
        rest = rest[:rest.rindex(" [")]
    return SPECIFIERS.sub("", rest)


def oracle_checks(tree):
    """(key, assertion) for the file-scope declarations and tagged members of a dump."""
    checks, skipped = [], 0
    tag = None
    for line in tree.splitlines():
        if not line.startswith(" "):
            tag = None
            m = re.match(r"^(var|function|typedef|definition) \S+ (\w+): (.*)$", line)
            if m:
                word, name, rest = m.groups()
                try:
                    ctype = treetypes.c_type(strip_decl(rest))
                except treetypes.Unsupported:
                    skipped += 1
                    continue
                expr = name if word == "typedef" else "__typeof__(%s)" % name
                checks.append(((word == "typedef", name, ctype),
                               "__builtin_types_compatible_p(%s, %s)" % (expr, ctype)))
                continue
            m = re.match(r"^define \S+: ((?:struct|union) \w+)@\S+$", line)
            if m:
                tag = m.group(1)
            continue
        m = re.match(r"^  member \S+ (\w+): (.*)$", line)
        if tag is None or not m:
            continue
        name, rest = m.groups()
        if " : " in rest:
            skipped += 1  # bit-field: no __typeof__
            continue
        try:
            ctype = treetypes.c_type(strip_decl(rest))
        except treetypes.Unsupported:
            skipped += 1
            continue
        checks.append(((tag, name, ctype), "__builtin_types_compatible_p(__typeof__(((%s *)0)->%s), %s)"
                       % (tag, name, ctype)))
    return checks, skipped


def oracle(label, src, gcc_opts, tree, done):
    """Checks the new declarations of one run with GCC; returns (checks, skipped, error)."""
    checks, skipped = oracle_checks(tree)
    asserts = []
    for key, test in checks:
        if key in done:
            continue
        done.add(key)
        asserts.append("_Static_assert(%s, \"slopcc type of %s\");" % (test, key[1]))
    if not asserts:
        return 0, skipped, None
    pre = subprocess.run([CC, "-E", "-P"] + gcc_opts + [src], cwd=ROOT,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    if pre.returncode != 0:
        return 0, skipped, "%s -E failed: %s" % (CC, pre.stderr.decode("utf-8", "replace"))
    flags = [o for o in gcc_opts if o[:2] not in ("-I", "-D", "-U") and o != "-Werror"]
    probe = pre.stdout + ("\n" + "\n".join(asserts) + "\n").encode()
    p = subprocess.run([CC, "-fsyntax-only", "-w"] + flags + ["-x", "c", "-"], cwd=ROOT,
                       input=probe, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    if p.returncode != 0:
        return len(asserts), skipped, p.stderr.decode("utf-8", "replace")[:3000]
    return len(asserts), skipped, None


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-parse: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    jobs = diff_gcc.jobs()
    runs = [(label, src, pp) for label, src, _, pp in jobs]
    gcc_opts = {label: opts for label, _, opts, _ in jobs}
    failures = 0
    for problem in diff_gcc.coverage([(r[0], r[1], None, r[2]) for r in runs]):
        print("slopcc-parse: FAIL: " + problem)
        failures += 1
    if set(NOT_BUILT_OPTIONS) != set(diff_gcc.NOT_BUILT):
        print("slopcc-parse: FAIL: NOT_BUILT_OPTIONS does not match diff_gcc.NOT_BUILT")
        failures += 1
    for src in sorted(NOT_BUILT_OPTIONS):
        runs.append((src + " (not built by an audited binary)", src, NOT_BUILT_OPTIONS[src]))
    os.makedirs(OUT, exist_ok=True)
    unsupported = 0
    tree_bytes = 0
    done = set()
    oracle_checked = oracle_skipped = 0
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
                checked, skipped, problem = oracle(label, src, gcc_opts[label], f.read(), done)
            oracle_checked += checked
            oracle_skipped += skipped
            if problem is not None:
                print("slopcc-parse: FAIL %s: %s disagrees with a type slopcc read:\n%s" %
                      (label, CC, problem))
                failures += 1
    if unsupported:
        print("slopcc-parse: FAIL: %d \"not supported yet\" diagnostics" % unsupported)
        failures += 1
    if len(runs) < diff_gcc.MIN_RUNS + len(NOT_BUILT_OPTIONS):
        print("slopcc-parse: FAIL: only %d runs, expected at least %d" %
              (len(runs), diff_gcc.MIN_RUNS + len(NOT_BUILT_OPTIONS)))
        failures += 1
    if oracle_checked < MIN_ORACLE:
        print("slopcc-parse: FAIL: only %d declaration types checked by %s, expected at "
              "least %d" % (oracle_checked, CC, MIN_ORACLE))
        failures += 1
    if failures:
        print("slopcc-parse: FAIL (%d problems; %d runs)" % (failures, len(runs)))
        return 1
    print("slopcc-parse: PASS (%d parse runs of %d sources with the build's options, "
          "%d bytes of syntax tree; 0 not-supported diagnostics; %d declaration types "
          "equal to %s's, %d not expressible)" %
          (len(runs), len({r[1] for r in runs}), tree_bytes, oracle_checked, CC,
           oracle_skipped))
    return 0


if __name__ == "__main__":
    sys.exit(main())
