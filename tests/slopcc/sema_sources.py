#!/usr/bin/env python3
"""Whole-source test of slopcc's semantic analysis (make slopcc-sema; docs/slopcc/README.md §6).

1. Every C source of every component and every C test program is analysed by
   `slopcc --dump-types` with the -I, -D and -U options of its real compile command:
   the runs of `make slopcc-diff` (tests/slopcc/diff_gcc.py, derived from `make -n -B`
   of every ELF-audit stamp) without those of assembly sources (`.S`), which both
   modes refuse (D-214), plus the C sources no audited binary compiles
   (diff_gcc.NOT_BUILT) with their own options. Each run must exit 0 with nothing on
   standard error, and its dump must have no node typed <error> or <none> (an
   expression the analysis gave up on without a diagnostic, or never reached); there
   must be at least diff_gcc.MIN_RUNS + 4 runs, less the assembly runs. A source in
   EXCEPTIONS must fail with exactly the listed diagnostics (for an open question for
   the owner), so the exception cannot hide anything else; there is none now.

2. GCC is the oracle for what the analysis computed (oracle.py): for every run,
   the layout of every file-scope struct and union (sizeof, _Alignof, offsetof of every
   member, the position and width of every bit-field), every enumerator's value, every
   tagged enum's compatible type and the completed type of every file-scope object,
   function and typedef, and the value of every sizeof, _Alignof and offsetof of a type
   name whose types file scope can name are checked by $CC on the preprocessed
   source. Each distinct item is checked once (headers repeat). At least MIN_ORACLE
   checks must run; what cannot be named at file scope is counted.

3. The same oracle runs on the analysed-tree cases tests/slopcc/sema/*.c.in, so their
   expected layouts and types are GCC's too.

4. Deliberately wrong programs: every case of tests/slopcc/sema/wrong.cases violates
   one rule; $CC -std=c17 -pedantic-errors must reject it and slopcc must reject it with
   its first diagnostic on the given line. Every program of sema/valid.cases (mostly
   regression cases of wrong rejections) must be accepted by both, and every program of
   sema/gcc-differences.cases (the recorded differences from GCC)
   must get slopcc's stated verdict and the opposite one from GCC.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# a dump line whose node is typed <error> or <none>; a string literal's text (in quotes)
# never matches
UNTYPED = re.compile(r'^ *[^"\n]*: <(?:error|none)>(?: |$)', re.M)
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import diff_gcc  # noqa: E402
import oracle  # noqa: E402
import parse_sources  # noqa: E402

CC = os.environ.get("CC", "gcc")
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
OUT = os.path.join(BUILD, "test", "slopcc", "sema")
TIMEOUT = 300
MIN_ORACLE = 5400
CASE_FLAGS = ["-std=c17"]

# source -> (reason, exact diagnostics with FILE for the source's path)
EXCEPTIONS = {}


def run_slopcc(args):
    p = subprocess.run([SLOPCC] + args, cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT)
    return p.returncode, p.stdout, p.stderr.decode("utf-8", "replace")


def check_with_gcc(src, gcc_opts, dump, done, n):
    text, bitprobes, checks, skipped = oracle.probes(dump, done, "__slopprobe")
    if checks == 0:
        return 0, skipped, []
    pre = subprocess.run([CC, "-E", "-P"] + gcc_opts + [src], cwd=ROOT,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    if pre.returncode != 0:
        return checks, skipped, ["%s -E failed: %s" % (CC, pre.stderr.decode("utf-8", "replace"))]
    flags = [o for o in gcc_opts if o[:2] not in ("-I", "-D", "-U") and o != "-Werror"]
    return checks, skipped, oracle.gcc_check(CC, pre.stdout, text, bitprobes, flags, ROOT)


def difference_cases(path):
    """sema/gcc-differences.cases: (name, source, None to accept or the line of the
    first error) of each program where slopcc differs from GCC by the owner's decision;
    `#` lines after a verdict are comments."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        source, verdict = ("\n" + rest).split("\n>>> ", 1)
        verdict = verdict.split("\n", 1)[0].strip()
        line = None if verdict == "accept" else int(verdict.split()[1])
        out.append((name.strip(), source[1:] + "\n", line))
    return out


def valid_cases():
    path = os.path.join(HERE, "sema", "valid.cases")
    with open(path, encoding="utf-8") as f:
        text = f.read()
    return [(b.split("\n", 1)[0].strip(), b.split("\n", 1)[1])
            for b in re.split(r"^### ", text, flags=re.M)[1:]]


def wrong_cases():
    path = os.path.join(HERE, "sema", "wrong.cases")
    with open(path, encoding="utf-8") as f:
        text = f.read()
    out = []
    for block in re.split(r"^### ", text, flags=re.M)[1:]:
        name, rest = block.split("\n", 1)
        source, line = ("\n" + rest).split("\n>>> ", 1)
        out.append((name.strip(), source[1:] + "\n", int(line.strip())))
    return out


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-sema: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    jobs = diff_gcc.jobs()
    runs = [(label, src, pp, opts) for label, src, opts, pp in jobs if src.endswith(".c")]
    min_runs = (diff_gcc.MIN_RUNS - (len(jobs) - len(runs)) +
                len(parse_sources.NOT_BUILT_OPTIONS))
    failures = 0
    for problem in diff_gcc.coverage(jobs):
        print("slopcc-sema: FAIL: " + problem)
        failures += 1
    for src in sorted(parse_sources.NOT_BUILT_OPTIONS):
        opts = parse_sources.NOT_BUILT_OPTIONS[src]
        runs.append((src + " (not built by an audited binary)", src, opts, ["-std=c17"] + opts))
    os.makedirs(OUT, exist_ok=True)
    done = set()
    checked = analysed = 0
    skipped = set()
    exceptions_seen = set()
    for n, (label, src, pp, gcc_opts) in enumerate(runs):
        out = os.path.join(OUT, "%03d-%s.types" % (n, src.replace("/", "_")))
        rc, stdout, err = run_slopcc(["--dump-types", "-o", out] + pp + [src])
        if src in EXCEPTIONS:
            want = EXCEPTIONS[src][1].replace("FILE", src)
            if rc == 1 and err == want and stdout == b"":
                exceptions_seen.add(src)
                print("slopcc-sema: EXCEPTION %s: %s" % (label, EXCEPTIONS[src][0]))
            else:
                print("slopcc-sema: FAIL %s: expected exactly the listed diagnostics of the "
                      "exception, got status %d:\n%s" % (label, rc, err))
                failures += 1
            continue
        rc2, stdout2, err2 = run_slopcc(["-fsyntax-only"] + pp + [src])
        if rc != 0 or err != "" or stdout != b"" or rc2 != 0 or err2 != "" or stdout2 != b"":
            print("slopcc-sema: FAIL %s: status %d (-fsyntax-only %d)\n%s%s" %
                  (label, rc, rc2, err, err2))
            failures += 1
            continue
        analysed += 1
        with open(out, encoding="utf-8", errors="replace") as f:
            dump = f.read()
        bad = UNTYPED.search(dump)
        if bad is not None:
            print("slopcc-sema: FAIL %s: status 0 without diagnostics, but the dump has an "
                  "untyped node:\n%s" % (label, bad.group(0).strip()))
            failures += 1
            continue
        c, s, problems = check_with_gcc(src, gcc_opts, dump, done, n)
        checked += c
        skipped.update(s)
        for problem in problems:
            print("slopcc-sema: FAIL %s: %s disagrees:\n%s" % (label, CC, problem))
            failures += 1
    for src in EXCEPTIONS:
        if src not in exceptions_seen and not any(r[1] == src for r in runs):
            print("slopcc-sema: FAIL: exception %s has no run" % src)
            failures += 1
    # the analysed-tree cases
    case_dir = os.path.join(HERE, "sema")
    case_checks = 0
    for name in sorted(os.listdir(case_dir)):
        if not name.endswith(".c.in"):
            continue
        path = os.path.relpath(os.path.join(case_dir, name), ROOT)
        rc, stdout, err = run_slopcc(["--dump-types", path])
        if rc != 0:
            print("slopcc-sema: FAIL case %s: status %d\n%s" % (name, rc, err))
            failures += 1
            continue
        c, s, problems = check_with_gcc(path, ["-x", "c"] + CASE_FLAGS, stdout.decode("utf-8", "replace"),
                                set(), 0)
        case_checks += c
        skipped.update("%s: %s" % (name, x) for x in s)
        for problem in problems:
            print("slopcc-sema: FAIL case %s: %s disagrees:\n%s" % (name, CC, problem))
            failures += 1
    # deliberately wrong programs
    wrong = wrong_cases()
    wdir = os.path.join(OUT, "wrong")
    os.makedirs(wdir, exist_ok=True)
    for name, source, line in wrong:
        path = os.path.join(wdir, name + ".c")
        with open(path, "w", encoding="utf-8") as f:
            f.write(source)
        g = subprocess.run([CC, "-std=c17", "-pedantic-errors", "-fsyntax-only", path],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        if g.returncode == 0:
            print("slopcc-sema: FAIL wrong program %s: %s -std=c17 -pedantic-errors accepts it "
                  "(the case is not a wrong program)" % (name, CC))
            failures += 1
        rc, stdout, err = run_slopcc(["-fsyntax-only", path])
        first = err.splitlines()[0] if err else ""
        if rc != 1 or not first.startswith("%s:%d: error: " % (path, line)):
            print("slopcc-sema: FAIL wrong program %s: slopcc status %d, expected an error on "
                  "line %d first:\n%s" % (name, rc, line, err))
            failures += 1
    # valid programs: GCC and slopcc must both accept them
    good = valid_cases()
    vdir = os.path.join(OUT, "valid")
    os.makedirs(vdir, exist_ok=True)
    for name, source in good:
        path = os.path.join(vdir, name + ".c")
        with open(path, "w", encoding="utf-8") as f:
            f.write(source)
        g = subprocess.run([CC, "-std=c17", "-pedantic-errors", "-fsyntax-only", path],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        if g.returncode != 0:
            print("slopcc-sema: FAIL valid program %s: %s -std=c17 -pedantic-errors rejects "
                  "it:\n%s" % (name, CC, g.stderr.decode("utf-8", "replace")[:2000]))
            failures += 1
        rc, stdout, err = run_slopcc(["-fsyntax-only", path])
        if rc != 0 or err != "":
            print("slopcc-sema: FAIL valid program %s: slopcc status %d:\n%s" % (name, rc, err))
            failures += 1
    # recorded differences: slopcc gives the stated verdict, GCC the other one
    diffs = difference_cases(os.path.join(HERE, "sema", "gcc-differences.cases"))
    ddir = os.path.join(OUT, "differences")
    os.makedirs(ddir, exist_ok=True)
    for name, source, line in diffs:
        path = os.path.join(ddir, name + ".c")
        with open(path, "w", encoding="utf-8") as f:
            f.write(source)
        g = subprocess.run([CC, "-std=c17", "-pedantic-errors", "-fsyntax-only", path],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        if (g.returncode == 0) != (line is not None):
            print("slopcc-sema: FAIL difference %s: %s %s it, so it is no difference" %
                  (name, CC, "accepts" if g.returncode == 0 else "rejects"))
            failures += 1
        rc, stdout, err = run_slopcc(["-fsyntax-only", path])
        first = err.splitlines()[0] if err else ""
        if (line is None and (rc != 0 or err != "")) or \
                (line is not None and (rc != 1 or not first.startswith("%s:%d: error: " %
                                                                         (path, line)))):
            print("slopcc-sema: FAIL difference %s: slopcc status %d:\n%s" % (name, rc, err))
            failures += 1
    if analysed + len(exceptions_seen) < min_runs:
        print("slopcc-sema: FAIL: only %d runs, expected at least %d" %
              (analysed + len(exceptions_seen), min_runs))
        failures += 1
    if checked < MIN_ORACLE:
        print("slopcc-sema: FAIL: only %d items checked by %s, expected at least %d" %
              (checked, CC, MIN_ORACLE))
        failures += 1
    for s in sorted(skipped):
        print("slopcc-sema: not compared: " + s)
    if failures:
        print("slopcc-sema: FAIL (%d problems; %d runs)" % (failures, len(runs)))
        return 1
    print("slopcc-sema: PASS (%d runs of %d sources analysed without diagnostics, %d listed "
          "exception%s; %d items of the sources and %d of the cases equal to %s's; %d not "
          "compared; %d wrong programs rejected by %s and slopcc, %d valid programs accepted by "
          "both, %d recorded differences from %s confirmed)" %
          (analysed, len({r[1] for r in runs}), len(exceptions_seen),
           "" if len(exceptions_seen) == 1 else "s", checked, case_checks, CC, len(skipped),
           len(wrong), CC, len(good), len(diffs), CC))
    return 0


if __name__ == "__main__":
    sys.exit(main())
