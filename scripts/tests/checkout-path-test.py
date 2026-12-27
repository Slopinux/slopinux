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

Nor may `make clean` follow a symbolic link: build/link/ and build/link/. mean the link too, and
a directory that is reached through a link keeps its mode, however BUILD is written.

With a link and `..` in BUILD the recipes must write where make has checked (#538). Tests delete
fixed directories below build/test, so make must refuse it if it, or something directly in it, is a
link (#539). `make clean` still works then, and removes only the link. The other directories in build/
may have any name, and if make cannot look for links it must stop.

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
# The link to a directory outside the checkout, BUILD, and what `make clean` must remove. The
# component's Makefile has no BUILD: it always removes build/.
LINKS = [("build/link", "build/link", "build/link"), ("build/link", "build/link/", "build/link"),
         ("build/link", "build/link/.", "build/link"), ("build/link", "build/link/../own", "build/own"),
         ("build/link", "build/", "build"), ("build/link", "build/.", "build"),
         ("build", "build", "build"), ("build", "build/", "build"), ("build", "build/.", "build")]
# A rule that writes a file into BUILD, as the real ones do.
PROBE = ("--eval=probe: ; mkdir -p $(BUILD)/test/mkcpio && touch $(BUILD)/test/mkcpio/new", "probe")
# A link to a directory with a directory mkcpio, BUILD, and whether make refuses it.
TEST_LINKS = [("build/test", "build", True), ("build/test/mkcpio", "build", True),
              ("build/sub/test", "build/sub", True), ("build/sub/test", "build/sub/", True),
              ("build/slop-run/test", "build", True), ("build/slop-run/test/slopbox", "build", True),
              ("build/archive (old)/test", "build", True), ("build/it's/test/slopbox", "build", True),
              ("build/test/other", "build", True), ("build/test/other/link", "build", False),
              ("build/other", "build", False), ("build", "build", False)]
# Directories in build/ that hold a directory test. The shell must never read their names.
ODD_NAMES = ["archive (old)", "it's", 'a"b', "$(touch new)", "`touch new`", "a;touch new", "-delete", "*"]
failures = 0


def check(name, condition, detail=""):
    global failures
    if not condition:
        failures += 1
        print(f"checkout-path-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def files(directory):
    return {path.relative_to(directory) for path in directory.rglob("*") if path.is_file()}


def call(make, tree, *arguments, env=()):
    clear = ("BUILD", "MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")
    return subprocess.run([make, *arguments], cwd=tree, text=True, timeout=60, env={
        **{name: value for name, value in os.environ.items() if name not in clear}, **dict(env)},
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def run(make, name, path, *keep, arguments=("clean",), env=(), top=ROOT, prepare=None):
    """Run make with these files in a copy at PATH of the make files in TOP, after PREPARE(tree):
    its result, and which files are gone."""
    case = WORK / name
    tree = case / path
    for source in [top / "Makefile", *top.glob("*/*.mk")]:
        target = tree / source.relative_to(top)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(source, target)
    for file in keep:
        (case / file).parent.mkdir(parents=True, exist_ok=True)
        (case / file).write_text("data\n")
    if prepare:
        prepare(tree)
    before = files(case)
    result = call(make, tree, *arguments, env=env)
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


def try_links(make):
    """A symbolic link in BUILD to a directory of mode 0500, here and in the repository of a
    component. The mode shows a chmod to root too, whom it does not keep from deleting."""
    count = 0

    def link_to_outside(link):
        def prepare(tree):
            (tree / link).parent.mkdir(exist_ok=True)
            (tree / link).symlink_to(tree.parent / "outside")
            if link != "build":
                (tree / "build/own/protected").mkdir(parents=True)
                (tree / "build/own/protected/file.o").write_text("data\n")
                (tree / "build/own/protected").chmod(0o500)
            for directory in ("outside/sub", "outside"):
                (tree.parent / directory).chmod(0o500)
        return prepare

    def try_link(top, link, build):
        nonlocal count
        count += 1
        result, gone, tree = run(
            make, f"link-{count}", "slopinux", "outside/keep", "outside/sub/keep", "own/keep",
            arguments=("clean", f"BUILD={build}"), top=top, prepare=link_to_outside(link))
        outside = tree.parent / "outside"
        modes = [path.stat().st_mode & 0o777 for path in (outside, outside / "sub") if path.exists()]
        what = f"{top / 'Makefile'}: {link} is a link, BUILD={build}"
        detail = f"status {result.returncode}: {result.stdout[-300:]}"
        check(f"{what}: the modes outside stay", set(modes) == {0o500},
              f"{[oct(mode) for mode in modes]}, {detail}")
        # Let the next run of this test delete them.
        for path in (outside, outside / "sub", tree / "build/own/protected"):
            if path.exists():
                path.chmod(0o700)
        return result, {path for path in gone if path.parts[0] != "slopinux"}, tree, what, detail

    for top in (ROOT, ROOT / "scripts/component-repository"):
        for link, build, removed in LINKS:
            if top != ROOT:
                removed = "build"
            result, gone, tree, what, detail = try_link(top, link, build)
            check(f"{what}: nothing outside is deleted", not gone, ", ".join(map(str, gone)))
            check(f"{what}: {removed} is removed", result.returncode == 0
                  and not os.path.lexists(tree / removed), detail)
            check(f"{what}: the rest of build/ stays", removed == "build"
                  or (tree / "build").is_dir() and len(list((tree / "build").iterdir())) == 1, detail)

    # BUILD names a directory behind the link, as when build/ is on another disk. That is deleted
    # as far as its modes allow: root may, its owner may not.
    for link, build in (("build/link", "build/link/sub"), ("build", "build/sub/")):
        result, gone, tree, what, detail = try_link(ROOT, link, build)
        root = os.geteuid() == 0
        check(f"{what}: only its owner's modes protect it",
              gone == ({Path("outside/sub/keep")} if root else set())
              and (result.returncode == 0) == root and (tree / link).is_symlink(), detail)
    return count


def try_dots(make):
    """BUILD=build/link/../x: make checks build/x, and the system would go to the link's directory."""
    def prepare(tree):
        (tree / "build").mkdir()
        (tree / "build/link").symlink_to(tree.parent / "outside/sub")

    for number, exported in enumerate((False, True)):
        build = "build/link/../x"
        result, _, tree = run(
            make, f"dots-{number}", "slopinux", "outside/sub/keep", prepare=prepare,
            arguments=PROBE if exported else (*PROBE, f"BUILD={build}"),
            env={"BUILD": build} if exported else {})
        what = f"BUILD={build} {'exported' if exported else 'as an argument'}"
        found = files(tree.parent / "outside")
        check(f"{what}: nothing is written outside", found == {Path("sub/keep")},
              ", ".join(map(str, sorted(found))))
        check(f"{what}: the file is in build/x", result.returncode == 0
              and (tree / "build/x/test/mkcpio/new").is_file(),
              f"status {result.returncode}: {result.stdout[-300:]}")


def try_test_links(make):
    """A link in the place of the tests' directories, with a rule that writes and with clean."""
    for number, (link, build, refused) in enumerate(TEST_LINKS):
        def prepare(tree):
            (tree / link).parent.mkdir(parents=True, exist_ok=True)
            (tree / link).symlink_to(tree.parent / "outside")

        result, gone, tree = run(make, f"test-link-{number}", "slopinux", "outside/mkcpio/keep",
                                 arguments=(*PROBE, f"BUILD={build}"), prepare=prepare)
        what = f"{link} is a link, BUILD={build}"
        detail = f"status {result.returncode}: {result.stdout[-300:]}"
        if refused:
            check(f"{what}: make refuses it and names it", result.returncode == 2
                  and f"{tree / link} is a symbolic link" in result.stdout, detail)
            check(f"{what}: nothing outside changes", not gone
                  and files(tree.parent / "outside") == {Path("mkcpio/keep")})
        else:
            check(f"{what}: make accepts it", result.returncode == 0
                  and (tree / "build/test/mkcpio/new").is_file(), detail)
        result = call(make, tree, "clean", f"BUILD={build}")
        check(f"{what}: make clean removes the link and nothing outside", result.returncode == 0
              and not os.path.lexists(tree / link)
              and (tree.parent / "outside/mkcpio/keep").is_file(),
              f"status {result.returncode}: {result.stdout[-300:]}")


def try_odd_names(make):
    """Directories with such names and without a link: make must work, and say what it says without
    them. That is not nothing, because the copy has only the make files."""
    before, _, tree = run(make, "odd-names", "slopinux", arguments=("-s", *PROBE))
    keep = {Path(name) / "test/mkcpio/keep" for name in ODD_NAMES}
    for file in keep:
        (tree / "build" / file).parent.mkdir(parents=True)
        (tree / "build" / file).write_text("data\n")
    result = call(make, tree, "-s", *PROBE)
    check("odd names in build/: make works and says nothing about them",
          (result.returncode, result.stdout) == (0, before.stdout),
          f"status {result.returncode}: {result.stdout[-300:]}")
    check("odd names in build/: only the new file is written",
          files(tree / "build") == {Path("test/mkcpio/new"), *keep} and not (tree / "new").exists())


def try_scan(make):
    """Stand-ins for find: one that fails, and one whose directory another make deletes meanwhile."""
    for name, command, refused in (("fails", 'echo "find: Permission denied" >&2', True),
                                   ("deleted", 'rmdir "$1"', False)):
        tools = WORK / f"tools-{name}"
        tools.mkdir()
        (tools / "find").write_text(f"#!/bin/sh\n{command}\nexit 1\n")
        (tools / "find").chmod(0o755)
        result, _, tree = run(make, f"scan-{name}", "slopinux", arguments=PROBE,
                              prepare=lambda tree: (tree / "build/sub/test").mkdir(parents=True),
                              env={"PATH": f"{tools}:{os.environ['PATH']}"})
        written = (tree / "build/test/mkcpio/new").exists()
        detail = f"status {result.returncode}: {result.stdout[-300:]}"
        if refused:
            check("find fails: make stops, and shows why", result.returncode == 2 and not written
                  and "find: Permission denied" in result.stdout
                  and "cannot look for symbolic links" in result.stdout, detail)
        else:
            check("the directory is deleted meanwhile: make works",
                  result.returncode == 0 and written, detail)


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
    links = try_links(sys.argv[1])
    try_dots(sys.argv[1])
    try_test_links(sys.argv[1])
    try_odd_names(sys.argv[1])
    try_scan(sys.argv[1])
    if failures:
        print(f"checkout-path-test: FAIL ({failures} checks)", file=sys.stderr)
        return 1
    shutil.rmtree(WORK)
    print(f"checkout-path-test: PASS ({len(REFUSED)} paths and {len(REFUSED_BUILD)} values of BUILD "
          f"refused, {len(ACCEPTED)} and {len(ACCEPTED_BUILD)} accepted, 2 cleaned although find "
          f"fails, {links} with a symbolic link, 2 with one and .., {len(TEST_LINKS)} below build/, "
          f"{len(ODD_NAMES)} odd names there, 2 scans that fail)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
