#!/usr/bin/env python3
"""Check that make refuses a path that the shell or make would read as something else.

The recipes pass absolute paths to the shell without quotes. In R&D/slopinux `make clean` ran
`rm -rf .../R` and deleted the directory R beside R&D; in slopinux[1] it deleted build/ of a
checkout slopinux1, and with BUILD=build/a[1] it deleted build/a1. Each case is a copy of the make
files in such a path or with such a BUILD, with a neighbour that an unquoted path would hit, and
runs the real `make clean` there. Everything is below $(BUILD)/test/checkout-path, and so is what a
faulty rule would delete.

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
# BUILD in an ordinary checkout, and a directory there that must survive.
REFUSED_BUILD = [("build/bench[1]", "build/bench1"), ("build/bench*", "build/bench2"),
                 ("build/{a,b}", "build/a"), ("build/a b", "b"), ("build/a;b", "build/a"),
                 ("build/a&b", "build/a"), ("build/a\\b", "build/ab"), ("build/a ", "build/a"),
                 ("build/bench$1", "build/bench")]
ACCEPTED_BUILD = ["build/custom/obj", "build/a_1.0,b@c~d-e"]
failures = 0


def check(name, condition, detail=""):
    global failures
    if not condition:
        failures += 1
        print(f"checkout-path-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def files(directory):
    return {path.relative_to(directory) for path in directory.rglob("*") if path.is_file()}


def run(make, name, path, *keep, arguments=("clean",), env=(), top=ROOT):
    """Run make with these files in a copy at PATH of the make files in TOP: its result, and which
    files are gone."""
    case = WORK / name
    tree = case / path
    for source in [top / "Makefile", *top.glob("*/*.mk")]:
        target = tree / source.relative_to(top)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(source, target)
    for file in keep:
        (case / file).parent.mkdir(parents=True, exist_ok=True)
        (case / file).write_text("data\n")
    before = files(case)
    clear = ("BUILD", "MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")
    result = subprocess.run([make, *arguments], cwd=tree, text=True, timeout=60, env={
        **{name: value for name, value in os.environ.items() if name not in clear}, **dict(env)},
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result, before - files(case), tree


def try_builds(make):
    """BUILD in an ordinary checkout, relative and absolute, as an argument and exported."""
    count = 0
    for build, neighbour in [*REFUSED_BUILD, *((build, None) for build in ACCEPTED_BUILD)]:
        for absolute in (False, True):
            for exported in (False, True):
                count += 1
                name = f"build-{count}"
                value = f"{WORK / name / 'slopinux'}/{build}" if absolute else build
                result, gone, tree = run(
                    make, name, "slopinux", f"slopinux/{build}/file.o", "slopinux/build/other/keep",
                    *([f"slopinux/{neighbour}/keep"] if neighbour else []),
                    arguments=("clean", *([] if exported else [f"BUILD={value}"])),
                    env={"BUILD": value} if exported else {})
                what = f"BUILD={value!r} {'exported' if exported else 'as an argument'}"
                detail = f"status {result.returncode}: {result.stdout[-300:]}"
                if neighbour:
                    check(f"{what}: nothing is deleted", not gone, ", ".join(map(str, gone)))
                    check(f"{what}: make refuses it and names it", result.returncode == 2
                          and f"BUILD, {value}, has" in result.stdout, detail)
                else:
                    check(f"{what}: only that is deleted", result.returncode == 0
                          and gone == {Path("slopinux") / build / "file.o"}, detail)


def try_itself(make):
    """make -n must not run this test, which deletes its directory, and a relative BUILD must reach
    it as an absolute one."""
    marker = "slopinux/build/sub/test/checkout-path/keep"
    result, gone, tree = run(make, "itself", "slopinux", marker,
                             arguments=("-n", "BUILD=build/sub", "checkout-path-test"))
    check("make -n checkout-path-test only prints", result.returncode == 0 and not gone
          and f'BUILD="{tree}/build/sub" ' in result.stdout,
          f"status {result.returncode}: {result.stdout[-300:]}")


def try_find(make):
    """A directory that find may not open, here and in the repository of a component."""
    tools = WORK / "tools"
    tools.mkdir()
    (tools / "find").write_text(f'#!/bin/sh\n{shutil.which("find")} "$@"\n'
                                'case "$1" in *build) echo "find: Permission denied" >&2; exit 1 ;; esac\n')
    (tools / "find").chmod(0o755)
    for name, top in (("find", ROOT), ("find-component", ROOT / "scripts/component-repository")):
        result, gone, tree = run(make, name, "slopinux", "slopinux/build/obj/file.o", top=top,
                                 env={"PATH": f"{tools}:{os.environ['PATH']}"})
        check(f"{top / 'Makefile'}: build/ is deleted although find fails",
              "find: Permission denied" in result.stdout
              and gone == {Path("slopinux/build/obj/file.o")} and not (tree / "build").exists(),
              f"status {result.returncode}: {result.stdout[-300:]}")


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: checkout-path-test.py MAKE")
    shutil.rmtree(WORK, ignore_errors=True)
    for number, (path, neighbour) in enumerate(REFUSED):
        result, gone, tree = run(sys.argv[1], str(number), path, f"{path}/build/obj/file.o",
                                 f"{neighbour}/keep")
        check(f"{path!r}: nothing is deleted", not gone, ", ".join(map(str, sorted(gone))))
        check(f"{path!r}: make refuses it and names it",
              result.returncode == 2 and f"the path of the checkout, {tree}, has" in result.stdout,
              f"status {result.returncode}: {result.stdout[-300:]}")
    for number, path in enumerate(ACCEPTED, len(REFUSED)):
        result, gone, tree = run(sys.argv[1], str(number), path, f"{path}/build/obj/file.o")
        check(f"{path!r}: build/ is deleted, and nothing else", result.returncode == 0
              and gone == {Path(path) / "build/obj/file.o"} and not (tree / "build").exists(),
              f"status {result.returncode}: {result.stdout[-300:]}")
    try_builds(sys.argv[1])
    try_itself(sys.argv[1])
    try_find(sys.argv[1])
    if failures:
        print(f"checkout-path-test: FAIL ({failures} checks)", file=sys.stderr)
        return 1
    shutil.rmtree(WORK)
    print(f"checkout-path-test: PASS ({len(REFUSED)} paths and {len(REFUSED_BUILD)} values of BUILD "
          f"refused, {len(ACCEPTED)} and {len(ACCEPTED_BUILD)} accepted, 2 cleaned although find "
          "fails)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
