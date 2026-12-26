#!/usr/bin/env python3
"""Check that CI leaves no suite of `make check` and no boot medium out (D-236, D-244).

CI runs `make check-rest` and `make check-slopcc-opt` instead of `make check`. From make's
database: together the two have exactly the prerequisites of check, none twice; neither
half starts a suite of the other through a prerequisite; and the suites that need a quiet
machine keep their place after .WAIT, without a split test, which builds, beside them. From
.github/workflows/ci.yml: each half has a job as the ordinary user and one as root. `make
run-tests-media` runs every suite that boots a medium through UEFI and has a job as the
ordinary user, which requires KVM. The Makefiles may not use a variable before it is defined:
a target added to a list that way is nothing, and is silently never made (#495). The test then
breaks each rule itself and must notice it.

Usage: check-parts-test.py MAKE
"""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REST, OPT, MEDIA = "check-rest", "check-slopcc-opt", "run-tests-media"
JOBS = ((REST, "slop"), (REST, "root"), (OPT, "slop"), (OPT, "root"), (MEDIA, "slop"))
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


def closure(name, rules):
    seen, todo = set(), [name]
    while todo:
        for p in rules.get(todo.pop(), []):
            if p not in seen:
                seen.add(p)
                todo.append(p)
    return seen


def last(prereqs):
    """The part from the first .WAIT on."""
    return prereqs[prereqs.index(".WAIT"):] if ".WAIT" in prereqs else []


def check(rules, workflow):
    whole, rest, opt = (rules.get(n, []) for n in ("check", REST, OPT))
    problems = []
    if len(whole) < 100 or not opt:
        problems.append(f"only {len(whole)} suites in check and {len(opt)} in {OPT}")
    suites = {p for p in whole if p != ".WAIT"}
    parts = [p for p in rest + opt if p != ".WAIT"]
    for p in sorted(suites - set(parts)):
        problems.append(f"{p} is in check but in neither half")
    for p in sorted(set(parts) - suites):
        problems.append(f"{p} is in a half but not in check")
    for p in sorted({p for p in parts if parts.count(p) > 1}):
        problems.append(f"{p} is in the halves more than once")
    for half, other in ((REST, opt), (OPT, rest)):
        # `all` only builds; both jobs build it first.
        for p in sorted(closure(half, rules) & set(other) - {".WAIT", "all"}):
            problems.append(f"{half} also starts {p}, a suite of the other half")
    if not last(whole) or last(whole) != last(rest):
        problems.append(f"{REST} does not end with the suites check runs after .WAIT")
    for group in " ".join(last(rest)).split(".WAIT"):
        if "split-test-" in group and len(group.split()) > 1:
            problems.append(f"in {REST} these run at the same time: {group.strip()}")
    if not MEDIA_SUITES <= set(rules.get(MEDIA, [])):
        problems.append(f"{MEDIA} does not run {' and '.join(sorted(MEDIA_SUITES))}")
    for part in ACCEL:
        if part not in workflow:
            problems.append(f"ci.yml does not force the accelerator of {MEDIA}: no {part.strip()}")
    for target, user in JOBS:
        if not re.search(rf"^ *- target: {target}\n *user: {user}$", workflow, re.M):
            problems.append(f"ci.yml has no job for {target} as {user}")
    return problems


def self_test(rules, workflow):
    rest, opt = rules[REST], rules[OPT]
    broken = {
        "a suite left out": {REST: rest[1:]},
        "a suite in both halves": {REST: opt[:1] + rest},
        "a suite check does not have": {OPT: opt + ["new-test"]},
        "a suite started by the other half": {rest[0]: rules.get(rest[0], []) + opt[:1]},
        "a missing .WAIT": {REST: [p for p in rest if p != ".WAIT"]},
        "a split test beside the suites that need a quiet machine":
            {name: re.sub(r"\.WAIT (split-test-)", r"\1", " ".join(rules[name])).split()
             for name in ("check", REST)},
        "a new suite in check only": {"check": ["new-test"] + rules["check"]},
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
    return [f"not noticed: {m}" for m in missed]


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: check-parts-test.py MAKE")
    rules, undefined = database(sys.argv[1])
    workflow = (ROOT / ".github" / "workflows" / "ci.yml").read_text()
    problems = undefined + check(rules, workflow) or self_test(rules, workflow)
    if not database(sys.argv[1], "--eval=PROBE := $(NOT_YET_DEFINED)")[1]:
        problems.append("not noticed: a variable used before it is defined")
    for p in problems:
        print("check-parts-test: FAIL: " + p)
    if problems:
        return 1
    print("check-parts-test: PASS (%d suites in %s, %d in %s)"
          % (sum(p != ".WAIT" for p in rules[REST]), REST, len(rules[OPT]), OPT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
