#!/usr/bin/env python3
"""Regression tests for SLOPSH_LEFT_OUT (#393).

tests/slopsh/test_slopsh.py may leave out only the three 1 MiB-stack tests of D-149,
only on the unoptimised slopcc build's run trees (build/slop-run and build/slop-ubsan),
and must refuse unknown names, other tests, other builds (the GCC build, its UBSan
builds and the -O1 slopcc build) and a selection that leaves no test to run. Run the
suite script with a stand-in unittest runner that records the selected test names, so
nothing is built and no slopsh test runs.

Usage: slopsh-left-out-test.py MAKE
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", "build"))
WORK = (BUILD if BUILD.is_absolute() else ROOT / BUILD) / "test" / "slopsh-left-out"
SCRIPT = ROOT / "tests" / "slopsh" / "test_slopsh.py"
APPROVED = (
    "test_deep_recursion_through_nested_bodies",
    "test_eval_and_dot_nesting_with_a_small_stack",
    "test_nesting_limits_with_a_small_stack",
)
WRAPPER = r"""
import os
import runpy
import unittest

class Result:
    def __init__(self, count):
        self.testsRun = count
        self.skipped = []

    def wasSuccessful(self):
        return True

class Runner:
    def __init__(self, *args, **kwargs):
        pass

    def run(self, suite):
        names = [test._testMethodName for test in suite]
        with open(os.environ["SLOPSH_SEEN"], "w") as stream:
            stream.write("".join(name + "\n" for name in names))
        return Result(len(names))

unittest.TextTestRunner = Runner
runpy.run_path(os.environ["SLOPSH_SCRIPT"], run_name="__main__")
"""

failures = 0
checks = 0


def check(name, good, detail=""):
    global failures, checks
    checks += 1
    if not good:
        failures += 1
        print(f"slopsh-left-out-test: FAIL: {name}: {detail}", file=sys.stderr)


def run_suite(build, extra=None, wrapper=False, seen=None, unoptimised=False):
    env = {name: value for name, value in os.environ.items()
           if not name.startswith("SLOPSH_") and name != "BUILD"}
    env["BUILD"] = str(build)
    env.update(extra or {})
    if wrapper:
        env["SLOPSH_SCRIPT"] = str(SCRIPT)
        env["SLOPSH_SEEN"] = str(seen)
        command = [sys.executable, "-B", "-c", WRAPPER]
    else:
        command = [sys.executable, "-B", str(SCRIPT)]
    if unoptimised:
        command.append("--unoptimised-slopcc")
    return subprocess.run(command, cwd=ROOT, env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)


def make_variable(make, name, slopb_opt=""):
    result = subprocess.run(
        [make, "--no-print-directory", "-pq", "-f", "Makefile",
         f"SLOPB_OPT={slopb_opt}", ".slopsh-left-out-probe"],
        cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    match = re.search(rf"^{re.escape(name)} :?= ?(.*)$", result.stdout, re.M)
    return match.group(1).strip() if match else None


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: slopsh-left-out-test.py MAKE")
    make = sys.argv[1]
    shutil.rmtree(WORK, ignore_errors=True)
    for path in ("build", "build/slop-run", "build/slop-ubsan",
                 "build/slop-O1-run", "build/slop-O1-ubsan"):
        (WORK / path).mkdir(parents=True, exist_ok=True)

    seen = WORK / "seen-all"
    result = run_suite(WORK / "build", wrapper=True, seen=seen)
    names = seen.read_text().split() if seen.exists() else []
    check("the default build runs every test when SLOPSH_LEFT_OUT is unset",
          result.returncode == 0 and f"PASS ({len(names)} tests)" in result.stdout
          and len(names) > len(APPROVED),
          f"status {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")
    check("the three D-149 small-stack tests exist", all(n in names for n in APPROVED),
          f"names: {names!r}")

    result = run_suite(WORK / "build/slop-run",
                       {"SLOPSH_LEFT_OUT": " ".join(names)}, unoptimised=True)
    check("a selection that leaves no test to run is refused",
          result.returncode != 0 and "PASS" not in result.stdout
          and "leaves no tests to run" in result.stderr,
          f"status {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")

    expected = [name for name in names if name not in APPROVED]
    for label, build, extra in (
            ("plain", WORK / "build/slop-run", {}),
            ("UBSan", WORK / "build/slop-ubsan", {"SLOPSH_UBSAN": "1"})):
        seen = WORK / f"seen-{label}"
        settings = {"SLOPSH_LEFT_OUT": " ".join(APPROVED),
                    "SLOPSH_LEFT_OUT_REASON": "runs on the -O1 build, slopcc-slopsh-opt-test",
                    **extra}
        result = run_suite(build, settings, wrapper=True, seen=seen, unoptimised=True)
        suffix = "-ubsan" if label == "UBSan" else ""
        check(f"the approved selection is accepted on the {label} unoptimised slopcc build",
              result.returncode == 0
              and f"slopsh-test{suffix}: PASS ({len(expected)} tests)" in result.stdout
              and seen.exists() and seen.read_text().split() == expected
              and all(f"LEFT OUT: {name}: runs on the -O1 build, slopcc-slopsh-opt-test"
                      in result.stdout for name in APPROVED),
              f"status {result.returncode}, stdout {result.stdout!r}, "
              f"stderr {result.stderr!r}")

    for label, build, extra in (
            ("the GCC build", WORK / "build", {}),
            ("GCC under slop-run", WORK / "gcc/slop-run", {}),
            ("GCC under slop-ubsan", WORK / "gcc/slop-ubsan", {"SLOPSH_UBSAN": "1"}),
            ("the GCC UBSan build", WORK / "build", {"SLOPSH_UBSAN": "1"}),
            ("the plain -O1 slopcc build", WORK / "build/slop-O1-run", {}),
            ("the UBSan -O1 slopcc build", WORK / "build/slop-O1-ubsan", {"SLOPSH_UBSAN": "1"})):
        seen = WORK / "seen-rejected"
        result = run_suite(build, {"SLOPSH_LEFT_OUT": " ".join(APPROVED), **extra},
                           wrapper=True, seen=seen)
        check(f"the approved selection is refused on {label}",
              result.returncode != 0 and "PASS" not in result.stdout
              and "unoptimised slopcc build" in result.stderr,
              f"status {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")

    result = run_suite(WORK / "build/slop-run",
                       {"SLOPSH_LEFT_OUT": " ".join(APPROVED) + " test_no_such_test"},
                       wrapper=True, seen=WORK / "seen-unknown")
    check("an unknown test name is still refused",
          result.returncode != 0 and "PASS" not in result.stdout
          and "names no test: test_no_such_test" in result.stderr,
          f"status {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")

    other = next(name for name in names if name not in APPROVED)
    result = run_suite(WORK / "build/slop-run", {"SLOPSH_LEFT_OUT": other},
                       wrapper=True, seen=WORK / "seen-other", unoptimised=True)
    check("a valid test outside D-149's three is refused",
          result.returncode != 0 and "PASS" not in result.stdout
          and "outside D-149's small-stack tests" in result.stderr and other in result.stderr,
          f"status {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}")

    check("the Makefile's SLOPSH_SLOPCC_LEFT_OUT names exactly D-149's three tests",
          make_variable(make, "SLOPSH_SLOPCC_LEFT_OUT") == " ".join(APPROVED),
          repr(make_variable(make, "SLOPSH_SLOPCC_LEFT_OUT")))
    check("SLOPB_OPT=-O1 leaves nothing out in the Makefile",
          make_variable(make, "SLOPSH_SLOPCC_LEFT_OUT", "-O1") == "",
          repr(make_variable(make, "SLOPSH_SLOPCC_LEFT_OUT", "-O1")))
    source = "".join(path.read_text()
                     for path in [ROOT / "Makefile", *sorted(ROOT.glob("*/rules.mk"))])
    check("only the two slopcc slopsh targets pass SLOPSH_SLOPCC_LEFT_OUT",
          source.count('SLOPSH_LEFT_OUT="$(SLOPSH_SLOPCC_LEFT_OUT)"') == 2)
    # Clean up before returning; report a reproducible failure above.
    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"slopsh-left-out-test: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"slopsh-left-out-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
