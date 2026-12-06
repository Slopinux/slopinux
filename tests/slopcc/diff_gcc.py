#!/usr/bin/env python3
"""Differential test of `slopcc -E` against the build compiler (make slopcc-diff).

Every C source of sloplibc, slopbox, slopsh and slopcc (and, beyond what Stage 8 #14
requires, of the other C components: slopinit, sloplog, slopcrypto, slopuser,
slopnet, slophello) is preprocessed twice with the include paths and -D options the
Makefile builds it with: by `$CC -E` (GCC, with the project's -std=c17 -ffreestanding
-fno-builtin -nostdinc -U_FORTIFY_SOURCE) and by `slopcc -E`. The two outputs must be
the same sequence of preprocessing tokens; white space and line markers are ignored
(tests/slopcc/pptokens.py). The first difference of each file is printed and the test
fails. Files that cannot match are listed in EXCEPTIONS with the reason; that list is
also in docs/SLOPCC.md ("Differential test") and is empty today.
"""

import glob
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import pptokens  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
CC = os.environ.get("CC", "gcc")
SLOPCC = os.path.join(BUILD, "bin", "slopcc")
TIMEOUT = 300

BASE_INCLUDES = ["-Isloplibc/include", "-Isloplibc/arch/x86_64", "-Islopinit", "-Isloplog"]
GCC_FLAGS = ["-std=c17", "-ffreestanding", "-fno-builtin", "-nostdinc", "-U_FORTIFY_SOURCE"]

# file -> reason; a listed file is compiled but its comparison is skipped.
EXCEPTIONS = {}


def jobs():
    """(label, source, extra options) for every preprocessing run, as in the Makefile."""
    out = []

    def add(pattern, extra=(), label_suffix=""):
        for src in sorted(glob.glob(os.path.join(ROOT, pattern))):
            rel = os.path.relpath(src, ROOT)
            out.append((rel + label_suffix, rel, list(extra)))

    # Required by Stage 8 #14 (D-095).
    add("sloplibc/src/*.c")
    add("sloplibc/src/stdlib.c", ["-DSLOP_MALLOC_DEBUG=1"], " (-DSLOP_MALLOC_DEBUG=1)")
    add("slopbox/*.c")
    add("slopsh/*.c")
    add("slopcc/*.c")
    # The rest of Slopinux's C components, with their Makefile options.
    add("slophello/*.c")
    add("slopinit/*.c")
    add("slopinit/logfwd.c", ["-DSLOPLOG_TEST=1"], " (-DSLOPLOG_TEST=1)")
    add("sloplog/*.c")
    add("sloplog/journal.c", ["-DSLOPLOG_TEST=1"], " (-DSLOPLOG_TEST=1)")
    add("slopcrypto/src/*.c", ["-Islopcrypto/include"])
    add("slopuser/*.c", ["-Islopuser", "-Islopcrypto/include"])
    add("slopuser/*.c", ["-DSLOPUSER_TEST=1", "-Islopuser", "-Islopcrypto/include"],
        " (-DSLOPUSER_TEST=1)")
    add("slopuser/*.c", ["-DSLOPPASSWD_TEST=1", "-Islopuser", "-Islopcrypto/include",
                         "-Isloplibc/src"], " (-DSLOPPASSWD_TEST=1)")
    add("slopnet/*.c", ["-Islopnet"])
    return out


def preprocess(cmd):
    p = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-diff: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    failures = 0
    compared = 0
    tokens = 0
    for label, src, extra in jobs():
        if src in EXCEPTIONS:
            print("slopcc-diff: SKIP %s: %s" % (label, EXCEPTIONS[src]))
            continue
        options = extra + BASE_INCLUDES
        grc, gout, gerr = preprocess([CC, "-E"] + GCC_FLAGS + options + [src])
        src_rc, sout, serr = preprocess([SLOPCC, "-E", "-U_FORTIFY_SOURCE"] + options + [src])
        if grc != 0:
            print("slopcc-diff: FAIL %s: %s -E failed (%d):\n%s" % (label, CC, grc, gerr))
            failures += 1
            continue
        if src_rc != 0:
            print("slopcc-diff: FAIL %s: slopcc -E failed (%d):\n%s" % (label, src_rc, serr))
            failures += 1
            continue
        g = pptokens.tokens(gout)
        s = pptokens.tokens(sout)
        i = pptokens.first_difference(s, g)
        compared += 1
        if i is not None:
            print("slopcc-diff: FAIL %s: %s" % (label, pptokens.describe(s, g, i, "slopcc", CC)))
            failures += 1
        else:
            tokens += len(g)
    if failures:
        print("slopcc-diff: FAIL (%d of %d preprocessing runs differ or fail)" %
              (failures, len(jobs())))
        return 1
    print("slopcc-diff: PASS (%d preprocessing runs, %d tokens, identical to %s -E; "
          "%d exceptions)" % (compared, tokens, CC, len(EXCEPTIONS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
