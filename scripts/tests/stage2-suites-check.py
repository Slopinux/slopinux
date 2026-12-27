#!/usr/bin/env python3
"""Check that `make slopcc-stage2-suites` and `make slopcc-stage2-opt-suites` (the two CI
jobs of Stage 8 #14m, D-152 choices 6, 7 and 12) together run every slopcc suite of `make
check` on stage 2's tools.

The jobs' list is written by hand and shared out between them, so a new suite of `make
check`, or one dropped from the list or from the sharing, would be missing without a
failure. From make's database (`make -pq`, which runs no recipe) this requires:
1. every compiler suite of `make check` (a name that begins with slopcc-, slopas-, slopld-,
   sloparc- or qemu-insn-, or a recipe that runs a script of tests/slopcc/ or
   tests/slopcc-build/) is in a job or in LEFT_OUT below, with its reason, and not in both;
   LEFT_OUT names no other suite;
2. the jobs run each suite of the list on stage 2's tools and with their time limits
   (SLOPCC_LIMITS, slopcc-limits-test), every suite of
   slopcc-opt-suites again with SLOPCC_OPT=-O1, and each suite of the list without tools,
   each of these runs in one job only; runs of one suite in one job, which share its
   scratch directory, have a .WAIT between them;
3. whatever a suite is built from is built before a job's first suite starts, so that
   two suites never build one file at once;
4. no suite of the jobs names the GCC build's slopcc, slopas, slopld, sloparc or cc, in its
   recipe or its script: they are found through SLOPCC_TOOLS alone. (That a suite fails
   without the tools is checked by the first job's stage2-no-tools-NAME targets.)
5. .github/workflows/ci.yml has a job for each of the two targets;
6. slopcc-libc-stage2 compares two builds of the same level, also with SLOPB_OPT=-O1 (from
   `make -n` with `echo` in place of the make its recipe starts).
Then it takes each run out of a copy of its job and requires the check to notice.

Usage: stage2-suites-check.py MAKE
"""

import ast
import functools
import importlib.util
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JOBS = ("slopcc-stage2-suites", "slopcc-stage2-opt-suites")
JOB = " and ".join(JOBS)
TOOLS = ("slopcc", "slopas", "slopld", "sloparc", "cc")
FORBIDDEN = tuple("bin/" + t for t in TOOLS)
NAME_RE = re.compile(r"^(slopcc|slopas|slopld|sloparc|qemu-insn)-")
SCRIPT_RE = re.compile(r"tests/slopcc(?:-build)?/\w+\.py")
IN_PROCESS = "an in-process fuzzer: GCC-compiled code of the tools, none of the programs"
SLOP_BUILD = ("runs on build/slop, which slopcc-libc-stage2 makes again with stage 2's "
              "tools and requires to be the same files")
# The compiler suites of make check that are not in the jobs, and why.
LEFT_OUT = {
    "slopcc-parse-fuzz": IN_PROCESS,
    "slopcc-sema-fuzz": IN_PROCESS,
    "slopcc-packages-test": "checks the prepared-tree verifier with synthetic inputs; "
                            "runs no tool",
    "slopld-fuzz": IN_PROCESS,
    "slopcc-libc": "builds build/slop: see slopcc-libc-stage2",
    "slopcc-libc-test": SLOP_BUILD,
    "slopcc-libc-compare": SLOP_BUILD,
    "slopcc-libc-repro": SLOP_BUILD,
    "slopcc-pin-test": "fetches and unpacks the pinned package; runs no tool",
    "slopcc-pinned-test": "makes the slopcc build with the package's tools, which are stage 2's",
    "recipe-compiler-test": "builds the recipes with the package's tools, which are stage 2's",
    "slopcc-opt-suites": "the suites again with -O1: the jobs' stage2-opt-NAME targets",
    "slopcc-opt-gain": "measures the two stage-2 builds; stage 1's tools only make the "
                       "reference output and size it compares them with",
    "slopcc-stage3": "a build: 14m's own",
    "slopcc-selfhost": "14m's own comparison of stage 2 with stage 3",
    "slopcc-selfhost-compare-test": "14m's own test of that comparison",
    "slopcc-libc-stage2": "runs stage 2's tools itself",
    "slopcc-stage2-suites-check": "this check",
    "slopcc-limits-test": "14m's own test of the suites' time limits; runs no tool",
}


def load_images_test():
    """scripts/tests/run-test-images-test.py, for its reader of make's database."""
    path = ROOT / "scripts" / "tests" / "run-test-images-test.py"
    spec = importlib.util.spec_from_file_location("run_test_images_test", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def recipe_text(name, recipes):
    return "\n".join(recipes.get(name, [])).replace("\\\n", " ")


def closure(name, prereqs):
    seen, stack = set(), [name]
    while stack:
        for p in prereqs.get(stack.pop(), []):
            if p not in seen:
                seen.add(p)
                stack.append(p)
    return seen


@functools.cache
def script_problems(path):
    """The GCC build's tools, or its whole bin directory, named in a suite's script or
    in a module of tests/slopcc/ it imports."""
    problems, seen, todo = [], set(), [path]
    while todo:
        path = todo.pop()
        if path in seen or not path.is_file():
            continue
        seen.add(path)
        tree = ast.parse(path.read_text())
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                todo += [path.parent / (a.name + ".py") for a in node.names]
            elif isinstance(node, ast.ImportFrom) and node.module:
                todo.append(path.parent / (node.module + ".py"))
        allowed = {id(sub) for node in ast.walk(tree) if isinstance(node, ast.Assign)
                   and [getattr(t, "id", None) for t in node.targets] == ["TOOLS_DIR"]
                   for sub in ast.walk(node)}
        for node in ast.walk(tree):
            if not (isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute)
                    and node.func.attr == "join") or id(node) in allowed:
                continue
            names = {a.id for a in node.args if isinstance(a, ast.Name)}
            parts = [a.value for a in node.args if isinstance(a, ast.Constant)]
            if "BUILD" in names and "/".join(map(str, parts)) in ("bin", *FORBIDDEN):
                problems.append("%s:%d names the GCC build's tools; use TOOLS_DIR" %
                                (path.relative_to(ROOT), node.lineno))
    return tuple(problems)


def check(prereqs, recipes, workflow):
    problems = []
    runs, opt_runs, no_tools = set(), set(), set()
    for job in JOBS:
        started = {}        # suite: what runs it since the job's last .WAIT
        for p in prereqs.get(job, []):
            if p == ".WAIT":
                started = {}
            for prefix, names in (("stage2-opt-", opt_runs), ("stage2-no-tools-", no_tools),
                                  ("stage2-", runs)):
                if not p.startswith(prefix):
                    continue
                name = p[len(prefix):]
                if name in names:
                    problems.append(f"{p} is in both of {JOB}, or twice in one")
                if name in started:
                    problems.append(f"{job} runs {p} beside {started[name]}: they share a "
                                    "scratch directory; put a .WAIT between them")
                names.add(name)
                started[name] = p
                break

    suites = {p for p in prereqs.get("check", []) if NAME_RE.match(p) or
              SCRIPT_RE.search(recipe_text(p, recipes))}
    for name in sorted(suites - runs - set(LEFT_OUT)):
        problems.append(f"{name} is in make check but neither in {JOB} nor in LEFT_OUT")
    for name in sorted(runs - suites):
        problems.append(f"{name} is in {JOB} but no compiler suite of make check")
    for name in sorted(runs & set(LEFT_OUT)):
        problems.append(f"{name} is in {JOB} and in LEFT_OUT")
    for name in sorted(set(LEFT_OUT) - suites):
        problems.append(f"{name} is in LEFT_OUT but no compiler suite of make check")
    opt_suites = set(prereqs.get("slopcc-opt-suites", []))
    if not opt_suites or opt_suites != opt_runs:
        problems.append(f"{JOB} runs {sorted(opt_runs)} with -O1, slopcc-opt-suites "
                        f"{sorted(opt_suites)}")
    if no_tools != runs:
        problems.append(f"{JOB} tries other suites without tools than it runs: "
                        f"{sorted(no_tools ^ runs)}")

    for kind, names, want in (
            ("stage2-", runs, ["SLOPCC_TOOLS=$(SLOPCC2)-O0/bin ", "SLOPCC_LIMITS=stage2 "]),
            ("stage2-opt-", opt_runs, ["SLOPCC_TOOLS=$(SLOPCC2)-O0/bin ", "SLOPCC_LIMITS=stage2 ",
                                    "SLOPCC_OPT=-O1 "]),
            ("stage2-no-tools-", no_tools, ["SLOPCC_TOOLS=$(BUILD)/no-such-tools "])):
        for name in sorted(names):
            text = recipe_text(kind + name, recipes)
            if any(w not in text for w in want + ["$(MAKE) --no-print-directory $*"]):
                problems.append(f"{kind}{name}: its recipe does not run the suite with {want}")
            missing = set(prereqs.get(name, [])) - closure(kind + name, prereqs)
            if missing:
                problems.append(f"{kind}{name}: {name} needs {sorted(missing)}, which "
                                "SLOPCC_STAGE2_NEEDS does not build first")

    for name in sorted(runs):
        text = recipe_text(name, recipes)
        if re.search(r"\$\((SLOPCC|SLOPAS|SLOPLD|SLOPARC|CC_COMMAND)\)|"
                     r"(\$\(BIN\)|/bin)/(slopcc|slopas|slopld|sloparc|cc)(?![\w-])", text):
            problems.append(f"{name}: its recipe names the GCC build's tools; use SLOPCC_TOOLS")
        for script in SCRIPT_RE.findall(text):
            problems += [f"{name}: {p}" for p in script_problems(ROOT / script)]

    for job in JOBS:
        if not re.search(r"^ *- target: %s$" % job, workflow, re.M):
            problems.append(f".github/workflows/ci.yml has no job for {job}")
    return problems, runs, opt_runs


def level_problems(make):
    """slopcc-libc-stage2 must compare build/slop with a stage-2 build of its own level."""
    problems = []
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    for level in ("", "-O1"):
        out = subprocess.run([make, "-n", "MAKE=echo", "SLOPB_OPT=" + level,
                              "slopcc-libc-stage2"], cwd=ROOT, env=env, capture_output=True,
                             text=True, check=False).stdout.replace("\\\n", " ")
        made = re.findall(r"^--no-print-directory SLOPB=(\S+) SLOPB_OPT=(\S*) ", out, re.M)
        compared = re.findall(r"slopcc-build\.py compare (\S+) (\S+) .*--name slopcc-libc-stage2",
                              out)
        if len(made) != 1 or len(compared) != 1:
            problems.append(f"slopcc-libc-stage2 with SLOPB_OPT={level}: no build and "
                            "comparison in make -n")
        elif (made[0][1] != level or compared[0][1] != made[0][0] or
              os.path.basename(compared[0][0]) != "slop" + level):
            problems.append(f"slopcc-libc-stage2 with SLOPB_OPT={level} compares "
                            f"{compared[0][0]} with a build made with SLOPB_OPT={made[0][1]}")
    return problems


def self_test(prereqs, recipes, workflow):
    """Each run taken out of its job, given to both jobs or run beside another of the same
    suite, and each job taken out of CI, must be noticed."""
    missed = []
    for job, other in (JOBS, JOBS[::-1]):
        for run in sorted(p for p in prereqs[job] if p.startswith("stage2-")):
            name = re.sub("^stage2-(opt-|no-tools-)?", "", run)
            for what, change in (
                    ("taken out of " + job, {job: [p for p in prereqs[job] if p != run]}),
                    ("in both jobs", {other: [run, ".WAIT"] + prereqs[other]})):
                found = check({**prereqs, **change}, recipes, workflow)[0]
                if not any(name in p for p in found):
                    missed.append(f"{run} {what} is not noticed")
        unwaited = {job: [p for p in prereqs[job] if p != ".WAIT"]}
        if not check({**prereqs, **unwaited}, recipes, workflow)[0]:
            missed.append(f"{job} without .WAIT is not noticed")
        if not check(prereqs, recipes, workflow.replace("target: %s\n" % job,
                                                        "target: other\n"))[0]:
            missed.append(f"the missing CI job {job} is not noticed")
    more = {**prereqs, "check": prereqs["check"] + ["slopcc-new-test"]}
    if not check(more, recipes, workflow)[0]:
        missed.append("a new compiler suite of make check is not noticed")
    return missed


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip().splitlines()[-1])
        return 2
    _, prereqs, recipes, problems = load_images_test().read_database(sys.argv[1])
    workflow = (ROOT / ".github" / "workflows" / "ci.yml").read_text()
    found, runs, opt_runs = check(prereqs, recipes, workflow)
    problems += found + level_problems(sys.argv[1])
    if not problems:
        problems = self_test(prereqs, recipes, workflow)
    for p in problems:
        print("stage2-suites-check: FAIL: " + p)
    if problems:
        return 1
    print("stage2-suites-check: PASS (%d suites on stage 2's tools, %d of them again with "
          "-O1, in two CI jobs; %d of make check left out with a reason; each run taken out of "
          "its job is noticed)" % (len(runs), len(opt_runs), len(LEFT_OUT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
