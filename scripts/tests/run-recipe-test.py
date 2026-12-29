#!/usr/bin/env python3
"""Tests for run-recipe.py as the SDK has it (D-280), with a library `example`.

A good recipe must make exactly the files of the package, from the released source and with the
packages that package.toml names and no others. One that makes something else, needs something
else or fails must be refused. The recipes here compile nothing; component-repository-test.py makes the package
of slopcrypto with slopcc.

Environment: BUILD, whose sdk/ is tested. Everything is written below BUILD/test/run-recipe.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ["BUILD"]).resolve()
WORK = BUILD / "test/run-recipe"
MANIFEST = """[package]
name = "example"
version = "@VERSION@"

[dependencies]
build = [@NEEDS@]

[source]
file = "example-@VERSION@.tar.gz"
sha256 = "@SHA256@"

[build]
script = "./build.sh"
"""
NEEDS = '"slopcc@>=0.1.2,<0.2.0", "sloplibc"'
# Each way in which a recipe may name the two directories.
GOOD = """set -eu
tools=/deps/slopcc/bin
cd /build/src/example/..
mkdir -p "$DESTDIR/lib" "$DESTDIR/include" /build/obj
cp example/LICENSE "/build/obj/license"
cp /build/obj/license "$DESTDIR/lib/a"
cp "$tools/slopcc" "$DESTDIR/include/tool.h"
# The words -I/deps/sloplibc/include are for a compiler. This one is the shell.
for option in -I/deps/sloplibc/include; do cp "${option#-I}/stdio.h" "$DESTDIR/include/stdio.h"; done
"""
FILES = ("lib/a", "include/tool.h", "include/stdio.h")
# What is added to the good recipe, and what the message must name.
REFUSED = {
    "a file too many": (': > "$DESTDIR/lib/b"', "['lib/b']"),
    "a link to a directory": ('/bin/ln -s lib "$DESTDIR/other"', "['other']"),
    "a link to nothing": ('/bin/ln -s nothing "$DESTDIR/lib/b"', "['lib/b']"),
    "a link in the place of a file": ('rm "$DESTDIR/lib/a"\n/bin/ln -s ../include/tool.h '
                                      '"$DESTDIR/lib/a"', "['lib/a']"),
    "a pipe in the place of a file": ('rm "$DESTDIR/lib/a"\n/usr/bin/mkfifo -m 644 "$DESTDIR/lib/a"',
                                      "['lib/a']"),
    "an empty directory": ('mkdir "$DESTDIR/lib/c"', "['lib/c']"),
    "a missing file": ('rm "$DESTDIR/lib/a"', "['lib', 'lib/a']"),  # lib/ is then empty
    "an executable file": ('/bin/chmod 755 "$DESTDIR/lib/a"', "['lib/a']"),
    "a failure": ("exit 3", "status 3"),
    "a source that is not released": ("cp /build/src/example/recipe.txt /build/obj/x", "status 1"),
    "a library to link": ("cp /deps/sloplibc/lib/libsloplibc.a /build/obj/x", "status 1"),
    "a package that is not named": ("cp /deps/slopcc-bootstrap/bin/slopcc /build/obj/x", "status 1"),
    "a path inside a word": ('echo "$DESTDIR/build/x"', "in the middle of a word"),
}
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"run-recipe-test: FAIL: {what}")


def run(script, needs=NEEDS, out="build/package"):
    (WORK / "recipe/build.sh.in").write_text(script)
    (WORK / "recipe/package.toml.in").write_text(MANIFEST.replace("@NEEDS@", needs))
    result = subprocess.run(
        [sys.executable, "-B", BUILD / "sdk/run-recipe.py", "example", "0.1.0", out,
         "--sources", "LICENSE", "example/a.c", "--packages", "build/slopcc-packages",
         "--sloplibc", "include", "--files", *FILES],
        cwd=WORK, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result.returncode, result.stdout


def refused(what, result, message):
    status, output = result
    check(status and message in output and "Traceback" not in output,
          f"{what}: status {status}: {output}")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    for name, text in {
            "example/a.c": "", "example/recipe.txt": "not in RELEASE_SOURCES\n", "recipe/x": "",
            "include/stdio.h": "sloplibc's\n",
            **{f"build/slopcc-packages/packages/{package}/payload/bin/slopcc": f"{package}\n"
               for package in ("slopcc", "slopcc-bootstrap")}}.items():
        (WORK / name).parent.mkdir(parents=True, exist_ok=True)
        (WORK / name).write_text(text)
    shutil.copy(ROOT / "LICENSE", WORK)
    expected = dict(zip(FILES, ((ROOT / "LICENSE").read_text(), "slopcc\n", "sloplibc's\n")))
    for _ in range(2):  # the second time in the place of the first result
        status, output = run(GOOD)
        tree = WORK / "build/package/tree"
        check(status == 0 and {name: (tree / name).read_text() for name in FILES} == expected,
              f"the good recipe: {output}")
    for what, (added, message) in REFUSED.items():
        refused(what, run(f"{GOOD}{added}\n"), message)
    status, output = run(GOOD.replace("slopcc/bin", "slopcc-bootstrap/bin"),
                         '"slopcc-bootstrap", "sloplibc"')
    check(status == 0 and (WORK / "build/package/tree/include/tool.h").read_text()
          == "slopcc-bootstrap\n", f"the starting package: {output}")
    refused("another dependency", run(GOOD, f'{NEEDS}, "slopnet"'), "needs slopnet, which is neither")
    # What is refused as the place of the result must be there afterwards as it was.
    outside = "not below the build/"
    refused("a place outside build/", run(GOOD, out="package"), outside)
    check(not (WORK / "package").exists(), "a refused place was made")
    kept = {name: WORK / name for name in ("package", "other/package", "build/kept", "build/sub/dir")}
    for directory in kept.values():
        directory.mkdir(parents=True)
        (directory / "marker").write_text("kept\n")
    (WORK / "build/link").symlink_to("kept")
    (WORK / "build/out").symlink_to("../other")
    (WORK / "build/deep").symlink_to("sub/dir")
    (WORK / "build/file").write_text("kept\n")
    for out, message in (("package", outside), (str(WORK / "package"), outside),
                         ("build/../package", outside), ("build", outside), ("build/.", outside),
                         ("build/out/package", outside), ("build/link", "goes through a link"),
                         ("build/link/new", "goes through a link"),
                         # The first is build/package, but its text without the link is package.
                         ("build/deep/../../package", "goes through a link"),
                         ("build/deep/../dir", "goes through a link"), ("build/file", "not a directory")):
        refused(f"the place {out}", run(GOOD, out=out), message)
        check(all((path / "marker").read_text() == "kept\n" for path in kept.values())
              and (WORK / "build/link").is_symlink() and (WORK / "build/file").is_file()
              and (WORK / "build/slopcc-packages").is_dir(), f"the place {out}: something is gone")
    print(f"run-recipe-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
