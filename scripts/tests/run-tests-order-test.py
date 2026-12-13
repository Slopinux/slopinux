#!/usr/bin/env python3
"""Check that `make run-tests` runs the QEMU suites of the slopcc build after those of
the default build (Stage 8 #14j, D-147).

run-tests stops at the first failing suite. A suite of the slopcc build (a target whose
name has the part -slopcc) placed before a suite of the default (GCC) build would hide
that suite's result whenever the slopcc build fails, which is how CI lost the GCC QEMU
results on PR #217's first run. This test reads run-tests' recipe from the Makefile and
fails if such a suite comes before any other suite.

KNOWN_EARLY names the slopcc suites that 14i put before the GCC suites; they are
reported, not failed, until their owner decides (D-147).

Usage: run-tests-order-test.py
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KNOWN_EARLY = {"run-test-libc-slopcc", "run-test-libc-slopcc-debug"}


def suites():
    lines = (ROOT / "Makefile").read_text().splitlines()
    try:
        start = lines.index("run-tests:")
    except ValueError:
        sys.exit("run-tests-order-test: no run-tests rule in the Makefile")
    out = []
    for line in lines[start + 1:]:
        if not line.startswith("\t"):
            break
        m = re.match(r"^\t@\$\(MAKE\) --no-print-directory (\S+)$", line)
        if not m:
            sys.exit("run-tests-order-test: unexpected recipe line: %r" % line)
        out.append(m.group(1))
    return out


def slop(name):
    return re.search(r"-slopcc(-|$)", name) is not None


def main():
    order = suites()
    if len(order) < 30:
        print("run-tests-order-test: FAIL: only %d suites in run-tests" % len(order))
        return 1
    last_default = max(i for i, s in enumerate(order) if not slop(s))
    early = [s for s in order[:last_default] if slop(s)]
    wrong = [s for s in early if s not in KNOWN_EARLY]
    known = [s for s in early if s in KNOWN_EARLY]
    if known:
        print("run-tests-order-test: known, awaiting a decision: %s run before suites of "
              "the default build" % ", ".join(known))
    if wrong:
        print("run-tests-order-test: FAIL: %s run before suites of the default build "
              "(the last is %s)" % (", ".join(wrong), order[last_default]))
        return 1
    print("run-tests-order-test: PASS (%d suites; the %d of the slopcc build after the "
          "default build's, but %d known)" %
          (len(order), sum(slop(s) for s in order), len(known)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
