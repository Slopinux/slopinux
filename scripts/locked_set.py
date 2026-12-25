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
import contextlib
import fcntl
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile

import locked_image

ROOT = locked_image.ROOT


def refuse(message):
    sys.exit(f"locked_set: {message}")


@contextlib.contextmanager
def alone():
    """Only one run in this checkout at a time replaces files or reads locks. Files are replaced
    only in the checkout, so its directory is what is locked: it is always there, whatever `make
    clean` or another run removes, and it needs no file. The lock ends with the process at the
    latest."""
    directory = os.open(ROOT, os.O_RDONLY | os.O_DIRECTORY)
    try:
        try:
            fcntl.flock(directory, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print("locked_set: waiting for another run that replaces or reads files",
                  file=sys.stderr, flush=True)
            fcntl.flock(directory, fcntl.LOCK_EX)
        yield
    finally:
        os.close(directory)


def check(out, names):
    """Only regular files may be replaced, and only in a directory."""
    if out.exists() and not out.is_dir():
        refuse(f"{out} is not a directory; nothing was replaced")
    for path in (out / name for name in names):
        if path.is_symlink() or path.exists() and not path.is_file():
            refuse(f"{path} is not a regular file; nothing was replaced")


def restore(new, old, out, names, made):
    """Undo what publish() did so far; returns the errors."""
    errors = []
    for name in names:
        try:
            if (old / name).exists():
                os.replace(old / name, out / name)
            elif not (new / name).exists():  # it was moved, and there was none before
                (out / name).unlink()
        except OSError as error:
            errors.append(f"  {out / name}: {error.strerror}")
    for path in made:
        with contextlib.suppress(OSError):  # it was not made, or somebody else uses it
            path.rmdir()
    return errors


def publish(stage, out, signals):
    """Move all files of stage/new to `out`, or leave `out` as it was; call it alone(). The old
    files get a second link in stage/old first, so each name always has its old or its new file.
    A signal waits until a file is moved and then counts as a failure."""
    new, old = stage / "new", stage / "old"
    names = sorted(path.name for path in new.iterdir())
    check(out, names)
    old.mkdir()
    made = [path for path in (out, *out.parents) if not path.exists()]
    mask = signal.pthread_sigmask(signal.SIG_BLOCK, signals)
    try:
        out.mkdir(parents=True, exist_ok=True)
        for name in names:
            if (out / name).exists():
                os.link(out / name, old / name)
        for name in names:
            os.replace(new / name, out / name)
            if signal.sigpending() & signals:
                raise InterruptedError("stopped by a signal")
    except Exception as error:
        errors = restore(new, old, out, names, made)
        if errors:
            # Nobody else has the old files now.
            print("\n".join([f"locked_set: {error}", "locked_set: these could not be restored; "
                             f"the old files are in {old}:", *errors]), file=sys.stderr)
            os._exit(1)
        print(f"locked_set: {error}; {out} is as it was", file=sys.stderr)
        sys.exit(1)  # after a signal, its own message follows
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, mask)


def copy_locks(locks, images, copies):
    """All locks as they are at one moment, so that the images are of one set too."""
    copies.mkdir()
    with alone():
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
    check(out, [locked_image.IMAGES[image].file if build else f"{image}.lock"
                for image in options.images])

    signals = locked_image.end_on_signals()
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
        with alone():
            if not build:
                check_locks(new, options.images)
            publish(stage, out, signals)
    finally:
        shutil.rmtree(stage, ignore_errors=True)


if __name__ == "__main__":
    main()
