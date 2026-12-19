#!/usr/bin/env python3
"""Self-test of the oracle in codegen_fuzz.py (D-143 choice 12, README §13).

When GCC -O2 and slopcc give different output for a unit, the fuzzer builds the unit
again with GCC -O0 and the undefined-behaviour sanitizer. Only the programs in its table
of known GCC -O2 disagreements may pass that way; any other disagreement must fail the
unit, so a new one (slopcc's, the generator's or GCC's) stops the suite.

This replaces the fuzzer's run() by scripted results, so no compiler is run: it checks
the decision alone, for a listed program, an unlisted one, a listed program number under
another seed, a listed program the check build does not agree on, and agreement. The
fuzzer's own table is empty, so the test puts one program into it.

Usage: codegen_fuzz_selftest.py
"""

import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import codegen_fuzz as F  # noqa: E402


def scripted(slopcc, gcc, check):
    """A run() whose three programs print the given lines; every -o file is created."""
    def run(argv, cwd=None, timeout=None):
        if "-o" in argv:
            with open(argv[argv.index("-o") + 1], "wb"):
                pass
        exe = argv[0]
        for suffix, out in (("-slopcc", slopcc), ("-gcc", gcc), ("-check", check)):
            if exe.endswith(suffix):
                return 0, out.encode(), b""
        return 0, b"", b""
    return run


def main():
    failures = 0
    with tempfile.TemporaryDirectory() as scratch:
        F.SCRATCH = scratch
        F.KNOWN_GCC_O2 = {(14, 629): "listed by the self-test"}
        cases = [
            # seed, program, slopcc output, GCC -O2 output, check output, passes
            ("unlisted program", 3, 5, "p5=1\n", "p5=2\n", "p5=1\n", False),
            ("listed program", 14, 629, "p629=1\n", "p629=2\n", "p629=1\n", True),
            ("listed number, other seed", 7, 629, "p629=1\n", "p629=2\n", "p629=1\n", False),
            ("check build differs", 14, 629, "p629=1\n", "p629=2\n", "p629=3\n", False),
            ("all agree", 3, 5, "p5=1\n", "p5=1\n", "p5=1\n", True),
        ]
        for name, seed, prog, slopcc, gcc, check, passes in cases:
            F.run = scripted(slopcc, gcc, check)
            err = F.build_unit(seed, prog, 1)[0]
            if (err is None) != passes:
                failures += 1
                print("slopcc-codegen-fuzz-selftest: FAIL: %s (seed %d, program %d): %s" %
                      (name, seed, prog, "passed" if err is None else
                       "failed: " + err.strip().replace("\n", " | ")))
    if failures:
        print("slopcc-codegen-fuzz-selftest: FAIL (%d of %d cases)" % (failures, len(cases)))
        return 1
    print("slopcc-codegen-fuzz-selftest: PASS (%d cases)" % len(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
