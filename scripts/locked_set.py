#!/usr/bin/env python3
"""Write the locks of several images, or build these images, and replace the files of before
only as one set (D-250): afterwards all files are new, or all are as they were.

locked_set.py write DIR IMAGE... -- ARGUMENTS
  Write DIR/IMAGE.lock for each image. DIR must be in this repository.
locked_set.py build --locks LOCKS DIR IMAGE... -- ARGUMENTS
  Build each image from LOCKS/IMAGE.lock into DIR, which must be below build/.

Runs at the same time replace their sets one after the other, and none reads locks of which only
some are replaced. Locks that do not agree with each other, or no longer with the checkout, replace
nothing.

ARGUMENTS are those of locked_image.py from REPOSITORY on, without --out. It runs once for each
image and writes to a new directory below build/. Every file it leaves there belongs to the set.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import file_set
import locked_image

ROOT = locked_image.ROOT


def refuse(message):
    sys.exit(f"locked_set: {message}")


def copy_locks(locks, images, copies):
    """All locks as they are at one moment, so that the images are of one set too."""
    copies.mkdir()
    with file_set.alone():
        for name in (f"{image}.lock" for image in images):
            try:
                shutil.copyfile(locks / name, copies / name)
            except OSError as error:
                refuse(f"cannot read the lock {locks / name}: {error.strerror or error}")


def make(command, image, lock, arguments, note=""):
    program = [sys.executable, ROOT / "scripts/locked_image.py", command, image, lock, *arguments]
    with subprocess.Popen(program) as process:
        try:
            status = process.wait()
        except BaseException:
            process.terminate()  # it removes its own directory
            raise
    if status:
        refuse(f"nothing was replaced, because the command for {image} failed{note}")


def check_locks(new, images):
    """The locks were written one after the other, and in the meantime anything may have changed.
    What several of them name must be the same in all, and the tools and the files of the checkout
    must be as they are now: otherwise not all images could be built from this set."""
    first = {}
    for image in images:
        for key, value in locked_image.read(new / f"{image}.lock", image).items():
            other, there = first.setdefault(key, (image, value))
            if value != there and not key.startswith("places "):  # each is for one image's programs
                refuse(f"nothing was replaced, because {key} changed in the meantime: {there} for "
                       f"{other}, {value} for {image}")
    for image in images:
        make("check", image, new / f"{image}.lock", [])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("write", "build"):
        command = commands.add_parser(name)
        if name == "build":
            command.add_argument("--locks", type=Path, required=True)
        command.add_argument("out", type=Path, metavar="DIR")
        command.add_argument("images", nargs="+", choices=locked_image.IMAGES, metavar="IMAGE")
    end = sys.argv.index("--") if "--" in sys.argv else len(sys.argv)
    options, arguments = parser.parse_args(sys.argv[1:end]), sys.argv[end + 1:]

    # Before anything is made or removed.
    out, build = options.out.resolve(), options.command == "build"
    allowed = ROOT / "build" if build else ROOT
    if allowed not in out.parents:
        refuse(f"the files must go below {allowed}, not to {out}")
    file_set.check(out, [locked_image.IMAGES[image].file if build else f"{image}.lock"
                for image in options.images])

    locked_image.end_on_signals()
    (ROOT / "build").mkdir(exist_ok=True)
    stage = Path(tempfile.mkdtemp(dir=ROOT / "build", prefix="locked-set-"))
    try:
        new, copies = stage / "new", stage / "locks"
        new.mkdir()
        locks = build and options.locks.resolve()
        if build:
            copy_locks(locks, options.images, copies)
        for image in options.images:
            if build:
                make("build", image, copies / f"{image}.lock", [*arguments, "--out", new],
                     f"; its lock is a copy of {locks / image}.lock")
            else:
                make("write", image, new / f"{image}.lock", arguments)
        with file_set.alone():
            if not build:
                check_locks(new, options.images)
            file_set.publish(sorted(new.iterdir()), out, stage / "old")
    finally:
        shutil.rmtree(stage, ignore_errors=True)


if __name__ == "__main__":
    main()
