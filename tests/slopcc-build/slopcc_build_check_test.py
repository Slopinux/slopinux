#!/usr/bin/env python3
"""Negative test of the slopcc build check (make slopcc-build-check-test; Stage 8 #14i,
D-145, docs/slopcc/README.md §15).

Each case of tests/slopcc-build/buildcheck/cases.mk is a small build made and checked by
scripts/slopcc-build.py, the way `make slopcc-libc` makes sloplibc, with the test's own
copies of slopcc's tools. The good cases must pass. Every other case is an attempt to get code from a
tool other than slopcc, slopas, sloparc and slopld into the build, or into its directory,
unnoticed (the EVnn cases are the attempts of the review of PR #212); the check must fail
each of them. For most cases the test also checks that the attempt really ran (its file
is there), so that a case cannot pass only because its command broke.

The fixtures are kept as NAME.c.in and s.S.in, never NAME.c: `make analyze` and
`slopcc-diff` take every *.c in the tree as a project source. The driver checks that the
build's sources lie in its own source tree (the directory above its scripts/), so each
case runs in a tree of its own below build/: byte-identical copies of
scripts/slopcc-build.py and scripts/slopcc-record.sh, the case makefiles, and the
fixtures under their .c and .S names, with the case's build directory in the tree's
build/. The driver run is that copy, so a change to scripts/slopcc-build.py is tested.

Environment: BUILD (where bin/slopcc and the other tools are), CC (the host compiler
that makes the foreign object and assembly of a.c the cases put into the build, and
links the foreign program), AR (binutils' ar, for the foreign archive).
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CC = os.environ.get("CC", "gcc")
AR = os.environ.get("AR", "ar")
WORK = os.path.join(BUILD, "test", "slopcc", "buildcheck")
FOREIGN = os.path.join(WORK, "foreign")
TOOLS = os.path.join(WORK, "tools")
TREE = os.path.join(WORK, "tree")
BC = "tests/slopcc-build/buildcheck"
# tree path -> repository path; the makefiles as they are, the sources without .in.
TREE_FILES = {"scripts/slopcc-build.py": "scripts/slopcc-build.py",
              "scripts/slopcc-record.sh": "scripts/slopcc-record.sh",
              BC + "/cases.mk": BC + "/cases.mk",
              BC + "/common.mk": BC + "/common.mk",
              BC + "/a.c": BC + "/a.c.in",
              BC + "/b.c": BC + "/b.c.in",
              BC + "/c.c": BC + "/c.c.in",
              BC + "/s.S": BC + "/s.S.in",
              BC + "/w.c": BC + "/w.c.in",
              BC + "/wd.c": BC + "/wd.c.in",
              BC + "/sys.S": BC + "/sys.S.in",
              BC + "/r.c": BC + "/r.c.in",
              "tests/slopcc-build/bcout/out.h": BC + "/out.h.in"}
SOURCES = ["%s/a.c" % BC, "%s/b.c" % BC, "%s/s.S" % BC]
# The "wrap" cases' program; "wrap" runs it and it must exit with WRAP_STATUS.
WRAP_SOURCES = ["%s/w.c" % BC, "%s/wd.c" % BC, "%s/sys.S" % BC]
WRAP_STATUS = 42

# (case, what the check must say, the messages it must print, the file showing that the
# attempt ran (relative to the build's directory) or (file, the foreign file it must
# equal) or None, whether the attempt may not run (a tool missing on this host), what
# the case does). The messages make sure each case is caught by the check meant for it.
FORMS = "none of the allowed forms"
UNRECORDED = "was not written by a recorded"
DIFFERS = "differs from what the recorded commands make"
WRAP_NAME = "is not a C identifier"
OPTION = "is not -I DIR (in the source tree)"
UB = "obj/ubsan/a.s"
OUTSIDE = "outside the source directories"
CASES = [
    ("good", "pass", [], None, False, "the good build"),
    ("good-paths", "pass", [], None, False,
     "objects under obj/as/ld/, options -DMODE=as -DLD=ld"),
    ("ev01", "fail", [FORMS], None, False, "gcc by name after mkdir (not on the PATH)"),
    ("ev02", "fail", [FORMS], "evil-02.s", False, "/usr/bin/gcc as the first word"),
    ("ev03", "fail", [FORMS], "evil/03.s", False, "/usr/bin/gcc after mkdir &&"),
    ("ev04", "fail", [FORMS], "evil/04.s", False, "/usr/bin/g?c (a glob) after mkdir &&"),
    ("ev05", "fail", [FORMS], "evil/05.s", False, "find -exec sh -c '/usr/bin/gcc ...'"),
    ("ev06", "fail", [FORMS], "evil/06.s", False, "python3 -c running /usr/bin/gcc"),
    ("ev07", "fail", [FORMS], "evil/07.s", False, "sh -c \"/usr/bin/gcc ...\""),
    ("ev08", "fail", [FORMS], "evil/08.s", False, "env PATH=/usr/bin sh -c 'gcc ...'"),
    ("ev09b", "fail", [FORMS], "evil/09b.s", False, "a symbolic link to /usr/bin/g?c, run"),
    ("ev09c", "fail", [FORMS], "evil/09c.o", False, "a copy of GNU as fed by a link to gcc"),
    ("ev10", "fail", [FORMS], "evil/10.s", False, "sed 'e /usr/bin/gcc ...'"),
    ("ev11", "fail", [FORMS], "evil/11.s", False, "find /usr/bin -name 'g?c' -exec {} ..."),
    ("ev12", "fail", [FORMS], "evil/12r.o", False, "/usr/bin/as, ar and ld after mkdir &&"),
    ("ev13", "fail", [FORMS], "evil/13.s", False, "parse-time $(shell ... /usr/bin/g?c ...)"),
    ("ev14", "fail", [FORMS], ("obj/a.o", "a.o"), False,
     "GCC's object put in place of slopas's before sloparc"),
    ("ev14-hidden", "fail", [DIFFERS], ("obj/a.o", "a.o"), False,
     "EV14, its record entry deleted"),
    ("ev15", "fail", [UNRECORDED], "evil/15.s", False,
     "/usr/bin/gcc, then the entry deleted from the record"),
    ("ev16", "fail", [UNRECORDED], "evil-16.txt", False, "make's $(file >...) in a recipe"),
    ("ev17", "fail", [FORMS], ("obj/a.s", "a.s"), False,
     "GCC's assembly put in place of slopcc's before slopas"),
    ("ev17-hidden", "fail", [DIFFERS], ("obj/a.s", "a.s"), False,
     "EV17, its record entry deleted"),
    ("ev18", "fail", [FORMS], "evil/18b.o", True, "llvm-mc and objcopy by absolute path"),
    ("ev19", "fail", [FORMS], None, False, "rustc as the first word"),
    ("link-outside", "fail", [FORMS], None, False, "an object from outside linked in"),
    ("unrecorded-object", "fail", [UNRECORDED], "obj/extra.o", False,
     "an object no recorded command wrote"),
    ("toolbin-extra", "fail", ["toolbin holds", "the build's PATH finds gcc"],
     "toolbin/gcc", False, "a compiler added to the PATH as gcc"),
    ("uncompiled-source", "fail", ["was not compiled"], None, False,
     "a source of the build not compiled"),
    ("stale", "fail-later", ["no longer those the check passed"], None, False,
     "the program changed after the check passed, then used"),
    ("tool-replaced", "fail", ["the build changed tool:slopcc"], None, False,
     "the build overwrites slopcc"),
    ("record-added", "fail", ["the replay makes"], None, False,
     "a slopcc command added to the record"),
    ("include-outside", "fail", ["is not -I DIR (in the source tree)"], None, False,
     "slopcc -I/usr/include"),
    # 14l (D-151): the optimisation option of the stage-2 build, one -O0 or -O1 directly
    # after -S (and after the sanitizer options).
    ("good-opt", "pass", [], None, False, "slopcc -S -O1"),
    ("good-opt0", "pass", [], None, False, "slopcc -S -O0"),
    ("opt-other", "fail", ["option -O2 is not -I DIR"], None, False, "slopcc -S -O2"),
    ("opt-repeated", "fail", ["option -O1 is not -I DIR"], None, False, "slopcc -S -O1 -O1"),
    ("opt-misplaced", "fail", ["option -O1 is not -I DIR"], None, False,
     "slopcc -S -I... -D... -O1"),
    ("written-twice", "fail", ["is written twice"], None, False,
     "a well-formed slopas command writing a.o again"),
    ("toolbin-relinked", "fail", ["is no longer the link"], None, False,
     "toolbin/mkdir pointed at another program"),
    ("expansion-in-option", "fail", ["which is shell syntax"], "evil-x.s", False,
     "slopcc -DX=$(/usr/bin/gcc${IFS}...)"),
    ("input-not-made", "fail", ["is not the output of an earlier slopcc"], None, False,
     "slopas on assembly no recorded slopcc wrote"),
    # 14j (D-149): the paths the components' build adds, each with its record entry
    # deleted where the attempt is a command of its own.
    ("gcc-object-linked", "fail", ["is not the output of an earlier slopas"],
     ("obj/gcc/c.o", "c.o"), False, "a GCC-built object copied in and linked"),
    ("link-gcc-library", "fail", [FORMS], None, False,
     "a program linked against a GCC-built library outside the build"),
    ("gcc-library-copied", "fail", [DIFFERS], ("lib/libbc.a", "libgcc.a"), False,
     "a GCC-built library copied over sloparc's"),
    ("gcc-program-copied", "fail", [UNRECORDED], ("bin/extra-test", "prog"), False,
     "a GCC-linked test program copied into bin/"),
    # In the five with "bin/wrapped" slopld itself takes the spelling and links the
    # program; in the others it refuses it, and the record alone shows the attempt.
    ("wrap", "pass", [], "bin/wrapped", False,
     "slopld --wrap=bc_get in the form; the program runs"),
    ("wrap-empty", "fail", [WRAP_NAME], None, False, "slopld --wrap= (no name)"),
    ("wrap-not-identifier", "fail", [WRAP_NAME], None, False, "slopld --wrap=bc-get"),
    ("wrap-comma", "fail", [WRAP_NAME], None, False,
     "slopld --wrap=bc_get,--wrap=bc_sys1"),
    ("wrap-separate", "fail", [FORMS], "bin/wrapped", False, "slopld --wrap bc_get (two words)"),
    ("wrap-single-dash", "fail", [FORMS], None, False, "slopld -wrap=bc_get"),
    ("wrap-wl", "fail", [FORMS], None, False, "slopld -Wl,--wrap=bc_get"),
    ("wrap-before-map", "fail", [FORMS], "bin/wrapped", False, "slopld --wrap=bc_get before -Map="),
    ("wrap-after-output", "fail", [FORMS], "bin/wrapped", False, "slopld --wrap=bc_get after -o FILE"),
    ("wrap-last", "fail", [FORMS], "bin/wrapped", False, "slopld --wrap=bc_get after the inputs"),
    ("wrap-then-other", "fail", [FORMS], "bin/wrapped", False,
     "slopld --wrap=bc_get followed by -static"),
    ("wrap-then-word", "fail", [FORMS], None, False,
     "slopld --wrap=bc_get followed by a bare word"),
    # 14k (D-150): the -S form's sanitizer options, exactly UBSAN_FLAGS directly after -S.
    # "obj/ubsan/a.s" where slopcc itself takes the spelling and compiles a.c.
    ("ubsan", "pass", [], "obj/ubsan/a.o", False,
     "slopcc -S -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all"),
    ("ubsan-sanitize-only", "fail", [OPTION], None, False,
     "slopcc -S -fsanitize=undefined,float-cast-overflow alone"),
    ("ubsan-trap-only", "fail", [OPTION], UB, False, "slopcc -S -fsanitize-trap=all alone"),
    ("ubsan-swapped", "fail", [OPTION], UB, False, "the two options in the other order"),
    ("ubsan-after-options", "fail", [OPTION], UB, False, "the two options after -I and -D"),
    ("ubsan-split", "fail", [OPTION], UB, False, "-I and -D between the two options"),
    ("ubsan-twice", "fail", [OPTION], UB, False, "the two options twice"),
    ("ubsan-subset", "fail", [OPTION], UB, False, "-fsanitize=undefined -fsanitize-trap=all"),
    ("ubsan-other", "fail", [OPTION], None, False, "-fsanitize=address -fsanitize-trap=all"),
    ("ubsan-one-word", "fail", [OPTION], None, False, "the two options as one word"),
    ("ubsan-more", "fail", [OPTION], None, False,
     "the two options and -fno-sanitize-recover=all"),
    ("ubsan-preprocess", "fail", [OPTION], "obj/ubsan/s.s", False,
     "slopcc -E -P with the two options"),
    ("ubsan-plain-path", "fail", ["with UBSAN_FLAGS writes"], "obj/plain/a.s", False,
     "slopcc -S with the two options writing outside obj/ubsan/"),
    ("ubsan-path-plain", "fail", ["without UBSAN_FLAGS writes"], UB, False,
     "slopcc -S without the two options writing below obj/ubsan/"),
    ("ignored-write", "pass", [], "../../.claude/worktrees/agent/build/x", False,
     "a write below a directory the build does not read"),
    ("source-changed", "fail", ["the build changed tests/slopcc-build/buildcheck/c.c"], None,
     False, "a source of the build changed during the build"),
    ("read-outside", "fail", [OUTSIDE], None, False,
     "a compile reads a header outside the source directories"),
    ("read-outside-changed", "fail", [OUTSIDE], None, False,
     "that header changed by the build before the compile"),
    ("ubsan-read-outside", "fail", [OUTSIDE], "obj/ubsan/r.o", False,
     "the UBSan form below obj/ubsan/ reading that header"),
    ("ubsan-opt", "pass", [], "obj/ubsan/a.o", False,
     "slopcc -S with the two options, then -O1"),
    ("opt-before-ubsan", "fail", [OPTION], UB, False, "slopcc -S -O1 before the two options"),
    ("opt-preprocess", "fail", [OPTION], "obj/ubsan/s.s", False, "slopcc -E -P -O1"),
    ("opt-ubsan-plain-path", "fail", ["with UBSAN_FLAGS writes"], "obj/plain/a.s", False,
     "slopcc -S with the two options and -O1 writing outside obj/ubsan/"),
    ("opt-path-plain", "fail", ["without UBSAN_FLAGS writes"], UB, False,
     "slopcc -S -O1 without the two options writing below obj/ubsan/"),
]


def make_tree():
    """A fresh source tree for one case (the module docstring says why)."""
    shutil.rmtree(TREE, ignore_errors=True)
    for dst, src in sorted(TREE_FILES.items()):
        os.makedirs(os.path.dirname(os.path.join(TREE, dst)), exist_ok=True)
        shutil.copy2(os.path.join(ROOT, src), os.path.join(TREE, dst))
    os.makedirs(os.path.join(TREE, "build"))


def run(argv, env=None):
    p = subprocess.run(argv, cwd=TREE, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def make_foreign():
    """GCC's object and assembly of a.c, an object of c.c, an archive of GCC's a.o made by
    binutils' ar and a program linked from it by GNU ld: code the cases put into the
    build. Made here, outside the build, as the GCC build would make them."""
    shutil.rmtree(FOREIGN, ignore_errors=True)
    os.makedirs(FOREIGN)
    flags = ["-std=c17", "-O2", "-ffreestanding", "-fno-builtin", "-nostdinc", "-fno-pie",
             "-fno-asynchronous-unwind-tables", "-I" + BC, "-DBC_VALUE=3"]
    for argv in ([CC] + flags + ["-c", "-o", os.path.join(FOREIGN, "a.o"), BC + "/a.c"],
                 [CC] + flags + ["-S", "-o", os.path.join(FOREIGN, "a.s"), BC + "/a.c"],
                 [CC] + flags + ["-c", "-o", os.path.join(FOREIGN, "c.o"), BC + "/c.c"],
                 [AR, "rcs", os.path.join(FOREIGN, "libgcc.a"), os.path.join(FOREIGN, "a.o")],
                 [CC, "-static", "-no-pie", "-nostdlib", "-nostartfiles", "-Wl,-e,bc_next",
                  "-o", os.path.join(FOREIGN, "prog"), os.path.join(FOREIGN, "a.o")]):
        status, out = run(argv)
        if status != 0:
            print("slopcc-build-check-test: FAIL: %s: %s" % (" ".join(argv), out))
            sys.exit(1)


def build_and_check(case, d, sources):
    """The case built in d and checked by scripts/slopcc-build.py; (passed, output)."""
    shutil.rmtree(TOOLS, ignore_errors=True)
    os.makedirs(TOOLS)
    argv = [sys.executable, os.path.join(TREE, "scripts", "slopcc-build.py"), "build", d,
            BC + "/cases.mk", "buildcheck", "--name", "slopcc-build-check-test",
            "--sources", " ".join(sources), "--source-dirs", BC + " scripts",
            "--outputs", os.path.join(d, "bin", "prog") + " " +
            os.path.join(d, "lib", "libbc.a")]
    for tool in ("slopcc", "slopas", "sloparc", "slopld"):
        shutil.copy2(os.path.join(TOOLS_DIR, tool), os.path.join(TOOLS, tool))
        argv += ["--tool", "%s=%s" % (tool, os.path.join(TOOLS, tool))]
    status, out = run(argv + ["CASE=" + case, "D=" + d, "FOREIGN=" + FOREIGN,
                              "TOOLS=" + TOOLS])
    return status == 0, out


def check_later(d):
    """What a target using the build checks before it uses the build's files; (passed,
    output)."""
    status, out = run([sys.executable, os.path.join(TREE, "scripts", "slopcc-build.py"),
                       "verify", d, "--name", "slopcc-build-check-test"])
    return status == 0, out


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
    make_tree()
    make_foreign()
    wrong = []
    for case, expect, messages, evidence, may_not_run, what in CASES:
        if only and case != only:
            continue
        make_tree()
        d = os.path.join(TREE, "build", case)
        sources = SOURCES + (["%s/c.c" % BC] if case == "uncompiled-source" else []) + \
            (WRAP_SOURCES if case.startswith("wrap") else []) + \
            (["%s/r.c" % BC] if "read-outside" in case else [])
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
        else:
            missing = [m for m in messages if m not in out]
            if missing:
                problem = "does not say \"%s\"" % "\", \"".join(missing)
        if case == "wrap" and passed:
            status = subprocess.run([os.path.join(d, "bin", "wrapped")]).returncode
            verdict += ", program exits with %d" % status
            if status != WRAP_STATUS:
                problem = "the wrapped program must exit with %d" % WRAP_STATUS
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
