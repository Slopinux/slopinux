#!/usr/bin/env python3
"""Check that every QEMU target builds the image it boots before it boots it.

A `run-*` rule passes its image to the boot script as INITRAMFS="$(VAR)" or
IMAGE="$(VAR)" and must list that image (or a target that makes it) as a
prerequisite. make expands a rule's prerequisites when it reads the rule, so a
prerequisite whose `:=` variable is defined further down the Makefile is empty:
the rule then boots whatever image happens to exist, and in a fresh tree the
boot fails with "initramfs not found" (Stage 8 #14j, D-149). A dry run in a
tree where the images already exist does not show this.

This test reads make's database once (`make -pq`, which runs no recipe) and
checks, for every `run-*` rule whose recipe names an image that way:
1. the variable has a non-empty value;
2. the image is made by a target reachable from the rule's prerequisites:
   either the image path itself is a target with a recipe, or a reachable
   target's recipe names the same variable (the phony `stage6-root-image`
   style).

The same read of the database also fails on two Makefile defects that a build does
not stop on: any `warning:` make prints while reading the makefiles (for example
"overriding recipe for target" when two rules give one target a recipe, as the slopcc
build's account-tool audit stamps had after a merge, D-149), and an ELF-audit stamp
(`.audit-*`) listed with a `%` in its name (a pattern rule that `make -pq` shows like a
target, which slopcc-diff and slopld-diff in slopcc's repository then try to build, D-145).

It also compares every QEMU suite of the slopcc build with the default build's suite of
the same name without `-slopcc`: the boot command must be the same, variable by variable,
but for the image, the names in TWIN_OWN and the deadlines in TWIN_DEADLINES. Otherwise a
check that only one of them asks for (run-test-slopinit-slopcc had no UNEXPECTED_PATTERN,
so a failed umount passed there) goes unnoticed. TWIN_DEADLINES gives both suites' values,
so a deadline of either build that changes alone fails here.

scripts/make-spam-build-initramfs.py makes two images, chosen by its argument; any other
argument must be refused before anything is written (Stage 8 #14n).

Every rule that builds a Stage 6 root image must have each configuration file of the
image as a prerequisite, or make keeps an old image after a change (#492).

Last, every rule that uses $(KERNEL), also through a variable, must have the pinned kernel as a
prerequisite, because the rule that fetches it may not have run (D-283). With KERNEL=FILE no rule
may have it, and nothing that `make check` builds may ever have it. The two suites that build
everything twice look for it themselves, because make does not see what their own makes do.

`make check` runs this in this repository and in the tree with the sources (D-287). The suites of the
slopcc build and that script are only there, and each tree has images of its own.

Usage: run-test-images-test.py MAKE
"""

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import stage10

SOURCES = (ROOT / "SOURCES").exists()  # the tree that `make source-tree` writes
# How many there are in this tree: images in run-* rules and rules that use the kernel, at least, and
# rules that build a Stage 6 root image, exactly.
IMAGES, KERNEL_RULES, STAGE6_RULES = (40, 50, 4) if SOURCES else (15, 30, 1)
IMAGE_RE = re.compile(r'\b(?:INITRAMFS|IMAGE)="\$\(([A-Za-z0-9_]+)\)"')
PROBE = ".run-test-images-probe"
# What a slopcc suite and its twin may set differently: the image, the report's label and
# the interactive target that the console tests boot.
TWIN_OWN = {"INITRAMFS", "IMAGE", "LABEL", "RUN_TARGET"}
# The one slopcc suite whose name without -slopcc is no target: libc-test with the debug
# allocator, which the default build runs on the host only.
TWIN_OF = {"run-test-libc-slopcc-debug": "run-test-libc"}
# A suite of the compiler itself, not of a component built by it: there is no default-build
# suite it could be compared with (14n, D-219).
NO_TWIN = {"run-test-slopcc-package"}
# run-qemu-test looks at the default kernel only if that is there: `make check` does not need one.
# source-goals needs it for some goals, which kernel_problems() checks.
NO_KERNEL = {"run-qemu-test", "source-goals"}
# The two suites of tests/spam/spam-build-selftest.rs, which picks its suite from its
# fixtures and prints a final banner of its own (#403): target -> (banner, image variable).
# Each host target must require its own suite's banner and boot its own image.
SUITE_IMAGES = {
    "run-test-spam-build": ("spam-build-selftest: PASS (", "SPAM_BUILD_INITRAMFS"),
    "run-test-slopcc-package": ("slopcc-package-selftest: PASS (",
                                "SLOPCC_PACKAGE_INITRAMFS"),
}


def suite_deadline(seconds):
    """A suite's own run or boot deadline; TIMEOUT=N still overrides it."""
    return f'"$(call qemu_timeout,{seconds})"'


def step_deadline(name, seconds):
    """A suite's own password-step deadline; NAME=N still overrides it."""
    return f'"$(or $({name}),{seconds})"'


# Deadlines of the slopcc build, whose programs are not optimised, that D-081's rule sets
# apart from the twin's: 4 times the slowest TCG time of each build, rounded up (measured
# times in docs/slopcc/README.md §17). {suite: {variable: (the twin's text, the suite's)}},
# None where a rule passes none and the script's default holds.
MAKE_TIMEOUT = '"$(TIMEOUT)"'  # toolchain.mk's default, 60 s
TWIN_DEADLINES = {
    "run-test-libc-slopcc": {"TIMEOUT": (MAKE_TIMEOUT, suite_deadline(90))},
    "run-test-libc-slopcc-debug": {"TIMEOUT": (MAKE_TIMEOUT, suite_deadline(870))},
    "run-test-slopinit-slopcc": {"TIMEOUT": (suite_deadline(120), suite_deadline(150))},
    "run-test-login-slopcc": {
        "TIMEOUT": (suite_deadline(360), suite_deadline(3480)),
        "LOGIN_TIMEOUT": (None, step_deadline("LOGIN_TIMEOUT", 360)),
        "FAILED_LOGIN_TIMEOUT": (None, step_deadline("FAILED_LOGIN_TIMEOUT", 360))},
    "run-test-libc-ubsan-slopcc": {"TIMEOUT": (MAKE_TIMEOUT, suite_deadline(90))},
    "run-test-slopinit-ubsan-slopcc": {"TIMEOUT": (suite_deadline(120), suite_deadline(150))},
    "run-test-login-ubsan-slopcc": {
        "TIMEOUT": (suite_deadline(660), suite_deadline(3990)),
        "LOGIN_TIMEOUT": (step_deadline("LOGIN_TIMEOUT", 70), step_deadline("LOGIN_TIMEOUT", 375)),
        "FAILED_LOGIN_TIMEOUT": (step_deadline("FAILED_LOGIN_TIMEOUT", 70),
                                 step_deadline("FAILED_LOGIN_TIMEOUT", 375))},
    "run-test-stage6-system-ubsan-slopcc": {
        "TIMEOUT": (suite_deadline(270), suite_deadline(2040)),
        "LOGIN_TIMEOUT": (step_deadline("LOGIN_TIMEOUT", 70), step_deadline("LOGIN_TIMEOUT", 375)),
        "FAILED_LOGIN_TIMEOUT": (step_deadline("FAILED_LOGIN_TIMEOUT", 70),
                                 step_deadline("FAILED_LOGIN_TIMEOUT", 375))},
    "run-test-stage6-system-slopcc": {
        "TIMEOUT": (suite_deadline(180), suite_deadline(1980)),
        "LOGIN_TIMEOUT": (None, step_deadline("LOGIN_TIMEOUT", 360)),
        "FAILED_LOGIN_TIMEOUT": (None, step_deadline("FAILED_LOGIN_TIMEOUT", 360))},
}

# What holds where the twin passes no deadline of its own: (file, line).
DEFAULT_DEADLINES = [("scripts/toolchain.mk", "TIMEOUT ?= 60")] + [
    (f"scripts/tests/{suite}-test.py",
     f'{name} = float(os.environ.get("{name}") or "25")')
    for suite in ("login-console", "stage6-system")
    for name in ("LOGIN_TIMEOUT", "FAILED_LOGIN_TIMEOUT")]


def makefile_problems(result):
    """make's warnings while reading the makefiles, and `.audit-*` stamps with a `%`."""
    problems = [line.strip() for line in result.stderr.splitlines()
                if re.search(r"(^|:\d+: )warning: ", line)]
    for line in result.stdout.splitlines():
        match = re.match(r"^(\S*/\.audit-[^:\s]*%[^:\s]*):", line)
        if match:
            problems.append(f"{match.group(1)}: an audit stamp with % (a pattern rule)")
    return problems


def read_database(make, *settings, env=None):
    """make's database: variables, rules' prerequisites and recipes."""
    result = subprocess.run(
        [make, "--no-print-directory", "-pq", "-f", "Makefile", *settings, PROBE],
        cwd=ROOT, env=env, capture_output=True, text=True, check=False)
    if "# Variables" not in result.stdout or "# Files" not in result.stdout:
        sys.exit("run-test-images-test: make printed no database\n"
                 + result.stderr.strip())
    problems = makefile_problems(result)
    variables = {}
    prereqs = {}
    recipes = {}
    section = None
    target = None
    for line in result.stdout.splitlines():
        if line.startswith("# Variables"):
            section, target = "vars", None
            continue
        if line.startswith("# Files"):
            section, target = "files", None
            continue
        if line.startswith(("# Pattern-specific", "# Directories", "# Implicit Rules",
                            "# VPATH")):
            section, target = None, None
            continue
        if section == "vars":
            match = re.match(r"^([A-Za-z0-9_.]+) :?= ?(.*)$", line)
            if match:
                variables[match.group(1)] = match.group(2)
            continue
        if section != "files":
            continue
        if line.startswith("\t"):
            if target is not None:
                recipes.setdefault(target, []).append(line[1:])
            continue
        if not line or line.startswith("#"):
            if not line:
                target = None
            continue
        match = re.match(r"^([^:#=\s][^:=]*?):{1,2}(?!=)(.*)$", line)
        if match:
            target = match.group(1).strip()
            deps = match.group(2).split("|")[0].split()
            prereqs.setdefault(target, []).extend(deps)
    return variables, prereqs, recipes, problems


def expand(value, variables, depth=0):
    """Expand $(NAME) references the way a recursive variable would."""
    if depth > 20:
        return value
    return re.sub(r"\$\(([A-Za-z0-9_]+)\)",
                  lambda m: expand(variables.get(m.group(1), ""), variables, depth + 1),
                  value)


def provides(start, image, var, prereqs, recipes):
    """Whether a target reachable from start's prerequisites makes image."""
    seen = set()
    stack = list(prereqs.get(start, []))
    ref = f"$({var})"
    while stack:
        node = stack.pop()
        if node in seen:
            continue
        seen.add(node)
        text = "\n".join(recipes.get(node, []))
        if node == image and text:
            return True
        if ref in text:
            return True
        stack.extend(prereqs.get(node, []))
    return False


def boot_command(recipe):
    """(variables, command) of the recipe line that boots, or None."""
    for line in "\n".join(recipe).replace("\\\n", " ").splitlines():
        words = re.findall(r'(?:"[^"]*"|\$\([^)]*\)|[^\s"])+', line.lstrip("@"))
        if not words or not words[0].startswith("BUILD="):
            continue
        settings = {}
        while words and re.match(r"[A-Z][A-Z0-9_]*=", words[0]):
            name, _, value = words.pop(0).partition("=")
            settings[name] = value
        return settings, " ".join(words)
    return None


def twin_problems(recipes):
    """(number of slopcc suites, differences from their default-build twins)."""
    suites = [t for t in sorted(recipes) if re.match(r"run-test-(.*-)?slopcc(-|$)", t)
              and t not in NO_TWIN]
    problems = []
    for target in suites:
        twin = TWIN_OF.get(target, target.replace("-slopcc", "", 1))
        ours, theirs = (boot_command(recipes.get(t, [])) for t in (target, twin))
        if ours is None or theirs is None:
            problems.append(f"{target}: no boot command in "
                            f"{target if ours is None else twin}")
            continue
        deadlines = TWIN_DEADLINES.get(target, {})
        for name, wanted in sorted(deadlines.items()):
            for suite, text, want in ((twin, theirs[0].get(name), wanted[0]),
                                      (target, ours[0].get(name), wanted[1])):
                if text != want:
                    problems.append(f"{suite}: {name} is {text or 'not set'}, "
                                    f"TWIN_DEADLINES has {want or 'not set'}")
        for name in sorted((ours[0].keys() | theirs[0].keys()) - TWIN_OWN
                           - deadlines.keys()):
            if ours[0].get(name) != theirs[0].get(name):
                problems.append(f"{target}: {name} is {ours[0].get(name, 'not set')}, "
                                f"in {twin} {theirs[0].get(name, 'not set')}")
        if ours[1] != theirs[1]:
            problems.append(f"{target}: runs '{ours[1]}', {twin} runs '{theirs[1]}'")
    for path, default in DEFAULT_DEADLINES:
        if default not in (ROOT / path).read_text().splitlines():
            problems.append(f"{path}: no line '{default}'")
    for target in sorted(TWIN_DEADLINES.keys() - set(suites)):
        problems.append(f"{target}: in TWIN_DEADLINES, but no such suite")
    if len(suites) < 11:  # 7 of the plain build, 4 of the UBSan build
        problems.append(f"only {len(suites)} suites of the slopcc build found")
    return len(suites), problems


def unquote(value):
    if len(value) >= 2 and value[0] == value[-1] == '"':
        return value[1:-1]
    return value


def suite_settings(recipes):
    """The boot settings of each spam-build suite target, where it has a boot command."""
    settings = {}
    for target in SUITE_IMAGES:
        command = boot_command(recipes.get(target, []))
        if command is not None:
            settings[target] = command[0]
    return settings


def suite_problems(settings):
    """Each spam-build suite target boots its own image and requires its own banner."""
    problems = []
    for target, (banner, image) in sorted(SUITE_IMAGES.items()):
        ours = settings.get(target)
        if ours is None:
            problems.append(f"{target}: no boot command")
            continue
        got = unquote(ours.get("BANNER", ""))
        if got != banner:
            problems.append(f"{target}: BANNER is {got or 'not set'}, expected '{banner}'")
        got = unquote(ours.get("INITRAMFS", ""))
        want = f"$({image})"
        if got != want:
            problems.append(f"{target}: INITRAMFS is {got or 'not set'}, expected '{want}'")
    return problems


def suite_swap_problems(settings):
    """The suite checks catch the two suites' banners or images swapped."""
    if set(settings) != set(SUITE_IMAGES):
        return []
    problems = []
    first, second = sorted(SUITE_IMAGES)
    for name in ("BANNER", "INITRAMFS"):
        swapped = {target: dict(found) for target, found in settings.items()}
        swapped[first][name], swapped[second][name] = (
            swapped[second].get(name, ""), swapped[first].get(name, ""))
        found = suite_problems(swapped)
        for target in (first, second):
            if not any(problem.startswith(f"{target}: {name} ") for problem in found):
                problems.append(f"swapping {name} was not caught for {target}: {found}")
    return problems


def argument_problems():
    """The script of these two images refuses other arguments and then writes nothing."""
    problems = []
    script = ROOT / "scripts/make-spam-build-initramfs.py"
    build = ROOT / "build/test/no-image-here"
    for args in (["no-such-image"], ["slopcc-package", "more"]):
        result = subprocess.run([sys.executable, str(script), *args], capture_output=True, text=True,
                                env={**os.environ, "BUILD": str(build)}, check=False)
        if (result.returncode == 0 or args[-1] not in result.stderr or "usage:" not in result.stderr
                or build.exists()):
            problems.append(f"{script.name} {' '.join(args)} is not refused (exit {result.returncode}): "
                            f"{result.stderr.strip()}")
    return problems


def stage6_problems(prereqs, recipes):
    """The rules of the Stage 6 root images that miss a configuration file of the image."""
    # In the checkout, as they are with a TMPDIR there: they must not count as configuration.
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
        programs = Path(directory)
        for name in (stage10.STAGE6.init, *stage10.STAGE6.programs.split()):
            (programs / name).touch()
        placed = stage10.prepare_tree(stage10.STAGE6, programs / "root", programs)
    needed = {str(file.source.relative_to(ROOT)) for file in placed
              if ROOT / "config/slop" in file.source.parents}
    rules = [target for target, recipe in recipes.items()
             if "scripts/stage10.py stage6 " in "\n".join(recipe)]

    def stale(have):
        return [f"{target} is not rebuilt when {name} changes"
                for target in rules for name in sorted(needed - set(have.get(target, [])))]

    problems = stale(prereqs)
    if len(rules) != STAGE6_RULES or not needed:
        problems.append(f"{len(rules)} rules build a Stage 6 root image from {len(needed)} "
                        f"configuration files; expected {STAGE6_RULES}")
    # A rule that loses one of its files is noticed.
    lost = "config/slop/sloplog.conf"
    without = {target: [name for name in prereqs.get(target, []) if name != lost]
               for target in rules}
    if not problems and stale(without) != [f"{target} is not rebuilt when {lost} changes"
                                           for target in rules]:
        problems.append(f"rules without {lost} were not noticed: {stale(without)}")
    return problems


def kernel_users(variables, recipes):
    """The rules whose recipe names $(KERNEL), or a variable whose value does."""
    names, found = {"KERNEL"}, set()
    while names != found:
        found = names
        named = re.compile(r"\$\((?:call )?(?:%s)[),]" % "|".join(sorted(names)))
        names = found | {name for name, value in variables.items() if named.search(value)}
    return {target for target, recipe in recipes.items()
            if named.search("\n".join(recipe))} - NO_KERNEL


def way(start, end, prereqs):
    """The targets from start to end, each a prerequisite of the one before; [] if there are none."""
    before, left = {start: None}, [start]
    while left:
        target = left.pop()
        if target == end:
            found = [target]
            while before[found[0]] is not None:
                found.insert(0, before[found[0]])
            return found
        for name in prereqs.get(target, []):
            if name not in before:
                before[name] = target
                left.append(name)
    return []


def kernel_problems(make):
    """(number of rules that use the kernel, those without the pinned one as a prerequisite)."""
    env = {name: value for name, value in os.environ.items()
           if name not in ("KERNEL", "MAKEFLAGS", "MAKEOVERRIDES", "MFLAGS")}
    # A kernel that is there already would be a prerequisite of a rule with $(wildcard $(KERNEL)).
    build = ROOT / "build/test/no-kernel-here"
    variables, prereqs, recipes, _ = read_database(make, f"BUILD={build}", env=env)
    pinned = f"{build}/kernel/vmlinuz"
    users = kernel_users(variables, recipes)
    if len(users) < KERNEL_RULES or variables.get("PINNED_KERNEL") != pinned or not recipes.get(pinned):
        return len(users), [f"{len(users)} rules use the kernel {variables.get('PINNED_KERNEL')}; "
                            f"expected {KERNEL_RULES} or more, and a rule that makes {pinned}"]
    problems = [f"{target} uses the kernel, but is not in KERNEL_USERS"
                for target in sorted(users) if pinned not in prereqs.get(target, [])]
    if not way("run-tests", pinned, prereqs):
        problems.append("run-tests does not need the pinned kernel; then the next check says nothing")
    if found := way("check", pinned, prereqs):
        problems.append(f"make check would fetch the pinned kernel: {' -> '.join(found)}")
    for goal, needed in () if SOURCES else (("run-tests", True), ("run-test", True), ("check", False)):
        _, there, *_ = read_database(make, f"BUILD={build}", f"MAKECMDGOALS={goal}", env=env)
        if (pinned in there.get("source-goals", [])) != needed:
            problems.append(f"make {goal} {'does not fetch' if needed else 'fetches'} the pinned kernel "
                            "for the tree with the sources")
    variables, prereqs, *_ = read_database(make, f"BUILD={build}", "KERNEL=/another/vmlinuz",
                                           env=env)
    if variables.get("PINNED_KERNEL") or pinned in " ".join(sum(prereqs.values(), [])):
        problems.append("the pinned kernel is fetched although KERNEL names another one")
    return len(users), problems


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: run-test-images-test.py MAKE")
    variables, prereqs, recipes, problems = read_database(sys.argv[1])
    for problem in problems:
        print(f"run-test-images-test: FAIL: Makefile: {problem}")
    checks = 0
    failures = len(problems)
    for target in sorted(recipes):
        if not target.startswith("run-"):
            continue
        names = sorted(set(IMAGE_RE.findall("\n".join(recipes[target]))))
        for var in names:
            checks += 1
            image = expand(variables.get(var, ""), variables).strip()
            if not image:
                failures += 1
                print(f"run-test-images-test: FAIL: {target}: $({var}) is empty")
            elif not provides(target, image, var, prereqs, recipes):
                failures += 1
                print(f"run-test-images-test: FAIL: {target} boots $({var}) = {image}, "
                      f"but no prerequisite makes it (prerequisites: "
                      f"{' '.join(prereqs.get(target, [])) or 'none'})")
    twins, differences = twin_problems(recipes) if SOURCES else (0, [])
    for problem in differences:
        print(f"run-test-images-test: FAIL: {problem}")
    failures += len(differences)
    stale = stage6_problems(prereqs, recipes)
    for problem in stale:
        print(f"run-test-images-test: FAIL: {problem}")
    failures += len(stale)
    users, unpinned = kernel_problems(sys.argv[1])
    for problem in unpinned:
        print(f"run-test-images-test: FAIL: {problem}")
    failures += len(unpinned)
    settings = suite_settings(recipes)
    suite_diff = [*suite_problems(settings), *suite_swap_problems(settings),
                  *argument_problems()] if SOURCES else []
    for problem in suite_diff:
        print(f"run-test-images-test: FAIL: {problem}")
    failures += len(suite_diff)
    if checks < IMAGES:
        print(f"run-test-images-test: FAIL: only {checks} images found in run-* rules")
        return 1
    if failures:
        print(f"run-test-images-test: FAIL ({failures} problem(s): {len(problems)} in the "
              f"Makefile, {len(differences)} in the slopcc suites, "
              f"{failures - len(problems) - len(differences)} in the rest)")
        return 1
    deadlines = sum(len(names) for names in TWIN_DEADLINES.values())
    compared = (f"{twins} slopcc suites boot as their twins do, {deadlines} deadlines of "
                f"{len(TWIN_DEADLINES)} of them set apart by D-081; the two spam-build suites "
                f"require their own banners and images, and their script refuses other arguments; "
                ) if SOURCES else ""
    print(f"run-test-images-test: PASS ({checks} run-* images, each made by a prerequisite; "
          f"{compared}the Stage 6 images are rebuilt when their "
          f"configuration changes; {users} rules that use the kernel have the pinned one as a "
          f"prerequisite, and make check needs none; no make warning, no audit stamp with %)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
