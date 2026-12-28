#!/usr/bin/env python3
"""Fetch and unpack the kernel release that a lock names (D-283).

usage: kernel-pin.py LOCK DOWNLOADS OUT

LOCK is scripts/kernel.lock, one line like the other locks: the SHA-256 and the https address of the
archive that the CI of Slopinux/kernel made and an owner put on the release page. The file is kept in
DOWNLOADS, and curl runs only if it is not there with that sum.

OUT then has the files of the archive without its top directory:
  lib/modules/RELEASE/   the kernel and the lists of its drivers, for MODULES_ROOT
  SHA256SUMS             the archive's own list, which must name exactly its other files
and beside them vmlinuz, a copy of the kernel under a name without its version, and pinned, which has
LOCK and the SHA-256 of every other file of OUT. An OUT without such a file was not made by this
program: nothing else in it is read, and it is never removed.

An OUT that is what its `pinned` says, with this LOCK, stays untouched. Its files are read for that:
a changed lock or file can have an old time, so make runs this program for each use of the kernel.
Of several runs at a time, the others wait for the first (file_set.py).
"""
import gzip
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import tarfile
import zlib

import file_set
import release

# slopcc-pin.py has a dash in its name, so it is loaded by path. Its fetch() is used here too.
_spec = importlib.util.spec_from_file_location("slopcc_pin", Path(__file__).with_name("slopcc-pin.py"))
slopcc_pin = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(slopcc_pin)

KERNEL = re.compile(r"lib/modules/[^/]+/vmlinuz")


def refuse(message):
    sys.exit(f"kernel-pin: {message}")


slopcc_pin.refuse = refuse


def read(content):
    """{name: bytes} of an archive with one top directory, whose SHA256SUMS names its other files."""
    files, tops = {}, set()
    try:
        with tarfile.open(fileobj=io.BytesIO(gzip.decompress(content)), mode="r:") as tar:
            for member in tar:
                top, _, name = member.name.partition("/")
                tops.add(top)
                if member.isdir():
                    continue
                if not member.isfile() or not name or name in files:
                    refuse(f"the archive has the entry {member.name}")
                files[release.plain(name)] = tar.extractfile(member).read()
    except (OSError, EOFError, zlib.error, tarfile.TarError) as error:
        refuse(f"the archive cannot be read: {error}")
    if len(tops) != 1:
        refuse(f"the archive has {len(tops)} top directories, not 1")
    expected = slopcc_pin.listed(files, "SHA256SUMS")
    for name in sorted((files.keys() | expected.keys()) - {"SHA256SUMS"}):
        if name not in files or name not in expected or \
                expected[name] != hashlib.sha256(files[name]).hexdigest():
            refuse(f"{name} in the archive is not what its SHA256SUMS says")
    kernels = [name for name in files if KERNEL.fullmatch(name)]
    if len(kernels) != 1:
        refuse(f"the archive has {len(kernels)} kernels, not 1")
    for name in ("vmlinuz", "pinned"):
        if name in files:
            refuse(f"the archive has the entry {name}")
    return files, files[kernels[0]]


def marker(lock, files):
    """The content of `pinned`."""
    return lock + "".join(f"{hashlib.sha256(files[name]).hexdigest()}  {name}\n"
                          for name in sorted(files)).encode()


def ours(out):
    """Whether this program made the directory: `pinned` begins with a lock."""
    pinned = out / "pinned"
    if out.is_symlink() or pinned.is_symlink() or not pinned.is_file():
        return False
    return release.PIN.fullmatch(pinned.read_bytes().partition(b"\n")[0] + b"\n") is not None


def unchanged(out, lock):
    """Whether a directory of ours is what `pinned` says. Links and special files are not opened."""
    files = {}
    try:
        for path in out.rglob("*"):
            mode = path.lstat().st_mode
            if stat.S_ISREG(mode):
                files[str(path.relative_to(out))] = path.read_bytes()
            elif not stat.S_ISDIR(mode):
                return False
    except OSError:
        return False
    return files.pop("pinned", None) == marker(lock, files)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.split("\n\n")[1])
    path, downloads, out = map(Path, sys.argv[1:])
    os.umask(0o022)
    try:
        lock = path.read_bytes()
    except OSError as error:
        refuse(f"{path}: {error.strerror}")
    pin = release.PIN.fullmatch(lock)
    if not pin:
        refuse(f"{path} is not one line with a SHA-256 and an https address")
    lock = lock.rstrip(b"\n") + b"\n"  # it may lack the line end, which `pinned` needs
    with file_set.alone():
        if not (ours(out) and unchanged(out, lock)):
            replace(out, lock, pin, downloads)


def replace(out, lock, pin, downloads):
    digest, url = (part.decode() for part in pin.groups())
    files, kernel = read(slopcc_pin.fetch(digest, url, downloads))
    count = len(files)
    files["vmlinuz"] = kernel

    # Written beside its place first, so that a stopped run leaves no part of it there. `pinned` is
    # the first file, so a part has it too.
    new = out.with_name(f"{out.name}.new")
    old = [place for place in (new, out) if os.path.lexists(place)]
    for place in old:
        if not ours(place):
            refuse(f"{place} is there, but was not made by this program: move it or delete it")
    for place in old:
        for path in place.iterdir():  # `pinned` last, so that a stopped run leaves one of ours
            if path.is_dir() and not path.is_symlink():
                shutil.rmtree(path)
            elif path.name != "pinned":
                path.unlink()
        shutil.rmtree(place)
    release.write(new / "pinned", marker(lock, files))
    for name, content in files.items():
        release.write(new / name, content)
    new.rename(out)
    print(f"kernel-pin: {count} files of {url} in {out}")


if __name__ == "__main__":
    main()
