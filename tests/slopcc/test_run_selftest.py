#!/usr/bin/env python3
"""Self-test of how test_run.py, abi_matrix.py and libc_math.py run programs
(docs/slopcc/README.md §10 "Tests").

A program that crashes must leave no core file, and one that hangs must be reported as
timed out, not as a crash or an exit status. Both are checked on small Python programs,
with the core-size limit of this process raised as far as it may be, so that a runner
without its own limit does leave a core file (if the kernel's core_pattern is a name;
the limit the program sees is checked in any case).

Usage: test_run_selftest.py
"""

import os
import resource
import signal
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import abi_matrix  # noqa: E402
import libc_math  # noqa: E402
import test_run as T  # noqa: E402

PROBLEMS = []


def expect(ok, what, detail):
    if not ok:
        PROBLEMS.append(what)
        print("slopcc-run-selftest: FAIL: %s: %s" % (what, detail))


def reported(code, timeout):
    """What test_run.py reports of a program that prints nothing and exits with 0 when
    it behaves: the failed checks with their details."""
    found = []
    saved = T.check
    T.check = lambda ok, what, detail="": ok or found.append(what + ": " + detail)
    try:
        T.run_built([sys.executable, "-c", code], b"", 0, "case", timeout=timeout)
    finally:
        T.check = saved
    return "\n".join(found)


def main():
    soft, hard = resource.getrlimit(resource.RLIMIT_CORE)
    resource.setrlimit(resource.RLIMIT_CORE, (hard, hard))
    abort = "import os; os.abort()"
    hang = "import time; time.sleep(60)"
    for m in (T, abi_matrix, libc_math):
        by = m.__name__ + ": "
        with tempfile.TemporaryDirectory() as d:
            rc, so, _ = m.run([sys.executable, "-c", "import resource as r;"
                               "print(r.getrlimit(r.RLIMIT_CORE))"], cwd=d)
            expect(so == b"(0, 0)\n", by + "a program runs with core-size limit 0", so)
            rc, _, _ = m.run([sys.executable, "-c", abort], cwd=d)
            expect(rc == -signal.SIGABRT, by + "a crash is reported by its signal", rc)
            expect(os.listdir(d) == [], by + "a crash leaves no core file", os.listdir(d))
            rc, _, se = m.run([sys.executable, "-c", hang], cwd=d, timeout=1)
            expect(rc < -signal.SIGRTMAX and b"timed out" in se,
                   by + "a program that hangs is no crash and no exit status", (rc, se))
    text = reported(hang, 1)
    expect("timed out after" in text and "status" not in text,
           "a program that hangs is reported as timed out", repr(text))
    text = reported(abort, 60)
    expect("-%d" % signal.SIGABRT in text and "timed out" not in text,
           "a program that crashes is reported by its signal", repr(text))
    expect(reported("", 60) == "", "a program that behaves has no failure", "")
    if PROBLEMS:
        print("slopcc-run-selftest: FAIL (%d problems)" % len(PROBLEMS))
        return 1
    print("slopcc-run-selftest: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
