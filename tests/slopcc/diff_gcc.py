#!/usr/bin/env python3
"""Differential test of `slopcc -E` against the build compiler (make slopcc-diff).

The preprocessing runs are taken from the real build, not from a hand-kept list:
`make -n -B` (a dry run that executes nothing) of every ELF-audit stamp of the
Makefile prints the compile command of every C and assembly (.S) object of every audited
binary -- sloplibc in all its variants, every component, every test program, the UBSan
builds. For each command, the source is preprocessed twice:

  - by `$CC -E` with all the options of that compile command except the ones that
    write files (-c, -o FILE, -MMD, -MP), so that -O2, -fno-pie, -fno-stack-protector
    and the rest give GCC the same predefined macros as in the real build;
  - by `slopcc -E` with the command's -I, -D and -U options in their order (the only
    preprocessing options slopcc has; it defines no macros for -O2 and the like).

The two outputs must be the same sequence of preprocessing tokens; white space and
line markers are ignored (tests/slopcc/pptokens.py). Commands that differ only in
options that leave GCC's predefined macros unchanged (compared with `$CC -dM -E`) are
run once. The first difference of each run is printed and the test fails.

An assembly source (.S, D-214) is also checked as an object, because the tokens do not
show white space: the text of `slopcc -E -P` and the source itself, each assembled by
`$CC -c` with the command's options, must give byte-identical objects.

What it does not cover: sources that no audited binary compiles (NOT_BUILT below, each
with its reason; the test fails on any other such file) and the case inputs of
slopcc-test (CASES). Files that cannot match are listed in EXCEPTIONS with the reason;
that list is also in docs/slopcc/README.md and is empty.

The number of runs must be at least MIN_RUNS, so the test cannot shrink silently:
raise MIN_RUNS when sources are added, and lower it only deliberately, with the
reason in the commit, when sources are removed.
"""

import os
import re
import shlex
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import pptokens  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CC = os.environ.get("CC", "gcc")
MAKE = os.environ.get("MAKE", "make")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
TIMEOUT = 300

# Directories whose C sources must all be compiled by some audited binary. The four
# that Stage 8 #14 names (D-095) must each contribute runs.
COMPONENTS = ["sloplibc", "slopbox", "slopsh", "slopcc", "slophello", "slopinit",
              "slopctl", "sloplogd", "sloplog", "slopcrypto", "slopauth", "getty", "login",
              "login-verify", "passwd", "slopuser", "slopnet", "tests"]
REQUIRED = ["sloplibc/", "slopbox/", "slopsh/", "slopcc/"]
NOT_BUILT = {
    "tests/toolchain/probe.c": "toolchain-check compiles it with its own flags to probe the compiler",
    "tests/toolchain/audit/dynamic.c": "a deliberately non-conforming ELF-audit fixture",
    "tests/toolchain/audit/large-symbol.c": "a deliberately non-conforming ELF-audit fixture",
    "tests/toolchain/audit/static-libgcc.c": "a deliberately non-conforming ELF-audit fixture",
    "tests/toolchain/start.S": "the startup code of toolchain-check's probe",
}
CASES = os.path.join("tests", "slopcc", "cases", "")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "diff")
MIN_RUNS = 400

# file -> reason; a listed file is compiled but its comparison is skipped.
EXCEPTIONS = {}

WRITES_FILES = {"-c", "-MMD", "-MP"}


def make_env():
    env = dict(os.environ)
    for k in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
        env.pop(k, None)
    return env


def compile_commands(suffixes=(".c",)):
    """The compile commands of every audited binary, from a dry run of make: those
    whose source ends in one of `suffixes`."""
    db = subprocess.run([MAKE, "-pq"], cwd=ROOT, env=make_env(),
                        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=TIMEOUT)
    stamp = re.compile(r"^(%s/\.audit-[^:\s$]+):" % re.escape(BUILD), re.M)
    stamps = sorted(set(stamp.findall(db.stdout.decode("utf-8", "replace"))))
    if not stamps:
        raise SystemExit("slopcc-diff: FAIL: make -pq lists no ELF-audit stamps under %s" % BUILD)
    # These recipes do not have individual audit stamps. Only inspect the
    # commands; no optional Rust inputs are needed for preprocessing.
    extra = [os.path.join(BUILD, "bin/thread-fault"),
             os.path.join(BUILD, "obj/tests/rust/native-init.o"), "rust-std-guest"]
    dry = subprocess.run([MAKE, "-n", "-B"] + stamps + extra, cwd=ROOT,
                         env=make_env(), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         timeout=TIMEOUT)
    if dry.returncode != 0:
        raise SystemExit("slopcc-diff: FAIL: make -n -B of the audit stamps failed:\n" +
                         dry.stderr.decode("utf-8", "replace"))
    text = dry.stdout.decode("utf-8", "replace").replace("\\\n", " ")
    cmds = []
    for line in text.splitlines():
        # Guest and test rules also use `-c source.c -o object`.
        if " -c " in line and ".c -o " in line:
            line = line.rsplit(" -o ", 1)[0]
        if " -c " not in line or not line.rstrip().endswith(suffixes):
            continue
        words = shlex.split(line)
        if CC not in words:
            raise SystemExit("slopcc-diff: FAIL: compile command without %s: %s" % (CC, line))
        words = words[words.index(CC) + 1:]
        src = words[-1]
        opts, i = [], 0
        while i < len(words) - 1:
            w = words[i]
            if w == "-o" or w == "-MF":
                i += 2
                continue
            if w not in WRITES_FILES:
                opts.append(w)
            i += 1
        cmds.append((src, opts))
    return cmds


def preprocessor_options(opts):
    """The -I/-D/-U options of `opts` in order (both spellings), and the others."""
    pp, other, i = [], [], 0
    while i < len(opts):
        w = opts[i]
        if w in ("-I", "-D", "-U"):
            pp.append(w + opts[i + 1])
            i += 2
            continue
        (pp if w[:2] in ("-I", "-D", "-U") else other).append(w)
        i += 1
    return pp, other


_predef_cache = {}


def predefined(other):
    key = tuple(other)
    if key not in _predef_cache:
        p = subprocess.run([CC] + other + ["-dM", "-E", "-x", "c", "/dev/null"], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        if p.returncode != 0:
            raise SystemExit("slopcc-diff: FAIL: %s -dM -E failed: %s" %
                             (CC, p.stderr.decode("utf-8", "replace")))
        _predef_cache[key] = "\n".join(sorted(p.stdout.decode("utf-8", "replace").splitlines()))
    return _predef_cache[key]


def jobs():
    """(label, source, gcc options, slopcc options) for every distinct run."""
    out, seen = [], set()
    for src, opts in compile_commands((".c", ".S")):
        pp, other = preprocessor_options(opts)
        key = (src, tuple(pp), predefined(other))
        if key in seen:
            continue
        seen.add(key)
        defs = [o for o in pp if not o.startswith("-I")]
        label = src + (" (%s)" % " ".join(defs) if defs else "")
        out.append((label, src, opts, pp))
    return out


def coverage(runs):
    """Problems with the set of compiled sources (empty if none)."""
    problems = []
    compiled = {src for _, src, _, _ in runs}
    for comp in COMPONENTS:
        found = []
        for dirpath, _, names in os.walk(os.path.join(ROOT, comp)):
            for n in names:
                if n.endswith((".c", ".S")):
                    found.append(os.path.relpath(os.path.join(dirpath, n), ROOT))
        found = [f for f in found if not f.startswith(CASES)]
        if not found:
            problems.append("no C sources under %s/" % comp)
        for f in sorted(found):
            if f not in compiled and f not in NOT_BUILT:
                problems.append("%s is compiled by no audited binary" % f)
    for f in NOT_BUILT:
        if f in compiled:
            problems.append("%s is listed in NOT_BUILT but is compiled" % f)
    for prefix in REQUIRED:
        if not any(src.startswith(prefix) for src in compiled):
            problems.append("no preprocessing run for %s" % prefix)
    if len(runs) < MIN_RUNS:
        problems.append("only %d preprocessing runs, expected at least %d" % (len(runs), MIN_RUNS))
    return problems


def preprocess(cmd):
    p = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def object_difference(src, gcc_opts, pp_opts):
    """Why the object of the assembly source `src` after `slopcc -E -P` is not the one
    `$CC -c` makes of `src`, or None if they are byte-identical."""
    os.makedirs(SCRATCH, exist_ok=True)
    text, ours, theirs = (os.path.join(SCRATCH, n) for n in ("asm.s", "slopcc.o", "cc.o"))
    data = []
    for cmd, out in (([SLOPCC, "-E", "-P"] + pp_opts + ["-o", text, src], None),
                     ([CC] + gcc_opts + ["-c", "-o", ours, text], ours),
                     ([CC] + gcc_opts + ["-c", "-o", theirs, src], theirs)):
        rc, _, err = preprocess(cmd)
        if rc != 0:
            return "%s failed (%d):\n%s" % (" ".join(cmd), rc, err)
        if out is not None:
            with open(out, "rb") as f:
                data.append(f.read())
    return None if data[0] == data[1] else "%s and %s differ" % (ours, theirs)


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-diff: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    runs = jobs()
    failures = 0
    for problem in coverage(runs):
        print("slopcc-diff: FAIL: " + problem)
        failures += 1
    compared = 0
    tokens = 0
    objects = 0
    for label, src, gcc_opts, pp_opts in runs:
        if src in EXCEPTIONS:
            print("slopcc-diff: SKIP %s: %s" % (label, EXCEPTIONS[src]))
            continue
        grc, gout, gerr = preprocess([CC, "-E"] + gcc_opts + [src])
        src_rc, sout, serr = preprocess([SLOPCC, "-E"] + pp_opts + [src])
        if grc != 0:
            print("slopcc-diff: FAIL %s: %s -E failed (%d):\n%s" % (label, CC, grc, gerr))
            failures += 1
            continue
        if src_rc != 0:
            print("slopcc-diff: FAIL %s: slopcc -E failed (%d):\n%s" % (label, src_rc, serr))
            failures += 1
            continue
        g = pptokens.tokens(gout)
        s = pptokens.tokens(sout)
        i = pptokens.first_difference(s, g)
        compared += 1
        if i is not None:
            print("slopcc-diff: FAIL %s: %s" % (label, pptokens.describe(s, g, i, "slopcc", CC)))
            failures += 1
            continue
        tokens += len(g)
        if src.endswith(".S"):
            why = object_difference(src, gcc_opts, pp_opts)
            if why is not None:
                print("slopcc-diff: FAIL %s: %s" % (label, why))
                failures += 1
                continue
            objects += 1
    if failures:
        print("slopcc-diff: FAIL (%d problems; %d preprocessing runs)" % (failures, len(runs)))
        return 1
    print("slopcc-diff: PASS (%d preprocessing runs from the build's compile commands, %d "
          "sources, %d tokens, identical to %s -E; %d runs of .S files also give %s's "
          "object; %d exceptions)" %
          (compared, len({r[1] for r in runs}), tokens, CC, objects, CC, len(EXCEPTIONS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
