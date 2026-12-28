#!/usr/bin/env python3
"""Check that CI leaves no suite of `make check` and no boot medium out (D-236, D-244).

From make's database: the suites that need a quiet machine are in `make check` after a .WAIT,
without a split test, which builds, beside them, and none is there twice. From
.github/workflows/ci.yml: `make check` has a job as the ordinary user and one as root. `make
run-tests-media` runs every suite that boots a medium through UEFI and has a job as the
ordinary user, which requires KVM. The Makefiles may not use a variable before it is defined:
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
CHECK, MEDIA = "check", "run-tests-media"
JOBS = ((CHECK, "slop"), (CHECK, "root"), (MEDIA, "slop"))
QUIET = {"slopsh-test", "slopsh-test-ubsan", "split-test-slopsh", "spam-http-run", "spam-https-run"}
MEDIA_SUITES = {"run-test-stage10", "run-test-live", "run-test-locked-media"}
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


def read_together():
    """{name: text} of the files that one make here reads. scripts/sdk.mk and scripts/component.mk
    are for the components' own repositories."""
    names = ["Makefile", "scripts/toolchain.mk", *(str(path.relative_to(ROOT)) for path in
             sorted((*ROOT.glob("*/vars.mk"), *ROOT.glob("*/rules.mk"), *ROOT.glob("*/library.mk"))))]
    return {name: (ROOT / name).read_text() for name in names}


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
    suites = rules.get(CHECK, [])
    problems = []
    if len(suites) < 100:
        problems.append(f"only {len(suites)} suites in {CHECK}")
    for p in sorted({p for p in suites if p != ".WAIT" and suites.count(p) > 1}):
        problems.append(f"{p} is in {CHECK} more than once")
    for p in sorted(QUIET - set(last(suites))):
        problems.append(f"{CHECK} does not run {p} after .WAIT")
    for group in " ".join(last(suites)).split(".WAIT"):
        if "split-test-" in group and len(group.split()) > 1:
            problems.append(f"in {CHECK} these run at the same time: {group.strip()}")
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
    suites = rules[CHECK]
    broken = {
        "a suite twice": {CHECK: suites[:1] + suites},
        "no suites": {CHECK: last(suites)},
        "a suite that needs a quiet machine left out":
            {CHECK: [p for p in suites if p != "slopsh-test"]},
        "a missing .WAIT": {CHECK: [p for p in suites if p != ".WAIT"]},
        "a split test beside the suites that need a quiet machine":
            {CHECK: re.sub(r"\.WAIT (split-test-)", r"\1", " ".join(suites)).split()},
        "no Live boot": {MEDIA: ["run-test-stage10", "run-test-locked-media"]},
        "no installer boot": {MEDIA: ["run-test-live", "run-test-locked-media"]},
        "no media from locks": {MEDIA: ["run-test-stage10", "run-test-live"]},
    }
    missed = [name for name, change in broken.items() if not check({**rules, **change}, workflow)]
    for target, user in JOBS:
        text = re.sub(rf"- target: {target}\n( *user: {user}\n)", r"- target: x\n\1", workflow)
        if not check(rules, text):
            missed.append(f"no job for {target} as {user}")
    for old, new in (('accel=("QEMU_ACCEL=$REQUESTED_ACCEL")', "accel=()"),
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
    problems = undefined + named + set_twice(read_together()) + check(rules, workflow) or \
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
    print("check-parts-test: PASS (%d suites in %s)"
          % (sum(p != ".WAIT" for p in rules[CHECK]), CHECK))
    return 0


if __name__ == "__main__":
    sys.exit(main())
