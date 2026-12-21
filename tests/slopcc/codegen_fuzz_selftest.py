#!/usr/bin/env python3
"""Self-test of the oracle in codegen_fuzz.py (D-143 choice 12, README §13).

When GCC -O2 and slopcc give different output for a unit, the fuzzer builds the unit
again with GCC -O0 and the undefined-behaviour sanitizer. Only the programs in its table
of known GCC -O2 disagreements may pass that way; any other disagreement must fail the
unit, so a new one (slopcc's, the generator's or GCC's) stops the suite.

This replaces the fuzzer's run() by scripted results, so no compiler is run: it checks
the decision alone, for a listed program, an unlisted one, a listed program number under
another seed, a listed program the check build does not agree on, and agreement. The
fuzzer's own table is empty, so the test puts one program into it. It also forces the
time-out paths (issue #383): a timed-out generated program must return the three values
its caller unpacks and make main() print a FAIL line naming the programs and the seed.

Usage: codegen_fuzz_selftest.py
"""

import contextlib
import io
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import codegen_fuzz as F  # noqa: E402


def scripted(slopcc, gcc, check, timed_out=()):
    """A run() whose programs print the given lines; every -o file is created. A
    program whose name ends with one of timed_out's suffixes times out instead."""
    def run(argv, cwd=None, timeout=None):
        if "-o" in argv:
            with open(argv[argv.index("-o") + 1], "wb"):
                pass
        exe = argv[0]
        for suffix, out in (("-slopcc", slopcc), ("-gcc", gcc), ("-check", check),
                            ("-O0", ""), ("-O1", "")):
            if exe.endswith(suffix):
                if suffix in timed_out:
                    return F.childrun.TIMED_OUT, b"", b"timed out (limit 60 s)"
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
        checks = len(cases)

        def report(name, failure):
            nonlocal failures, checks
            checks += 1
            if failure:
                failures += 1
                print("slopcc-codegen-fuzz-selftest: FAIL: %s: %s" % (name, failure))

        def timeout_unit(name, builder, args, run, expected):
            F.run = run
            try:
                err, n, notes = builder(*args)
            except Exception as e:
                report(name, "%s: %s" % (type(e).__name__, e))
                return
            if err is None:
                report(name, "the unit passed instead of failing")
            elif expected not in err:
                report(name, "the error does not contain %r: %r" % (expected, err))
            elif n <= 0 or notes:
                report(name, "lines %r, notes %r" % (n, notes))
            else:
                report(name, None)

        timeout_unit("build_unit time-out", F.build_unit, (3, 5, 1),
                     scripted("p5=1\n", "p5=1\n", "p5=1\n", timed_out=("-slopcc",)),
                     "u5-slopcc: timed out")
        timeout_unit("check build time-out", F.build_unit, (3, 5, 1),
                     scripted("p5=1\n", "p5=2\n", "p5=1\n", timed_out=("-check",)),
                     "u5-check: timed out")
        timeout_unit("-O1 time-out", F.build_unit_opt_diff, (3, 5, 1),
                     scripted("p5=1\n", "p5=1\n", "p5=1\n", timed_out=("-O1",)),
                     "u5-O1: timed out")
        timeout_unit("both -O0 and -O1 time out", F.build_unit_opt_diff, (3, 5, 1),
                     scripted("p5=1\n", "p5=1\n", "p5=1\n", timed_out=("-O0", "-O1")),
                     "u5-O0: timed out")

        saved = (F.SLOPCC, F.SLOPCC_UBSAN, F.OPT_DIFF, sys.argv, os.environ.get("FUZZ_JOBS"))
        F.OPT_DIFF = False
        F.SLOPCC = F.SLOPCC_UBSAN = sys.executable
        sys.argv = ["codegen_fuzz.py", "1", "14"]
        os.environ["FUZZ_JOBS"] = "1"
        F.run = scripted("p5=1\n", "p5=1\n", "p5=1\n", timed_out=("-slopcc",))
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                rc = F.main()
            text = out.getvalue()
            failure = None
        except Exception as e:
            rc = None
            text = out.getvalue()
            failure = "%s: %s" % (type(e).__name__, e)
        finally:
            F.SLOPCC, F.SLOPCC_UBSAN, F.OPT_DIFF, sys.argv, jobs = saved
            if jobs is None:
                os.environ.pop("FUZZ_JOBS", None)
            else:
                os.environ["FUZZ_JOBS"] = jobs
        if failure is None:
            if rc != 1:
                failure = "main() returned %r" % rc
            elif "FAIL: programs 0-0 (seed 14," not in text or \
                    "u0-slopcc: timed out" not in text:
                failure = "no FAIL line naming programs and seed: %s" % \
                          text.strip().replace("\n", " | ")
        elif text.strip():
            failure += " | " + text.strip().replace("\n", " | ")
        report("time-out FAIL line", failure)
    if failures:
        print("slopcc-codegen-fuzz-selftest: FAIL (%d of %d cases)" % (failures, checks))
        return 1
    print("slopcc-codegen-fuzz-selftest: PASS (%d cases)" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
