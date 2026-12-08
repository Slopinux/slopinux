#!/usr/bin/env python3
"""GCC cross-check of the parser fuzz (make slopcc-parse-fuzz; docs/slopcc/README.md §6).

slopcc-parse-fuzz writes every fourth well-formed standard C program it generated, and
that slopcc accepted, to DIR. The build compiler must accept each of them too with
`-std=c17 -pedantic-errors -fsyntax-only`, so that a program slopcc wrongly accepts is
found. Not with `-w`: GCC 16 then drops the diagnostics -pedantic-errors makes errors
too (warnings are printed but do not fail the check). At least MIN_PROGRAMS must be there.

    fuzz_gcc_check.py DIR
"""

import os
import subprocess
import sys

CC = os.environ.get("CC", "gcc")
MIN_PROGRAMS = 500
TIMEOUT = 300


def main():
    if len(sys.argv) != 2:
        print("usage: fuzz_gcc_check.py DIR")
        return 2
    d = sys.argv[1]
    names = sorted(n for n in os.listdir(d) if n.endswith(".c"))
    failures = 0
    for n in names:
        path = os.path.join(d, n)
        p = subprocess.run([CC, "-std=c17", "-pedantic-errors", "-fsyntax-only", path],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
        if p.returncode != 0:
            failures += 1
            print("slopcc-parse-fuzz: FAIL: slopcc accepted %s, %s rejects it:\n%s" %
                  (path, CC, p.stderr.decode("utf-8", "replace")[:2000]))
    if len(names) < MIN_PROGRAMS:
        print("slopcc-parse-fuzz: FAIL: only %d programs for the GCC check, expected at "
              "least %d" % (len(names), MIN_PROGRAMS))
        failures += 1
    if failures:
        print("slopcc-parse-fuzz: FAIL (GCC check: %d problems)" % failures)
        return 1
    print("slopcc-parse-fuzz: PASS (GCC check: %s accepts all %d saved standard C programs "
          "slopcc accepted)" % (CC, len(names)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
