#!/usr/bin/env python3
"""Check that make refuses a checkout whose path the shell or make would read as something else.

The recipes pass absolute paths to the shell without quotes. In R&D/slopinux `make clean` ran
`rm -rf .../R` and deleted the directory R beside R&D; in slopinux[1] it deleted build/ of a
checkout slopinux1. Each case is a copy of the make files in such a path, with a neighbour that
an unquoted path would hit, and runs the real `make clean` there. Everything is below
$(BUILD)/test/checkout-path, and so is what a faulty rule would delete.

`make clean` must also delete what it can when find may not open a directory in build/, as one
that a test left as another user. A stand-in for find reports that, because the owner and root
may open every directory. The Makefile of the components' repositories must do the same.

Usage: checkout-path-test.py MAKE
"""

import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ.get("BUILD") or ROOT / "build") / "test" / "checkout-path"
# The path of the checkout, and a directory beside it that must survive.
REFUSED = [("R&D/slopinux", "R"), ("slopinux[1]", "slopinux1/build"), ("my projects/slopinux", "my"),
           ("a;b/slopinux", "a"), ("a|b/slopinux", "a"), ("a<b/slopinux", "a"),
           ("a>b/slopinux", "a"), ("a(b)/slopinux", "a"), ("a$HOME/slopinux", "a"),
           ("a`true`/slopinux", "a"), ("it's/slopinux", "its"), ('a"b/slopinux', "ab"),
           ("a\\b/slopinux", "ab"), ("slopinux*", "slopinux2/build"),
           ("slopinux?", "slopinux2/build"), ("a{b,c}/slopinux", "ab/slopinux/build"),
           ("a#b/slopinux", "a"), ("tab\there/slopinux", "tab"), ("a=b/slopinux", "a"),
           ("a:b/slopinux", "a"), ("a%b/slopinux", "a"), ("slopinux ", "slopinux")]
ACCEPTED = ["slopinux", "zażółć-gęślą/slopinux", "C++_1.0,a@b~c!-d^/slopinux"]
failures = 0


def check(name, condition, detail=""):
    global failures
    if not condition:
        failures += 1
        print(f"checkout-path-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def files(directory):
    return {path.relative_to(directory) for path in directory.rglob("*") if path.is_file()}


def clean(make, number, path, neighbour=None, top=ROOT, tools=None):
    """Run `make clean` in a copy at PATH of the make files in TOP, with the programs in TOOLS:
    its result, and which files are gone."""
    case = WORK / str(number)
    tree = case / path
    for source in [top / "Makefile", *top.glob("*/*.mk")]:
        target = tree / source.relative_to(top)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(source, target)
    for keep in [tree / "build/obj/file.o", *([case / neighbour / "keep"] if neighbour else [])]:
        keep.parent.mkdir(parents=True, exist_ok=True)
        keep.write_text("data\n")
    before = files(case)
    env = {name: value for name, value in os.environ.items()
           if name not in ("BUILD", "MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    if tools:
        env["PATH"] = f"{tools}:{env['PATH']}"
    result = subprocess.run([make, "clean"], cwd=tree, env=env, text=True, timeout=60,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result, before - files(case), tree


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: checkout-path-test.py MAKE")
    shutil.rmtree(WORK, ignore_errors=True)
    for number, (path, neighbour) in enumerate(REFUSED):
        result, gone, tree = clean(sys.argv[1], number, path, neighbour)
        check(f"{path!r}: nothing is deleted", not gone, ", ".join(map(str, sorted(gone))))
        check(f"{path!r}: make refuses it and names it",
              result.returncode == 2 and f"the path of the checkout, {tree}, has" in result.stdout,
              f"status {result.returncode}: {result.stdout[-300:]}")
    for number, path in enumerate(ACCEPTED, len(REFUSED)):
        result, gone, tree = clean(sys.argv[1], number, path)
        check(f"{path!r}: build/ is deleted, and nothing else", result.returncode == 0
              and gone == {Path(path) / "build/obj/file.o"} and not (tree / "build").exists(),
              f"status {result.returncode}: {result.stdout[-300:]}")
    tools = WORK / "tools"
    tools.mkdir()
    (tools / "find").write_text(f'#!/bin/sh\n{shutil.which("find")} "$@"\n'
                                'case "$1" in *build) echo "find: Permission denied" >&2; exit 1 ;; esac\n')
    (tools / "find").chmod(0o755)
    for number, top in enumerate((ROOT, ROOT / "scripts/component-repository"),
                                 len(REFUSED) + len(ACCEPTED)):
        result, gone, tree = clean(sys.argv[1], number, "slopinux", top=top, tools=tools)
        check(f"{top / 'Makefile'}: build/ is deleted although find fails",
              "find: Permission denied" in result.stdout
              and gone == {Path("slopinux/build/obj/file.o")} and not (tree / "build").exists(),
              f"status {result.returncode}: {result.stdout[-300:]}")
    if failures:
        print(f"checkout-path-test: FAIL ({failures} checks)", file=sys.stderr)
        return 1
    shutil.rmtree(WORK)
    print(f"checkout-path-test: PASS ({len(REFUSED)} paths refused, {len(ACCEPTED)} accepted, "
          "2 cleaned although find fails)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
