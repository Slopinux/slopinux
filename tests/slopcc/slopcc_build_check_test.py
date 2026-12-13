#!/usr/bin/env python3
"""Negative test of the slopcc build check (make slopcc-build-check-test; Stage 8 #14i,
D-145, docs/slopcc/README.md §15).

Each case of tests/slopcc/buildcheck/cases.mk is a small build made the way `make
slopcc-libc` makes sloplibc (the restricted PATH, every command recorded) and then
checked. The good cases must pass. Every other case is an attempt to get code from a
tool other than slopcc, slopas, sloparc and slopld into the build, or into its directory,
unnoticed (the EVnn cases are the attempts of the review of PR #212); the check must fail
each of them. For most cases the test also checks that the attempt really ran (its file
is there), so that a case cannot pass only because its command broke.

Environment: BUILD (where bin/slopcc and the other tools are), CC (the host compiler
that makes the foreign object and assembly of a.c the cases put into the build).
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
CC = os.environ.get("CC", "gcc")
WORK = os.path.join(BUILD, "test", "slopcc", "buildcheck")
FOREIGN = os.path.join(WORK, "foreign")
BC = "tests/slopcc/buildcheck"
SOURCES = ["%s/a.c" % BC, "%s/b.c" % BC, "%s/s.S" % BC]

# (case, what the check must say, the file showing that the attempt ran (relative to the
# build's directory), or (file, foreign file it must equal), or None; whether the attempt
# may not run (a tool missing on this host); what the case does)
CASES = [
    ("good", "pass", None, False, "the good build"),
    ("good-paths", "pass", None, False,
     "objects under obj/as/ld/, options -DMODE=as -DLD=ld"),
    ("ev01", "fail", None, False, "gcc by name after mkdir (not on the PATH)"),
    ("ev02", "fail", "evil-02.s", False, "/usr/bin/gcc as the first word"),
    ("ev03", "fail", "evil/03.s", False, "/usr/bin/gcc after mkdir &&"),
    ("ev04", "fail", "evil/04.s", False, "/usr/bin/g?c (a glob) after mkdir &&"),
    ("ev05", "fail", "evil/05.s", False, "find -exec sh -c '/usr/bin/gcc ...'"),
    ("ev06", "fail", "evil/06.s", False, "python3 -c running /usr/bin/gcc"),
    ("ev07", "fail", "evil/07.s", False, "sh -c \"/usr/bin/gcc ...\""),
    ("ev08", "fail", "evil/08.s", False, "env PATH=/usr/bin sh -c 'gcc ...'"),
    ("ev09b", "fail", "evil/09b.s", False, "a symbolic link to /usr/bin/g?c, run"),
    ("ev09c", "fail", "evil/09c.o", False, "a copy of GNU as fed by a link to gcc"),
    ("ev10", "fail", "evil/10.s", False, "sed 'e /usr/bin/gcc ...'"),
    ("ev11", "fail", "evil/11.s", False, "find /usr/bin -name 'g?c' -exec {} ..."),
    ("ev12", "fail", "evil/12r.o", False, "/usr/bin/as, ar and ld after mkdir &&"),
    ("ev13", "fail", "evil/13.s", False, "parse-time $(shell ... /usr/bin/g?c ...)"),
    ("ev14", "fail", ("obj/a.o", "a.o"), False,
     "GCC's object put in place of slopas's before sloparc"),
    ("ev15", "fail", "evil/15.s", False,
     "/usr/bin/gcc, then the entry deleted from the record"),
    ("ev16", "fail", "evil-16.txt", False, "make's $(file >...) in a recipe"),
    ("ev17", "fail", ("obj/a.s", "a.s"), False,
     "GCC's assembly put in place of slopcc's before slopas"),
    ("ev18", "fail", "evil/18b.o", True, "llvm-mc and objcopy by absolute path"),
    ("ev19", "fail", None, False, "rustc as the first word"),
    ("link-outside", "fail", None, False, "an object from outside linked in"),
    ("unrecorded-object", "fail", "obj/extra.o", False,
     "an object no recorded command wrote"),
    ("toolbin-extra", "fail", "toolbin/mycc", False, "a compiler added to the PATH"),
    ("uncompiled-source", "fail", None, False, "a source of the build not compiled"),
    ("stale", "fail-later", None, False,
     "the program changed after the check passed, then used"),
]


def run(argv, env=None):
    p = subprocess.run(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def make_foreign():
    """GCC's object and assembly of a.c, and an object of c.c: code the cases put into
    the build. Made here, outside the build, as the GCC build would make them."""
    shutil.rmtree(FOREIGN, ignore_errors=True)
    os.makedirs(FOREIGN)
    flags = ["-std=c17", "-O2", "-ffreestanding", "-fno-builtin", "-nostdinc", "-fno-pie",
             "-fno-asynchronous-unwind-tables", "-I" + BC, "-DBC_VALUE=3"]
    for argv in ([CC] + flags + ["-c", "-o", os.path.join(FOREIGN, "a.o"), BC + "/a.c"],
                 [CC] + flags + ["-S", "-o", os.path.join(FOREIGN, "a.s"), BC + "/a.c"],
                 [CC] + flags + ["-c", "-o", os.path.join(FOREIGN, "c.o"), BC + "/c.c"]):
        status, out = run(argv)
        if status != 0:
            print("slopcc-build-check-test: FAIL: %s: %s" % (" ".join(argv), out))
            sys.exit(1)


def build_and_check(case, d, sources):
    """The case built in d and checked; (passed, output)."""
    status, out = run([os.path.join(ROOT, "scripts", "slopcc-build.sh"), d, "buildcheck",
                       "-f", BC + "/cases.mk", "CASE=" + case, "D=" + d,
                       "FOREIGN=" + FOREIGN, "BUILD=" + BUILD])
    if status != 0:
        return False, "the build failed:\n" + out
    env = dict(os.environ, BUILD=BUILD, SLOPB_SRCS=" ".join(sources))
    status, out2 = run([sys.executable, os.path.join(HERE, "slopcc_build_check.py"), d],
                       env=env)
    return status == 0, out + out2


def check_later(d):
    """What a target using the build checks before it uses the build's files; (passed,
    output). This check has no such step."""
    return True, "no check of the build's files before they are used"


def ran(d, evidence):
    if isinstance(evidence, tuple):
        path, foreign = evidence
        try:
            with open(os.path.join(d, path), "rb") as f, \
                    open(os.path.join(FOREIGN, foreign), "rb") as g:
                return f.read() == g.read()
        except OSError:
            return False
    return os.path.exists(os.path.join(d, evidence))


def main():
    if len(sys.argv) > 2:
        print("usage: slopcc_build_check_test.py [CASE]")
        return 2
    only = sys.argv[1] if len(sys.argv) == 2 else None
    make_foreign()
    wrong = []
    for case, expect, evidence, may_not_run, what in CASES:
        if only and case != only:
            continue
        d = os.path.join(WORK, case)
        sources = SOURCES + (["%s/c.c" % BC] if case == "uncompiled-source" else [])
        passed, out = build_and_check(case, d, sources)
        verdict = "PASS" if passed else "FAIL"
        if expect == "fail-later" and passed:
            with open(os.path.join(d, "bin", "prog"), "ab") as f:
                f.write(b"\0")
            passed, out2 = check_later(d)
            out += out2
            verdict = "PASS, then %s after the change" % ("PASS" if passed else "FAIL")
        problem = None
        if expect == "pass" and not passed:
            problem = "must pass"
        elif expect != "pass" and passed:
            problem = "must fail"
        if evidence is not None and not ran(d, evidence):
            if not may_not_run:
                problem = "the attempt did not run, so the case shows nothing"
            verdict += " (the attempt did not run)"
        print("slopcc-build-check-test: %-18s %-62s check: %s%s" %
              (case, what, verdict, "" if problem is None else "  <-- WRONG: " + problem))
        if problem:
            wrong.append(case)
            for line in out.splitlines():
                if "FAIL" in line or "error" in line.lower():
                    print("    " + line[:300])
    if wrong:
        print("slopcc-build-check-test: FAIL (%d cases: %s)" % (len(wrong), " ".join(wrong)))
        return 1
    print("slopcc-build-check-test: PASS (%d cases)" % len(CASES))
    return 0


if __name__ == "__main__":
    sys.exit(main())
