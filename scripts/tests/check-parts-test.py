#!/usr/bin/env python3
"""Check that CI leaves no suite of `make check` and no boot medium out (D-236, D-244, D-287).

`make check` runs it twice, in this repository and in the tree with the sources, and it checks what
the tree has. From make's database: no target of CI has a suite twice. In this repository, `make
check` and `make run-tests` run what is in the other tree after everything else, only
run-test-sdk-kernel comes after that. There, `make check` ends
with the one suite that needs a quiet machine, and `make check-components` has such suites after a
.WAIT and nothing else beside them. From
.github/workflows/ci.yml: `make check` has a job as the ordinary user and one as root, and `make
check-components` one as root. `make run-tests-media` runs every suite that boots a medium through UEFI
and has a job as the ordinary user, which requires KVM. The Makefiles may not use a variable before it is defined:
a target added to a list that way is nothing, and is silently never made (#495). No variable may
be set in two of them, because the later file changes the rules of the other one without a word. A
recipe names $(MAKE) only to call it: make also runs such a line under `make -n`, so a test that only
gets make's name takes $(MAKE_COMMAND) (#537). The test then breaks each rule itself and must notice it.

Usage: check-parts-test.py MAKE
"""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCES = (ROOT / "SOURCES").exists()  # the tree that `make source-tree` writes
CHECK, COMPONENTS, TESTS, MEDIA = "check", "check-components", "run-tests", "run-tests-media"
JOBS = ((CHECK, "slop"), (CHECK, "root"), (COMPONENTS, "root"), (TESTS, "slop"), (MEDIA, "slop"))
# The targets of this tree, and how many suites each has at least.
SUITES = {CHECK: 30, COMPONENTS: 60, TESTS: 12} if SOURCES else {CHECK: 30, TESTS: 9}
IN_SOURCES = "source-goals"  # what runs the same target there
AFTER_IT = "run-test-sdk-kernel"  # it starts a make there itself, so it must be alone
ENDS = {CHECK: [".WAIT", IN_SOURCES], TESTS: [".WAIT", IN_SOURCES, ".WAIT", AFTER_IT]}
LAST = "repository-test-slopsh"
QUIET = {"slopsh-test", "slopsh-test-ubsan", "spam-http-run", "spam-https-run"}
MEDIA_SUITES = {"run-test-stage10", "run-test-live", "run-test-locked-media", "run-test-medium"}
# Variables that only the user sets.
OPTIONAL = ("ALLOW_UNPINNED_SLOPBOOT",)
# How the step that runs a target makes KVM a must for the QEMU suites: the accelerator, for
# which targets it applies, and how it reaches make.
ACCEL = (
    "REQUESTED_ACCEL: ${{ github.event_name == 'workflow_dispatch' && inputs.qemu_accel || 'kvm' }}\n",
    'if [[ "${{ matrix.target }}" = run-tests* ]]; then\n',
    'kvm|tcg) accel=("QEMU_ACCEL=$REQUESTED_ACCEL") ;;\n',
    '"${as_user[@]}" env "${accel[@]}" make ',
)


def database(make, *options):
    """The rules make reads, and its warnings about variables that are not defined."""
    result = subprocess.run(
        [make, "--no-print-directory", "--warn-undefined-variables", *options, "-pq", "-f",
         "Makefile", ".check-parts-probe"],
        cwd=ROOT, env=dict(os.environ, LC_ALL="C"), capture_output=True, text=True,
        check=False)
    text = result.stdout
    # Numbers are arguments that a macro is called without.
    undefined = [line for line in result.stderr.splitlines()
                 if re.search(r"undefined variable '(?!\d+')", line)
                 and not any(f"'{name}'" in line for name in OPTIONAL)]
    rules = {}
    for name, prereqs in re.findall(r"^([^\s#:=]+):(?![:=])([^=\n]*)$", text, re.M):
        rules.setdefault(name, []).extend(prereqs.split("|")[0].split())
    return rules, undefined


def read_together(make):
    """{name: text} of the files that one make here reads."""
    listed = subprocess.run([make, "--no-print-directory", "-s", "-f", "Makefile",
                             "--eval=.check-parts-files:;@echo $(MAKEFILE_LIST)", ".check-parts-files"],
                            cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
    return {name: (ROOT / name).read_text() for name in listed}


def set_twice(files):
    """The variables that two files set. `?=` only fills a gap, and `+=` adds."""
    places = {}
    for name, text in files.items():
        for variable in re.findall(r"^(?:export |override )?([\w.-]+)[ \t]*:{0,3}=", text, re.M):
            places.setdefault(variable, set()).add(name)
    return [f"{variable} is set in {' and in '.join(sorted(where))}"
            for variable, where in sorted(places.items()) if len(where) > 1]


def last(prereqs):
    """The part from the first .WAIT on."""
    return prereqs[prereqs.index(".WAIT"):] if ".WAIT" in prereqs else []


def check(rules, workflow):
    problems = []
    for target, least in SUITES.items():
        suites = [p for p in rules.get(target, []) if p != ".WAIT"]
        if len(suites) < least:
            problems.append(f"only {len(suites)} suites in {target}")
        for p in sorted({p for p in suites if suites.count(p) > 1}):
            problems.append(f"{p} is in {target} more than once")
        if not SOURCES and rules.get(target, [])[-len(ENDS[target]):] != ENDS[target]:
            problems.append(f"{target} does not end with {' '.join(ENDS[target])}")
    if SOURCES:
        if rules.get(CHECK, [])[-2:] != [".WAIT", LAST]:
            problems.append(f"{CHECK} does not run {LAST} after the others")
        quiet = set(last(rules.get(COMPONENTS, []))) - {".WAIT"}
        for p in sorted(QUIET - quiet):
            problems.append(f"{COMPONENTS} does not run {p} after .WAIT")
        for p in sorted(quiet - QUIET):
            problems.append(f"{COMPONENTS} runs {p} beside suites that need a quiet machine")
        return problems
    if not MEDIA_SUITES <= set(rules.get(MEDIA, [])):
        problems.append(f"{MEDIA} does not run {' and '.join(sorted(MEDIA_SUITES))}")
    for part in ACCEL:
        if part not in workflow:
            problems.append(f"ci.yml does not force the accelerator of {MEDIA}: no {part.strip()}")
    for target, user in JOBS:
        if not re.search(rf"^ *- target: {target}\n *user: {user}$", workflow, re.M):
            problems.append(f"ci.yml has no job for {target} as {user}")
    return problems


def names_make(path, text):
    """The recipe lines of a makefile that name $(MAKE) without calling it."""
    problems = []
    for line in re.sub(r"\\\n", " ", text).splitlines():
        if line.startswith("\t") and re.search(r"\$[({]MAKE[)}]", line) and \
                not re.match(r"\t[@+-]*\s*\$[({]MAKE[)}] ", line):
            problems.append(f"{path}: `make -n` runs this line, use $(MAKE_COMMAND): {line.strip()}")
    return problems


def self_test(rules, workflow):
    broken = {}
    for target in SUITES:
        broken |= {f"a suite twice in {target}": {target: rules[target][:1] + rules[target]},
                   f"no suites in {target}": {target: rules[target][-3:]}}
    if SOURCES:
        suites = rules[COMPONENTS]
        broken |= {
            "a suite that needs a quiet machine left out":
                {COMPONENTS: [p for p in suites if p != "slopsh-test"]},
            "a missing .WAIT": {COMPONENTS: [p for p in suites if p != ".WAIT"]},
            "a suite beside those that need a quiet machine": {COMPONENTS: suites + ["another-test"]},
            f"{LAST} beside others": {CHECK: [p for p in rules[CHECK] if p != ".WAIT"]}}
    else:
        broken |= {f"{target} without {IN_SOURCES}":
                       {target: [p for p in rules[target] if p != IN_SOURCES]} for target in SUITES}
        broken |= {f"{target} with {IN_SOURCES} beside others":
                       {target: [p for p in rules[target] if p != ".WAIT"]} for target in SUITES}
        broken |= {f"no {AFTER_IT}": {TESTS: rules[TESTS][:-2]}}
        broken |= {f"no {suite}": {MEDIA: sorted(MEDIA_SUITES - {suite})} for suite in MEDIA_SUITES}
    missed = [name for name, change in broken.items() if not check({**rules, **change}, workflow)]
    for target, user in () if SOURCES else JOBS:
        text = re.sub(rf"- target: {target}\n( *user: {user}\n)", r"- target: x\n\1", workflow)
        if not check(rules, text):
            missed.append(f"no job for {target} as {user}")
    for old, new in () if SOURCES else (('accel=("QEMU_ACCEL=$REQUESTED_ACCEL")', "accel=()"),
                     ("inputs.qemu_accel || 'kvm'", "inputs.qemu_accel || 'tcg'"),
                     ('"${{ matrix.target }}" = run-tests* ]]; then\n              case',
                      '"${{ matrix.target }}" = run-tests ]]; then\n              case'),
                     ('env "${accel[@]}" make', "make")):
        if old not in workflow or not check(rules, workflow.replace(old, new)):
            missed.append(f"{new} instead of {old} in ci.yml")
    for recipe, bad in (('\t@test.py "$(MAKE)"\n', True), ('\t@MAKE="${MAKE}" \\\n\t    test.sh\n', True),
                        ('\t+@$(MAKE) -C x\n', False), ('\t@test.py "$(MAKE_COMMAND)"\n', False)):
        if bool(names_make("rules.mk", recipe)) != bad:
            missed.append(f"{'a' if bad else 'no'} problem in {recipe!r}")
    return [f"not noticed: {m}" for m in missed]


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: check-parts-test.py MAKE")
    rules, undefined = database(sys.argv[1])
    workflow = (ROOT / ".github" / "workflows" / "ci.yml").read_text()
    makefiles = [ROOT / "Makefile", *sorted(ROOT.glob("*/*.mk")),
                 ROOT / "scripts/component-repository/Makefile"]
    named = [problem for path in makefiles
             for problem in names_make(path.relative_to(ROOT), path.read_text())]
    problems = undefined + named + set_twice(read_together(sys.argv[1])) + check(rules, workflow) or \
        self_test(rules, workflow)
    if set_twice({"a/vars.mk": "X := 1\nY = 1\n", "b/vars.mk": "Y ?= 2\nX += 2\n",
                  "c/rules.mk": "export X = 3\n"}) != ["X is set in a/vars.mk and in c/rules.mk"]:
        problems.append("not noticed: a variable that two files set")
    if not database(sys.argv[1], "--eval=PROBE := $(NOT_YET_DEFINED)")[1]:
        problems.append("not noticed: a variable used before it is defined")
    for p in problems:
        print("check-parts-test: FAIL: " + p)
    if problems:
        return 1
    print("check-parts-test: PASS (" + ", ".join(
        f"{sum(p != '.WAIT' for p in rules[target])} suites in {target}" for target in SUITES) + ")")
    return 0


if __name__ == "__main__":
    sys.exit(main())
