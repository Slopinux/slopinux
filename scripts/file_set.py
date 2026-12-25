"""Replace several files as one set (D-250): afterwards all are new, or all are as they were.

For files that belong together, as an image and its report do (D-251)."""
import contextlib
import fcntl
import os
from pathlib import Path
import signal
import sys

ROOT = Path(__file__).resolve().parents[1]


def refuse(message):
    sys.exit(f"file_set: {message}")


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


def check(out, names):
    """Only regular files may be replaced, and only in a directory."""
    if out.exists() and not out.is_dir():
        refuse(f"{out} is not a directory; nothing was replaced")
    for path in (out / name for name in names):
        if path.is_symlink() or path.exists() and not path.is_file():
            refuse(f"{path} is not a regular file; nothing was replaced")


def restore(files, old, out, made):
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
    for path in made:
        with contextlib.suppress(OSError):  # it was not made, or somebody else uses it
            path.rmdir()
    return errors


def publish(files, out, old):
    """Move the files into the directory `out`, or leave it as it was. They and `old`, a
    directory that this makes, are on the same filesystem and nobody else uses them. The old files
    get a second link in `old` first, so each name always has its old or its new file. A signal
    that would end the program waits until a file is moved and then counts as a failure. If
    another run could replace the same files, call this alone()."""
    check(out, [file.name for file in files])
    old.mkdir()
    made = [path for path in (out, *out.parents) if not path.exists()]
    signals = {number for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
               if signal.getsignal(number) != signal.SIG_IGN}
    mask = signal.pthread_sigmask(signal.SIG_BLOCK, signals)
    try:
        out.mkdir(parents=True, exist_ok=True)
        for file in files:
            if (out / file.name).exists():
                os.link(out / file.name, old / file.name)
        for file in files:
            os.replace(file, out / file.name)
            if signal.sigpending() & signals:
                raise InterruptedError("stopped by a signal")
    except Exception as error:
        errors = restore(files, old, out, made)
        if errors:
            # Nobody else has the old files now, so no directory may be removed at the end.
            print("\n".join([f"file_set: {error}", "file_set: these could not be restored; "
                             f"the old files are in {old}:", *errors]), file=sys.stderr)
            os._exit(1)
        print(f"file_set: {error}; {out} is as it was", file=sys.stderr)
        sys.exit(1)  # after a signal, its own message follows
    finally:
        signal.pthread_sigmask(signal.SIG_SETMASK, mask)
