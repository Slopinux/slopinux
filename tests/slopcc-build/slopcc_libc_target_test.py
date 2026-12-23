#!/usr/bin/env python3
"""Regression test for issue #389: the public `make slopcc-libc` target must run
scripts/slopcc-build.py verify even when its stamps are current.

The test sets up a small stand-in slopcc build tree below
BUILD/test/slopcc/libc-target with a valid .built manifest and the Makefile's stamp,
audit and tool files. It reads the stamp names from the Makefile and then runs the real
public target with the tools and the audits of them held old by make's -o, so no build
recipe runs: only slopcc-libc's own recipe can notice the test's changes. Removing the
archive and changing a program output with the stamps left current must both fail; after
restoring them, a successful invocation must leave a tree that still verifies.

Before the fix for issue #389 slopcc-libc had no recipe: make printed "Nothing to be
done" and exited 0 for the broken trees.
"""

import hashlib
import os
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
PYTHON = os.environ.get("PYTHON", sys.executable)
WORK = os.path.join(BUILD, "test", "slopcc", "libc-target")
SLOP = os.path.join(WORK, "slop")
ARCHIVE = os.path.join(SLOP, "lib", "libsloplibc.a")
PROGRAM = os.path.join(SLOP, "bin", "libc-test")
MESSAGE = "are no longer those the check passed"
# A make invoked from a make recipe must not share its parent's jobserver.
ENV = {k: v for k, v in os.environ.items()
       if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}

failures = []


def fail(msg):
    failures.append(msg)
    print("slopcc-libc-target-test: FAIL: " + msg)


def run(argv, cwd):
    p = subprocess.run(argv, cwd=cwd, env=ENV, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def make_variables():
    """The Makefile's stamp, slopcc-audit stamp and tool paths for WORK."""
    query = os.path.join(WORK, "query.mk")
    write(query, b".PHONY: print-paths\n"
                  b"print-paths:\n"
                  b"\t@printf 'stamp %s\\n' \"$(SLOPB_STAMP)\"\n"
                  b"\t@printf 'audit %s\\n' $(SLOPB_AUDITS) $(SLOPB_TOOLS_RECORD)\n"
                  b"\t@printf 'audit %s\\n' $(BUILD)/.audit-slopcc "
                  b"$(BUILD)/.audit-slopas $(BUILD)/.audit-slopld "
                  b"$(BUILD)/.audit-sloparc\n"
                  b"\t@printf 'tool %s\\n' \"$(SLOPB_TOOLS)/slopcc\" "
                  b"\"$(SLOPB_TOOLS)/slopas\" \"$(SLOPB_TOOLS)/sloparc\" "
                  b"\"$(SLOPB_TOOLS)/slopld\"\n")
    status, out = run(["make", "--no-print-directory", "-f", "Makefile",
                       "-f", query, "BUILD=" + WORK, "SLOPB_OPT=",
                       "SLOPB_TOOLS=" + os.path.join(WORK, "bin"), "print-paths"],
                      ROOT)
    if status != 0:
        fail("could not read the Makefile's paths:\n" + out[-2000:])
        return None
    stamp, audits, tools = None, [], []
    for line in out.splitlines():
        kind, _, path = line.partition(" ")
        if kind == "stamp":
            stamp = path
        elif kind == "audit":
            audits.append(path)
        elif kind == "tool":
            tools.append(path)
    if not stamp or not audits or len(tools) != 4:
        fail("unexpected output reading the Makefile's paths:\n" + out[-2000:])
        return None
    return stamp, audits, tools


def prepare():
    """A complete stand-in build with all stamps newer than what they depend on."""
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    paths = make_variables()
    if paths is None:
        return None
    stamp, audits, tools = paths
    if stamp != os.path.join(SLOP, ".built"):
        fail("SLOPB_STAMP is %s, expected %s" % (stamp, os.path.join(SLOP, ".built")))
        return None
    protected = tools + [p for p in audits if "/.audit-slopb" not in p]
    for p in protected:
        write(p, b"")
    outputs = {
        "lib/libsloplibc.a": b"!<arch>\nstand-in sloplibc archive\n",
        "bin/libc-test": b"\x7fELF stand-in libc-test program\n",
    }
    manifest = []
    for rel, data in sorted(outputs.items()):
        write(os.path.join(SLOP, rel), data)
        manifest.append("%s  %s\n" % (hashlib.sha256(data).hexdigest(), rel))
    write(stamp, "".join(manifest).encode())
    for p in audits:
        if p not in protected:
            write(p, b"")
    return protected


def make_target(protected):
    """Run the public target with tools and their audit stamps current (not remade)."""
    argv = ["make", "--no-print-directory", "-f", "Makefile", "BUILD=" + WORK,
            "SLOPB_OPT=", "SLOPB_TOOLS=" + os.path.join(WORK, "bin"),
            "PYTHON=" + PYTHON]
    for p in protected:
        argv += ["-o", p]
    argv.append("slopcc-libc")
    return run(argv, ROOT)


def verify():
    return run([*shlex.split(PYTHON), os.path.join(ROOT, "scripts", "slopcc-build.py"), "verify",
                SLOP, "--name", "slopcc-libc"], ROOT)


def main():
    protected = prepare()
    if protected is None:
        print("slopcc-libc-target-test: FAIL (setup failed)")
        return 1
    checks = 0

    # A missing archive with the stamps left current must fail.
    checks += 1
    keep = os.path.join(WORK, "libsloplibc.a.keep")
    os.replace(ARCHIVE, keep)
    try:
        status, out = make_target(protected)
        if status == 0:
            fail("missing archive: `make slopcc-libc` exited 0 with "
                 "libsloplibc.a moved aside: " + out.strip())
        elif MESSAGE not in out:
            fail("missing archive: `make slopcc-libc` failed without \"%s\":\n%s" %
                 (MESSAGE, out[-2000:]))
    finally:
        os.replace(keep, ARCHIVE)

    # A changed output with the stamps left current must fail.
    checks += 1
    with open(PROGRAM, "rb") as f:
        old = f.read()
    changed = old[:-1] + bytes([old[-1] ^ 0x01])
    write(PROGRAM, changed)
    try:
        status, out = make_target(protected)
        if status == 0:
            fail("changed output: `make slopcc-libc` exited 0 with libc-test changed: "
                 + out.strip())
        elif MESSAGE not in out:
            fail("changed output: `make slopcc-libc` failed without \"%s\":\n%s" %
                 (MESSAGE, out[-2000:]))
    finally:
        write(PROGRAM, old)

    # After restoring both, the target succeeds and leaves a complete verified build.
    checks += 1
    status, out = make_target(protected)
    if status != 0:
        fail("complete build: `make slopcc-libc` failed after restoring the files:\n" +
             out[-2000:])
    status, out = verify()
    if status != 0:
        fail("complete build: the verifier rejects the tree after a successful "
             "`make slopcc-libc`:\n" + out[-2000:])
    for path, want in ((ARCHIVE, b"!<arch>\nstand-in sloplibc archive\n"),
                       (PROGRAM, old)):
        try:
            with open(path, "rb") as f:
                got = f.read()
        except OSError as e:
            fail("complete build: %s is missing: %s" % (path, e))
            continue
        if got != want:
            fail("complete build: %s changed during `make slopcc-libc`" % path)

    if failures:
        print("slopcc-libc-target-test: FAIL (%d problem(s))" % len(failures))
        return 1
    print("slopcc-libc-target-test: PASS (%d checks; missing archive, changed output and "
          "verified complete build)" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
