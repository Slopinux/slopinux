#!/usr/bin/env python3
"""The time limits of the slopcc suites that depend on which build of the tools runs
(D-152 choice 13, docs/slopcc/README.md §19 "Time limits on stage 2").

SLOPCC_LIMITS names the build: unset for the GCC-built tools (build/bin), whose limits
are the ones the suites have always had, or stage2 for the tools slopcc built, which
make slopcc-stage2-suites and slopcc-stage2-opt-suites set. Stage 2's follow D-081's
rule: 4 times the slowest time measured on the slowest supported host, the test VM of
D-070, rounded up to 30 s, at least 60 s. The limits that keep to that rule on stage 2
as they are stay in their suites. make slopcc-limits-test pins both columns.

Usage (the recipes' `timeout`): limits.py NAME   prints the limit in seconds
"""

import os
import sys

BUILDS = ("", "stage2")
LIMITS = {
    # name:                  (GCC's build, stage 2) in seconds
    "slopas-test":           (120, 1410),   # one slopas command
    "slopcc-ubsan-libc":     (900, 5190),   # one run of scripts/tests/libc-test.sh
    # one program of that script; None: the script's own limit for each build (D-191)
    "slopcc-ubsan-libc run": (None, 1710),
    "slopcc-codegen-test":   (300, 930),    # one command
    "slopcc-codegen-fuzz":   (300, 1530),   # one command on a unit of 100 programs
    "slopcc-run-test":       (120, 150),    # one command
    "slopcc-abi-matrix":     (600, 1560),   # one command
    "slopcc-opt-test":       (120, 150),    # one command
    "slopld-test rescan":    (60, 90),      # the link of the bounded-rescan case
    "slopld-diff run":       (120, 150),    # one linked program's run
    "slopcc-fuzz":           (600, 660),    # the whole fuzzer
    "slopas-fuzz":           (1200, 2550),  # the whole comparison with GNU as
}


def limit(name):
    build = os.environ.get("SLOPCC_LIMITS", "")
    if build not in BUILDS:
        sys.exit("SLOPCC_LIMITS must be unset or stage2, not %r" % build)
    return LIMITS[name][BUILDS.index(build)]


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in LIMITS:
        sys.exit(__doc__.strip().splitlines()[-1])
    print(limit(sys.argv[1]))
