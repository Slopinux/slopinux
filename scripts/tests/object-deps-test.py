#!/usr/bin/env python3
"""Check that make reads the dependency file of every C and assembly object.

The compiler writes X.d, the headers X.o was built from, beside each object
(-MMD), but make only uses it if the Makefile includes it. An object missing
from the -include lists is not rebuilt when a header changes: the Stage 6 test
programs once failed to link in an old build tree after errno changed in
sloplibc. This test asks make for its database and a dry run in an empty build
directory, so it finds new objects by itself and builds nothing.

Usage: object-deps-test.py MAKE
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NAME = "object-deps-test"
# Far below the real number: a parsing mistake must not pass as "nothing missing".
MINIMUM = 300


def run(make, probe, *args):
    # LC_ALL=C: the database is parsed. A database of a dry run exits 0.
    result = subprocess.run(
        [make, "--no-print-directory", "-n", f"BUILD={probe}", *args], cwd=ROOT,
        env=dict(os.environ, LC_ALL="C"), capture_output=True, text=True, check=False)
    if result.returncode != 0:
        sys.exit(f"{NAME}: FAIL: make -n exited {result.returncode}\n{result.stderr.strip()}")
    return result.stdout


def main():
    if len(sys.argv) != 2:
        sys.exit(f"usage: {NAME}.py MAKE")
    make = sys.argv[1]
    probe = ROOT / "build" / f"object-deps-probe-{os.getpid()}"
    if probe.exists():
        sys.exit(f"{NAME}: {probe} already exists")
    prefix = re.escape(str(probe))
    try:
        # Every file make knows is a "path:" entry, also an -include that is missing.
        database = run(make, probe, "-p", "all")
        objects = sorted(set(re.findall(rf"^({prefix}/[^\s:%]+\.o):", database, re.M)))
        included = set(re.findall(rf"^({prefix}/[^\s:%]+\.d):", database, re.M))
        if not objects:
            sys.exit(f"{NAME}: FAIL: no objects in the make database")
        commands = run(make, probe, *objects).replace("\\\n", " ").splitlines()
    finally:
        # A dry run should create nothing, but never leave the probe behind.
        if probe.exists():
            shutil.rmtree(probe)
    written = set()
    for command in commands:
        output = re.search(rf"\s-o ({prefix}/\S+)\.o(?=\s|$)", command)
        if output and " -MMD " in command:
            written.add(output.group(1) + ".d")
    if len(written) < MINIMUM:
        print(f"{NAME}: FAIL: found only {len(written)} compiled objects, "
              f"expected at least {MINIMUM}")
        return 1
    missing = sorted(written - included)
    for path in missing:
        print(f"{NAME}: FAIL: no -include in the Makefile reads {path[len(str(probe)) + 1:]}")
    if missing:
        print(f"{NAME}: FAIL ({len(missing)} of {len(written)} dependency files are not read)")
        return 1
    print(f"{NAME}: PASS ({len(written)} dependency files are read)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
