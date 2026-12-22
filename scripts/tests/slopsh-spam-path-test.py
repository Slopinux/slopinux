#!/usr/bin/env python3
"""Check that the slopcc slopsh suites give test_slopsh.py a usable spam path.

The slopcc suites run in build/slop-run/, whose bin/, lib/ and obj/ link into
build/slop/. With a relative command-line BUILD, make's BUILD stays relative while the
suite's BUILD is absolute: SLOPSH_SPAM must therefore be absolute (or resolved by
test_slopsh.py) before the completion test creates its spam symlink in the per-test work
directory. A relative target would resolve below that directory and be broken (issue #394).

This test runs `make -n` with a relative BUILD for both slopcc slopsh targets, checks the
SLOPSH_SPAM they pass, and exercises the completion test's symlink setup with a
placeholder spam file, without building either suite.

Usage: slopsh-spam-path-test.py MAKE
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TARGETS = ("slopsh-test-slopcc", "slopsh-test-ubsan-slopcc")
TEST_SLOPSH = ROOT / "tests" / "slopsh" / "test_slopsh.py"


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: slopsh-spam-path-test.py MAKE")
    make = sys.argv[1]
    probe_name = Path("build") / f"slopsh-spam-probe-{os.getpid()}"
    probe = ROOT / probe_name
    if probe.exists():
        sys.exit(f"slopsh-spam-path-test: {probe} already exists")
    failures = 0
    checks = 0

    def check(name, good, detail=""):
        nonlocal failures, checks
        checks += 1
        if good:
            print(f"slopsh-spam-path-test: PASS: {name}")
        else:
            failures += 1
            print(f"slopsh-spam-path-test: FAIL: {name}: {detail}")

    try:
        spam = probe / "bin" / "spam"
        for target in TARGETS:
            result = subprocess.run(
                [make, "--no-print-directory", "-n", f"BUILD={probe_name}", target],
                cwd=ROOT, capture_output=True, text=True, check=False)
            found = re.findall(r'SLOPSH_SPAM="([^"]*)"', result.stdout)
            recipe_ok = (result.returncode == 0
                         and "tests/slopsh/test_slopsh.py" in result.stdout
                         and len(found) == 1)
            check(f"{target} dry run reaches the suite with one SLOPSH_SPAM",
                  recipe_ok,
                  f"exit {result.returncode}, found {found!r}, stderr: "
                  f"{result.stderr.strip()}")
            if not recipe_ok:
                continue
            value = found[0]
            expected = str(spam)
            absolute = Path(value).is_absolute()
            check(f"{target} passes an absolute SLOPSH_SPAM",
                  absolute and os.path.normpath(value) == expected,
                  f"got {value!r}, expected {expected!r}")

            # The test's work directory is below SLOPB_RUN, not the directory make ran
            # in: a relative symlink target points at the wrong place.
            spam.parent.mkdir(parents=True, exist_ok=True)
            spam.write_text("#!/bin/sh\nexit 0\n")
            spam.chmod(0o755)
            work = probe / "slop-run" / "test" / f"slopsh-{target}"
            work.mkdir(parents=True)
            link = work / "spam"
            link.symlink_to(value)
            check(f"{target} SLOPSH_SPAM symlink resolves from the test work directory",
                  link.is_file(), f"{link} -> {value!r}")

        # The suite also resolves a relative SLOPSH_SPAM override itself, for runs
        # outside make or with an old variable.
        spam.parent.mkdir(parents=True, exist_ok=True)
        spam.write_text("#!/bin/sh\nexit 0\n")
        spam.chmod(0o755)
        work = probe / "slop-run" / "test" / "slopsh-relative-override"
        work.mkdir(parents=True)
        env = {name: value for name, value in os.environ.items()
               if not re.match(r"SLOPSH_(SPAM|UBSAN|LEFT_OUT|LEFT_OUT_REASON|TEST_RUN_LIMIT)$",
                               name)}
        env.update({"BUILD": str(probe), "SLOPSH_SPAM": os.path.relpath(spam, ROOT)})
        probe_code = """
import importlib.util
import pathlib
import sys

spec = importlib.util.spec_from_file_location("slopsh_tests", sys.argv[1])
suite = importlib.util.module_from_spec(spec)
spec.loader.exec_module(suite)
if not suite.SPAM.is_absolute():
    raise SystemExit(f"relative SPAM path: {suite.SPAM}")
link = pathlib.Path(sys.argv[2])
link.symlink_to(suite.SPAM)
if not link.is_file():
    raise SystemExit(f"missing SPAM target: {link.resolve()}")
"""
        result = subprocess.run(
            [sys.executable, "-B", "-c", probe_code, str(TEST_SLOPSH),
             str(work / "spam")],
            cwd=ROOT, env=env, capture_output=True, text=True, check=False)
        check("test_slopsh.py resolves a relative SLOPSH_SPAM before linking",
              result.returncode == 0, result.stderr.strip())
    finally:
        # The probe holds only this test's placeholders; never leave it behind.
        if probe.exists():
            shutil.rmtree(probe)
    if failures:
        print(f"slopsh-spam-path-test: FAIL ({failures} of {checks} checks)")
        return 1
    print(f"slopsh-spam-path-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
