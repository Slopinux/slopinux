#!/usr/bin/env python3
"""No package hides a command of the system (D-243).

release.py refuses to write such a package, and make-slopcc-packages.py and the packages of
the Stage 6 test use it too. Here its list BASE_COMMANDS is compared with /bin of the
images: the tree of the Stage 6 image, which make built just before, and the trees of the
disk and of Live, made here with empty programs. Then packages with a command in the wrong
place must be refused.

Environment: BUILD, TREE (of the Stage 6 image).
"""
import os
from pathlib import Path
import re
import stat
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import release
import stage10

TEST_PROGRAMS = {"stage6-journal-record", "stage6-crash-writer"}  # of the Stage 6 image


def fail(message):
    sys.exit(f"base-commands-test: FAIL: {message}")


def media_commands(live):
    with tempfile.TemporaryDirectory(dir=os.environ["BUILD"]) as directory:
        work = Path(directory)
        for name in ("bin", "kmods-gpu"):
            (work / name).mkdir()
        (work / "kmods-gpu/load-order").touch()
        for name in (*release.BASE_COMMANDS, "stage10-firstboot"):
            (work / "bin" / name).touch()
        try:
            tree = stage10.system_tree(work, work / "bin", live=live)
        except FileNotFoundError as error:
            fail(f"an image has a program that is not in BASE_COMMANDS: {error.filename}")
        return {path.name for path in (tree / "bin").iterdir()}


def refused(package, *places):
    """The message with which a package with these files is refused, or None."""
    manifest = f'[package]\nname = "{package}"\nversion = "1.0.0"\n'
    with tempfile.TemporaryDirectory(dir=os.environ["BUILD"]) as directory:
        try:
            release.write_tree(Path(directory) / "tree", manifest, dict.fromkeys(places, b""), {})
        except SystemExit as error:
            if any(Path(directory).iterdir()):
                fail(f"{places} in {package} was refused, but something was written")
            return str(error)
    return None


def main():
    commands = release.BASE_COMMANDS
    stage6 = Path(os.environ["TREE"], "bin")
    images = {"Stage 6": {path.name for path in stage6.iterdir()} - TEST_PROGRAMS,
              "the disk": media_commands(False), "Live": media_commands(True)}
    for image, names in images.items():
        if names - commands.keys():
            fail(f"/bin of {image} has {sorted(names - commands.keys())}, BASE_COMMANDS has not")
    unused = commands.keys() - set.union(*images.values())
    if unused:
        fail(f"BASE_COMMANDS has {sorted(unused)}, no image has")
    links = {path.name for path in stage6.iterdir() if path.is_symlink()}
    if any(commands[name] != "slopbox" for name in links):
        fail("a link to slopbox belongs to another package")
    for path in stage6.iterdir():
        if stat.S_IMODE(path.stat().st_mode) & 0o6000 and commands[path.name] is not None:
            fail(f"{path.name} is set-user-ID, so no package may have it in bin/")

    for package, place in (("slopuser", "bin/passwd"), ("slophello", "bin/ls"),
                           ("slophello", "bin/slopsh"), ("slopgfx", "bin/live-session")):
        message = refused(package, "bin/other", place) or ""
        if not re.search(f"{place} in the package {package} would hide .*/{place}", message):
            fail(f"{place} in the package {package}: {message or 'not refused'}")
    for package, *places in (("slopuser", "libexec/passwd", "bin/login"), ("slopsh", "bin/slopsh"),
                             ("slopcc", "bin/cc", "include/env", "share/bin/ls")):
        if refused(package, *places):
            fail(f"{places} in {package}: {refused(package, *places)}")
    print(f"base-commands-test: PASS ({len(commands)} commands in /bin of the images)")


if __name__ == "__main__":
    main()
