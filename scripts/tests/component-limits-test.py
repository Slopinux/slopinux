#!/usr/bin/env python3
"""Pin the time limits of the component suites for GCC's build and for slopcc's.

A limit only guards against a hang. By D-081's rule it is 4 times the slowest time
measured on the slowest supported host, so the slopcc build's suites, whose programs are
not optimised, need longer limits than the same suites on GCC's build (Stage 8 #14j,
D-149). This test checks that
1. each `*-slopcc` target, and each `*-ubsan-slopcc` one (the slopcc build's UBSan
   programs, Stage 8 #14k, D-150), passes exactly its limits of the table below, with `VAR=N` on
   make's command line or in the environment still overriding them, and no target of the
   GCC build passes one, so that GCC's builds keep the scripts' defaults;
2. each script enforces its default, and the limit it is given, in every limited step:
   the scripts run with stand-ins for `timeout`, `sleep`, `python3` and the programs,
   which at most write down what they are given, so nothing is measured or waits;
3. a limit that is not a positive whole number is refused (status 2).

Usage: component-limits-test.py MAKE
"""

import importlib.util
import os
import re
import shutil
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", "build"))
WORK = (BUILD if BUILD.is_absolute() else ROOT / BUILD) / "test" / "component-limits"

# suite: the targets of GCC's builds; variable: (the script's default, the slopcc build's,
# the slopcc build's UBSan programs'). None: the target passes none and keeps the default,
# which holds there by the rule (slopsh-fuzz has no target for the plain build).
SUITES = {
    "journal-fuzz": (["journal-fuzz-run"], {"JOURNAL_FUZZ_TIMEOUT": (90, 600, None)}),
    "slopcrypto-test": (["slopcrypto-test-run"], {"SLOPCRYPTO_TEST_TIMEOUT": (120, 1200, 1950)}),
    "slopuser-test": (["slopuser-test-run", "slopuser-test-ubsan-run"],
                      {"SLOPUSER_TEST_STEP_LIMIT": (15, 330, 355)}),
    "passwd-test": (["passwd-test-run", "passwd-test-ubsan-run"],
                    {"PASSWD_TEST_STEP_LIMIT": (15, 330, 355),
                     "PASSWD_TEST_STOP_LIMIT": (20, 505, 695)}),
    "sloplogd-test": (["sloplogd-test", "sloplogd-test-ubsan"],
                      {"SLOPLOG_TEST_POLL_LIMIT": (10, 20, 20)}),
    "sloplog-test": (["sloplog-test"], {"SLOPLOG_TEST_QUERY_LIMIT": (5, 10, None)}),
    "journal-chain-test": (["journal-chain-test", "journal-chain-test-ubsan"],
                           {"SLOPLOG_TEST_POLL_LIMIT": (10, 20, 20),
                            "SLOPLOG_TEST_QUERY_LIMIT": (5, 10, 10)}),
    "slopsh-test": (["slopsh-test", "slopsh-test-ubsan"], {"SLOPSH_TEST_RUN_LIMIT": (5, 15, 30)}),
    "slopsh-fuzz": (["slopsh-fuzz"], {"SLOPSH_FUZZ_TOTAL_LIMIT": (90, None, 300)}),
}

# The suites in Python: loaded as a module without running them, with a subprocess.run
# that writes down its limit, they call the functions their limited steps go through.
PROBES = {
    "sloplogd-test": ("tests/sloplogd/test_sloplogd.py", """
seen("polls", inspect.signature(suite.wait_until).parameters["timeout"].default)
seen("start", suite.POLL_TIMEOUT)
"""),
    "sloplog-test": ("tests/sloplog/test_sloplog.py", "suite.run()\n"),
    "journal-chain-test": ("scripts/tests/journal-chain-test.py", """
suite.query()
for step in suite.wait_until, suite.running, suite.follow:
    seen("polls", inspect.signature(step).parameters["timeout"].default)
"""),
    "slopsh-test": ("tests/slopsh/test_slopsh.py", """
test = suite.SlopshTests()
test.env, test.work = {}, "."
test.run_shell("-c", ":")
"""),
    # A clock that stands at 0: the deadline of the first input is the run's limit.
    "slopsh-fuzz": ("tests/slopsh/fuzz_slopsh.py", """
suite.time.monotonic = lambda: 0
suite.check_instrumentation = lambda: None
def first_input(cwd, source, expected, deadline):
    seen("whole", deadline)
    sys.exit()
suite.run_input = first_input
suite.exercise(None, None)
"""),
}
PROBE = """
import importlib.util, inspect, os, subprocess, sys
def seen(what, limit):
    with open(os.environ["LIMITS_SEEN"], "a") as out:
        print(what, limit, file=out)
subprocess.run = lambda *args, timeout=None, **rest: seen("timeout", timeout)
sys.path.insert(0, os.path.dirname(sys.argv[1]))
spec = importlib.util.spec_from_file_location("suite", sys.argv[1])
suite = importlib.util.module_from_spec(spec)
spec.loader.exec_module(suite)
"""

# Shell functions that replace the commands of the same name, without a process for each
# of the polls. `timeout` writes down its limit, `sleep` which poll of its loop it is,
# `python3` (the lock holders, `python3 - LOCK READY [RELEASE SECONDS]`) how long it may
# hold the lock. `awk` answers what passwd-test reads as a process state.
# `python3` starts late, as on a busy machine, and `sleep` waits for the last background
# command to end: a loop that waits for a stand-in to start then polls once, on any
# machine, and only the loops that run to their limit poll often.
STUBS = """
timeout() { echo "timeout $1" >>"$LIMITS_SEEN"; }
sleep() { echo "poll ${tries:-0}" >>"$LIMITS_SEEN"; [ -z "${!:-}" ] || wait "$!"; }
python3() {
    # The blocked-stderr probe takes BIN, ETC and the per-hash limit, not a ready file.
    case "$2" in */bin/passwd-test) echo "diagnostic $4" >>"$LIMITS_SEEN"; return;; esac
    # The signal-mask probe takes just the stopped child's PID.
    if [ "$#" -eq 2 ]; then echo "signal-mask" >>"$LIMITS_SEEN"; return; fi
    command sleep 0.2
    [ "$#" -ne 5 ] || echo "holder $5" >>"$LIMITS_SEEN"
    : >"$3"
}
kill() { :; }  # the stand-in has already exited; awk models its stopped state
awk() { echo "$LIMITS_STATE"; }
grep() { return 1; }
. "$0"
"""
PROGRAMS = ("journal-fuzz-debug", "journal-fuzz", "slopcrypto-test", "slopuser-test",
            "slopuser", "passwd-test", "passwd", "slopuser-auth-test")

failures = 0
checks = 0


def check(name, good, detail=""):
    global failures, checks
    checks += 1
    if not good:
        failures += 1
        print(f"component-limits-test: FAIL: {name}: {detail}", file=sys.stderr)


def read_recipes(make):
    """make's database, as run-test-images-test reads it (no recipe runs)."""
    spec = importlib.util.spec_from_file_location(
        "images", ROOT / "scripts/tests/run-test-images-test.py")
    images = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(images)
    return images.read_database(make)[2]


def run(suite, settings, state=""):
    """(exit status, what the stand-ins saw) of the suite's script."""
    shutil.rmtree(WORK, ignore_errors=True)
    (WORK / "build/bin").mkdir(parents=True)
    for name in PROGRAMS:
        probe = ""
        if name == "passwd-test":
            probe = ('if [ -n "$SLOPUSER_TEST_ATTEMPT_TIME" ]; then '
                     'echo "parallel $SLOPUSER_TEST_LOCK_WAIT" >>"$LIMITS_SEEN"; fi\n')
        (WORK / "build/bin" / name).write_text("#!/bin/sh\n" + probe + "exit 0\n")
        (WORK / "build/bin" / name).chmod(0o755)
    seen = WORK / "seen"
    seen.touch()
    env = {name: value for name, value in os.environ.items()
           if not re.match(r"(JOURNAL_FUZZ|SLOPCRYPTO|SLOPUSER|PASSWD|SLOPLOG|SLOPSH)_|PROD$", name)}
    env.update({"LIMITS_SEEN": str(seen),
                "LIMITS_STATE": state, "BUILD": str(WORK / "build"), "PYTHON": "true",
                "JOURNAL_FUZZ_BINS": "journal-fuzz-debug journal-fuzz",
                "SLOPCRYPTO_TEST_BINS": "slopcrypto-test",
                "SLOPCRYPTO_TEST_ARCHIVES": "none.a"})
    env.update(settings)
    if suite in PROBES:
        path, probe = PROBES[suite]
        command = [sys.executable, "-B", "-c", PROBE + probe, path]
    else:
        path = ROOT / "scripts/tests" / f"{suite.removesuffix('-test')}-test.sh"
        command = ["sh", "-c", STUBS, str(path)]
    # The stand-ins do nothing, so the suites fail; only what was recorded counts.
    result = subprocess.run(command, cwd=ROOT, env=env, text=True,
                            stdin=subprocess.DEVNULL, capture_output=True, check=False)
    seen = Counter(seen.read_text().splitlines())
    # Poll N of a loop is written down once per loop that polls more than N times. The
    # loops that wait for a stand-in to start poll at most once.
    polls = {int(line.split()[1]): seen.pop(line) for line in list(seen)
             if line.startswith("poll ")}
    for last, count in polls.items():
        ended = count - polls.get(last + 1, 0)
        if last >= 50 and ended:
            seen[f"{last + 1} polls"] = ended
    return result.returncode, seen


def expected(suite, limits, state=""):
    """What the script's limited steps must ask for, given its limits in order."""
    if suite == "journal-fuzz":
        return {f"timeout {limits[0]}": 2}
    if suite == "slopcrypto-test":
        return {f"timeout {limits[0]}": 1}
    if suite == "sloplogd-test":
        return {f"polls {limits[0]}": 1, f"start {limits[0]}": 1}
    if suite == "sloplog-test":
        return {f"timeout {limits[0]}": 1}
    if suite == "journal-chain-test":
        return {f"timeout {limits[1]}": 1, f"polls {limits[0]}": 3}
    if suite == "slopsh-test":
        return {f"timeout {limits[0]}": 1}
    if suite == "slopsh-fuzz":
        return {f"whole {limits[0]}": 1}
    # The holder of the lock must outlive the steps that wait for it.
    if suite == "slopuser-test":
        # 0.5 s: the step that must still be waiting when it is stopped.
        return {f"timeout {limits[0]}": 2, "timeout 0.5": 1, f"holder {4 * limits[0]}": 1}
    step, stop = limits
    # Three initial prompts, a post-verification prompt and both full-pipe cases.
    seen = {f"holder {4 * step}": 3, "200 polls": 3, f"{20 * step} polls": 1,
            f"diagnostic {step}": 2, f"parallel {step}": 6}
    if state == "T":
        # Another edit at the prompt, with a busy lock, after staging and after rename.
        seen[f"timeout {step}"] = 4
        seen["signal-mask"] = 1
    else:
        # Prompt, attempt charge, and kill/continue at both locked stages.
        seen[f"timeout {step}"] = 1
        seen[f"{20 * stop} polls"] = 6
    return seen


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: component-limits-test.py MAKE")
    sys.dont_write_bytecode = True    # the imports below are of files in the repository
    recipes = read_recipes(sys.argv[1])
    for suite, (gcc_targets, variables) in SUITES.items():
        for build, target in enumerate((f"{suite}-slopcc", f"{suite}-ubsan-slopcc"), 1):
            recipe = "\n".join(recipes.get(target, []))
            for name, limits in variables.items():
                if limits[build] is None:
                    check(f"{target} keeps the default {name}", name not in recipe, recipe)
                    continue
                found = re.findall(rf'\b{name}="([^"]*)"', recipe)
                check(f"{target} passes {name}", found == [f"$(or $({name}),{limits[build]})"],
                      f"expected {limits[build]}, with an override, got {found}")
        for gcc_target in gcc_targets:
            recipe = "\n".join(recipes.get(gcc_target, []))
            check(f"{gcc_target} runs {suite}", re.search(r"tests/\S+\.(sh|py)", recipe), "no recipe")
            for name in variables:
                check(f"{gcc_target} keeps the default {name}", name not in recipe, recipe)
        defaults = [limits[0] for limits in variables.values()]
        # Small values stand for the slopcc build's, which are long to poll for.
        given = [7 - 2 * i for i in range(len(variables))]
        for limits, settings in ((defaults, {}),
                                 (given, dict(zip(variables, map(str, given))))):
            for state in ("", "T") if suite == "passwd-test" else ("",):
                _, seen = run(suite, settings, state)
                check(f"{suite} with {settings or 'its defaults'}"
                      + (" and a passwd that stops" if state else ""),
                      seen == expected(suite, limits, state),
                      f"expected {expected(suite, limits, state)}, got {dict(seen)}")
        for name in variables:
            if name == "JOURNAL_FUZZ_TIMEOUT":
                continue    # older than this test, not checked by its script
            for bad in ("abc", "0", "-5", "1.5"):
                status, seen = run(suite, {name: bad})
                check(f"{suite} with {name}={bad}", status == 2 and not seen,
                      f"status {status}, expected 2")
    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"component-limits-test: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"component-limits-test: PASS ({checks} checks: {len(SUITES)} suites, GCC's "
          f"limits and slopcc's)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
