#!/usr/bin/env python3
"""Check that `make run-tests` runs the QEMU suites of the slopcc build after those of
the default build (Stage 8 #14j, D-149).

Parallel run-tests uses a .WAIT barrier. A suite of the slopcc build (a target whose
name has the part -slopcc) placed before a suite of the default (GCC) build would hide
that suite's result whenever the slopcc build fails, which is how CI lost the GCC QEMU
results on PR #217's first run. Check the two prerequisite groups explicitly.

Each component's rules.mk adds its suites to one of the two groups (D-235), so the
prerequisites are read from make's database.

Usage: run-tests-order-test.py MAKE
"""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def suites(make):
    text = subprocess.run(
        [make, "--no-print-directory", "-pq", "-f", "Makefile", ".run-tests-order-probe"],
        cwd=ROOT, env=dict(os.environ, LC_ALL="C"), capture_output=True, text=True,
        check=False).stdout
    rules = re.findall(r"^run-tests:(.*)$", text, re.M)
    if len(rules) != 1 or rules[0].split().count(".WAIT") != 1:
        sys.exit("run-tests-order-test: expected one run-tests rule with a .WAIT barrier")
    default, compiler = (group.split() for group in rules[0].split(".WAIT"))
    if not default or not compiler or any(map(slop, default)) or not all(map(slop, compiler)):
        sys.exit("run-tests-order-test: expected default suites, then .WAIT, then slopcc suites")
    return default + compiler


def slop(name):
    return re.search(r"-slopcc(-|$)", name) is not None


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: run-tests-order-test.py MAKE")
    order = suites(sys.argv[1])
    if len(order) < 30:
        print("run-tests-order-test: FAIL: only %d suites in run-tests" % len(order))
        return 1
    print("run-tests-order-test: PASS (%d suites; the %d of the slopcc build after the "
          "default build's)" % (len(order), sum(slop(s) for s in order)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
