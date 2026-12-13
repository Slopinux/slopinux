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

Usage: run-test-images-test.py MAKE
"""

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IMAGE_RE = re.compile(r'\b(?:INITRAMFS|IMAGE)="\$\(([A-Za-z0-9_]+)\)"')
PROBE = ".run-test-images-probe"


def read_database(make):
    """make's database: variables, rules' prerequisites and recipes."""
    result = subprocess.run(
        [make, "--no-print-directory", "-pq", "-f", "Makefile", PROBE],
        cwd=ROOT, capture_output=True, text=True, check=False)
    if "# Variables" not in result.stdout or "# Files" not in result.stdout:
        sys.exit("run-test-images-test: make printed no database\n"
                 + result.stderr.strip())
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
    return variables, prereqs, recipes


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


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: run-test-images-test.py MAKE")
    variables, prereqs, recipes = read_database(sys.argv[1])
    checks = 0
    failures = 0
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
    if checks < 40:
        print(f"run-test-images-test: FAIL: only {checks} images found in run-* rules")
        return 1
    if failures:
        print(f"run-test-images-test: FAIL ({failures} of {checks} run-* images)")
        return 1
    print(f"run-test-images-test: PASS ({checks} run-* images, each made by a prerequisite)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
