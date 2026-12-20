#!/usr/bin/env python3
"""The time limits of tests/slopcc/limits.py and their use (make slopcc-limits-test;
D-152 choice 13, docs/slopcc/README.md §19 "Time limits on stage 2").

Every suite that reads a limit from there is imported with SLOPCC_LIMITS unset and with
SLOPCC_LIMITS=stage2, its function that starts a program is called with a stand-in for
subprocess.run that only writes down the limit it is given, and the limit must be the one
pinned here: for the GCC build of the tools the limits of before, for stage 2 the measured
ones. The two recipes whose `timeout` bounds a whole fuzzer must ask limits.py, which must
print the pinned value. No tool and no test program runs. The table must hold these
entries and no other, and a value of SLOPCC_LIMITS that names no build must be refused.
(That the stage-2 recipes set SLOPCC_LIMITS=stage2 is checked by
slopcc-stage2-suites-check.)
"""

import importlib
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

# name: (GCC's build, stage 2); None: no limit of the suite's own is passed on.
PINNED = {
    "slopas-test": (120, 1410),
    "slopcc-ubsan-libc": (900, 5190),
    "slopcc-ubsan-libc run": (None, 1710),
    "slopcc-codegen-test": (300, 930),
    "slopcc-codegen-fuzz": (300, 1530),
    "slopcc-run-test": (120, 150),
    "slopcc-abi-matrix": (600, 1560),
    "slopcc-opt-test": (120, 150),
    "slopld-test rescan": (60, 90),
    "slopld-diff run": (120, 150),
    "slopcc-fuzz": (600, 660),
    "slopas-fuzz": (1200, 2550),
}
# The suites whose run() starts every program with the one limit.
RUN = {"slopas-test": "test_slopas", "slopcc-ubsan-libc": "ubsan_libc",
       "slopcc-codegen-test": "test_codegen", "slopcc-codegen-fuzz": "codegen_fuzz",
       "slopcc-opt-test": "test_opt", "slopcc-run-test": "test_run",
       "slopcc-abi-matrix": "abi_matrix"}
# The recipes, by the program their `timeout` starts.
RECIPES = {"slopcc-fuzz": "$(SLOPCC_PP_FUZZ)", "slopas-fuzz": "env"}

problems = []


class Seen(Exception):
    """Ends a suite's function at the first program it would start."""


def seen_by(function, *args):
    """(limit, RUN_TIMEOUT in the environment) of the program function(*args) starts."""
    got = []

    def stand_in(_argv, timeout=None, env=None, **_kw):
        got.append((timeout, (env or {}).get("RUN_TIMEOUT")))
        raise Seen
    real, subprocess.run = subprocess.run, stand_in
    try:
        function(*args)
    except Seen:
        pass
    finally:
        subprocess.run = real
    return got[0] if got else ("no program started", None)


def module(name, build):
    os.environ.pop("SLOPCC_LIMITS", None)
    if build:
        os.environ["SLOPCC_LIMITS"] = build
    for m in ("limits", "ld_diff", name):
        sys.modules.pop(m, None)
    return importlib.import_module(name)


def expect(what, build, got, want):
    if got != want:
        problems.append("%s with %s tools: the limit is %s, expected %s" %
                        (what, build or "GCC-built", got, want))


def libc_test_run(m):
    """What ubsan_libc.suite gives scripts/tests/libc-test.sh."""
    m.install = lambda *_: None
    return seen_by(m.suite, "limits-test", {"": "", "-debug": ""})


def rescan_run(m, scratch):
    """The limit of the bounded-rescan link, its input reduced to an empty archive."""
    m.ew.archive = lambda *_: b""
    m.range = lambda *_: range(1)
    return seen_by(m.run_rescan_bound, scratch)[0]


def printed(name):
    p = subprocess.run([sys.executable, os.path.join(HERE, "limits.py"), name],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=60)
    return p.stdout.strip() if p.returncode == 0 else "status %d" % p.returncode


def main():
    os.environ.pop("RUN_TIMEOUT", None)
    with open(os.path.join(ROOT, "Makefile"), encoding="utf-8") as f:
        makefile = f.read()
    for name, program in RECIPES.items():
        if "\t@timeout $$($(PYTHON) tests/slopcc/limits.py %s) %s " % (name, program) \
                not in makefile:
            problems.append("%s's recipe does not take its time limit from limits.py" % name)
    for i, build in enumerate(("", "stage2")):
        want = {name: pair[i] for name, pair in PINNED.items()}
        limits = module("limits", build)
        expect("the table", build, {n: limits.limit(n) for n in limits.LIMITS}, want)
        for name, script in RUN.items():
            expect(script + ".run", build, seen_by(module(script, build).run, ["x"])[0],
                   want[name])
        with tempfile.TemporaryDirectory() as scratch:
            m = module("ld_diff", build)
            m.WORK = scratch
            expect("ld_diff.run_program", build,
                   seen_by(m.run_program, "x", [], b"", "x")[0], want["slopld-diff run"])
            expect("test_ld.run_rescan_bound", build,
                   rescan_run(module("test_ld", build), scratch), want["slopld-test rescan"])
        for name in RECIPES:
            expect("limits.py " + name, build, printed(name), str(want[name]))
        m = module("ubsan_libc", build)
        run = want["slopcc-ubsan-libc run"]
        expect("ubsan_libc's libc-test.sh", build, libc_test_run(m),
               (want["slopcc-ubsan-libc"], None if run is None else str(run)))
        os.environ["RUN_TIMEOUT"] = "77"
        expect("ubsan_libc's libc-test.sh with RUN_TIMEOUT=77", build, libc_test_run(m),
               (want["slopcc-ubsan-libc"], "77"))
        del os.environ["RUN_TIMEOUT"]
    try:
        module("limits", "stage3").limit("slopas-test")
        problems.append("SLOPCC_LIMITS=stage3 is accepted")
    except SystemExit:
        pass
    for p in problems:
        print("slopcc-limits-test: FAIL: " + p)
    if problems:
        return 1
    print("slopcc-limits-test: PASS (%d limits for each of 2 builds)" % len(PINNED))
    return 0


if __name__ == "__main__":
    sys.exit(main())
