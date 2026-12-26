"""Replace several files, and a directory, as one set (D-250): afterwards all are new, or all are
as they were.

For what belongs together, as an image, its report and the tree it was made from do (D-251)."""
import contextlib
import fcntl
import os
from pathlib import Path
import signal
import sys

ROOT = Path(__file__).resolve().parents[1]


def refuse(message):
    sys.exit(f"file_set: {message}")


def end_on_signals():
    """Ctrl-C, SIGTERM and SIGHUP end the program like an error, so that it removes its
    directory. Those that were ignored already stay ignored."""
    signals = {number for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
               if signal.getsignal(number) != signal.SIG_IGN}

    def end(number, _):
        for other in signals:  # a second one must not stop the cleaning
            signal.signal(other, signal.SIG_IGN)
        sys.exit(f"{Path(sys.argv[0]).stem}: stopped by {signal.Signals(number).name}")

    for number in signals:
        signal.signal(number, end)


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
            print("file_set: waiting for another run that replaces or reads files",
                  file=sys.stderr, flush=True)
            fcntl.flock(directory, fcntl.LOCK_EX)
        yield
    finally:
        os.close(directory)


def check(out, names, tree=None):
    """Only regular files may be replaced, and only in a directory. `tree` may only be a directory
    that is replaced, or nothing yet."""
    for directory in (out, tree) if tree else (out,):
        there = next(path for path in (directory, *directory.parents) if os.path.lexists(path))
        if not there.is_dir() or directory == tree and tree.is_symlink():
            refuse(f"{there} is not a directory; nothing was replaced")
    for path in (out / name for name in names):
        if path.is_symlink() or path.exists() and not path.is_file():
            refuse(f"{path} is not a regular file; nothing was replaced")


def restore(files, old, out, tree, made):
    """Undo what publish() did so far; returns the errors."""
    errors = []
    for file in files:
        place = out / file.name
        try:
            if (old / file.name).exists():
                os.replace(old / file.name, place)
            elif not file.exists():  # it was moved, and there was none before
                place.unlink()
        except OSError as error:
            errors.append(f"  {place}: {error.strerror}")
    if tree:
        new, place, kept = tree
        try:
            if not new.exists():  # it was moved
                os.rename(place, new)
            if kept.exists():
                os.rename(kept, place)
        except OSError as error:
            errors.append(f"  {place}: {error.strerror}; the old one is {kept}")
    for path in made:
        with contextlib.suppress(OSError):  # it was not made, or somebody else uses it
            path.rmdir()
    return errors


def publish(files, out, old, tree=None):
    """Move the files into the directory `out`, or leave it as it was. They and `old`, a
    directory that this makes, are on the same filesystem and nobody else uses them. The old files
    get a second link in `old` first, so each name always has its old or its new file. A signal
    that would end the program waits until a file is moved and then counts as a failure. If
    another run could replace the same files, call this alone().

    `tree` is (a new directory, its place), which belongs to the files and is replaced with them. A
    directory cannot be replaced in one step, so there is none for a moment. The old one is moved to
    `old`.tree, for whoever removes `old`."""
    new, place = tree or (None, None)
    check(out, [file.name for file in files], place)
    if tree:
        tree = new, place, old.with_name(f"{old.name}.tree")
    old.mkdir()
    made = [path for top in ((out, place.parent) if tree else (out,))
            for path in (top, *top.parents) if not path.exists()]
    signals = {number for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
               if signal.getsignal(number) != signal.SIG_IGN}
    mask = signal.pthread_sigmask(signal.SIG_BLOCK, signals)
    try:
        out.mkdir(parents=True, exist_ok=True)
        for file in files:
            if (out / file.name).exists():
                os.link(out / file.name, old / file.name)
        # The files come last: whoever finds a new one after `kill -9` finds its tree, too.
        if tree:
            place.parent.mkdir(parents=True, exist_ok=True)
            if place.exists():
                os.rename(place, tree[2])
            os.rename(new, place)
        for file in files:
            os.replace(file, out / file.name)
            if signal.sigpending() & signals:
                raise InterruptedError("stopped by a signal")
    except Exception as error:
        errors = restore(files, old, out, tree, made)
        if errors:
            # Nobody else has the old files now, so no directory may be removed at the end.
            print("\n".join([f"file_set: {error}", "file_set: these could not be restored; "
                             f"the old files are in {old}:", *errors]), file=sys.stderr)
            os._exit(1)
        same = f"{out} and {place} are as they were" if tree else f"{out} is as it was"
        print(f"file_set: {error}; {same}", file=sys.stderr)
        sys.exit(1)  # after a signal, its own message follows
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, mask)
