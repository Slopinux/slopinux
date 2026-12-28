#!/usr/bin/env python3
"""Fetch and unpack the release of slopcc that a lock names (D-278).

usage: slopcc-pin.py LOCK DOWNLOADS OUT

LOCK is slopcc-build/slopcc.lock or, in a library's repository, slopcc.release (D-280). It is one
line as in the NAME.lock of a component's repository: the SHA-256 and the https address of the
release.tar that slopcc's CI made and an owner put on the release page. The file is kept as
DOWNLOADS/slopcc-SHA256.tar, and curl runs only if it is not there with that sum.

OUT then has, for each package NAME of the release,
  packages/NAME/{package.toml,payload/}          the tree for `spam package`
  recipes/NAME/{package.toml,build.sh,sources/}  the recipe, if the package has one
and beside them slopcc.lock, a copy of LOCK, and SHA256SUMS of all these files. If OUT was made
from the same LOCK, nothing is written, and any file that is changed, new, missing or has another
mode stops the program. If LOCK is another one, OUT is made again. An OUT that has anything else
beside these four, or has some of them without slopcc.lock, was not made by this program and is never
removed.
"""
import hashlib
import io
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile

import release

PROGRAM_MODE, FILE_MODE = 0o755, 0o644


def refuse(message):
    sys.exit(f"slopcc-pin: {message}")


def mode_of(name):
    """What the mode of a file in OUT must be."""
    return PROGRAM_MODE if "/payload/bin/" in name else FILE_MODE


def fetch(digest, url, downloads):
    """The bytes of the archive, from downloads or from the network."""
    kept = downloads / f"slopcc-{digest}.tar"
    if kept.is_file():
        content = kept.read_bytes()
        if hashlib.sha256(content).hexdigest() == digest:
            return content
        print(f"slopcc-pin: {kept} does not have its SHA-256: fetching it again", file=sys.stderr)
    downloads.mkdir(parents=True, exist_ok=True)
    # Several builds may use the same directory at a time, so each has a .part of its own.
    descriptor, part = tempfile.mkstemp(prefix=f"{kept.name}.", suffix=".part", dir=downloads)
    os.close(descriptor)
    try:
        try:
            status = subprocess.run(["curl", "--fail", "--silent", "--show-error", "--location",
                                     "--retry", "3", "--proto", "=https", "--output", part, url],
                                    check=False).returncode
        except OSError as error:
            refuse(f"cannot run curl, which fetches {url}: {error.strerror}")
        if status:
            refuse(f"curl failed with status {status}: {url}")
        content = Path(part).read_bytes()
        found = hashlib.sha256(content).hexdigest()
        if found != digest:
            refuse(f"{url} has the SHA-256 {found}, not {digest}")
        os.chmod(part, FILE_MODE)
        os.replace(part, kept)
    finally:
        Path(part).unlink(missing_ok=True)
    return content


def listed(files, name):
    """{path: SHA-256} of the list `name` in the release."""
    if name not in files:
        refuse(f"the release has no {name}")
    lines = [line.partition("  ") for line in files[name].decode().splitlines()]
    return {path: digest for digest, _, path in lines}


def read(content):
    """{name in OUT: bytes} of a release.tar whose lists name exactly its files."""
    files = {}
    with tarfile.open(fileobj=io.BytesIO(content), mode="r:") as tar:
        for member in tar:
            name = member.name.removeprefix("release/")
            if member.isdir():
                continue
            if not member.isfile() or name == member.name or name in files:
                refuse(f"the release has the entry {member.name}")
            files[release.plain(name)] = tar.extractfile(member).read()

    top = listed(files, "SHA256SUMS")
    expected = {"SHA256SUMS": None, **top}
    for name in top:
        package = name.removesuffix("/SHA256SUMS")
        if package == name or "/" in package:
            refuse(f"the release's SHA256SUMS names {name}")
        expected |= {f"{package}/{path}": digest
                     for path, digest in listed(files, name).items()}
    for name in sorted(files.keys() | expected.keys()):
        if name not in files or name not in expected or \
                expected[name] not in (None, hashlib.sha256(files[name]).hexdigest()):
            refuse(f"{name} in the release is not what its SHA256SUMS says")

    out = {}
    for name in files.keys() - {"SHA256SUMS", *top}:
        package, part, path = (name.split("/", 2) + ["", ""])[:3]
        if part not in ("tree", "recipe") or not path:
            refuse(f"the release has the file {name}, which is in no package or recipe")
        out[f"{'packages' if part == 'tree' else 'recipes'}/{package}/{path}"] = files[name]
    if "packages/slopcc/package.toml" not in out:
        refuse("the release has no package slopcc")
    return out


def ours(path):
    """Whether unpack made this directory. The lock is its first file and the last that goes, so a
    stopped run leaves one that has it or is empty."""
    if path.is_symlink() or not path.is_dir():
        return False
    names = set(os.listdir(path))
    return not names or "slopcc.lock" in names and \
        names <= {"slopcc.lock", "SHA256SUMS", "packages", "recipes"}


def unpack(files, lock, out):
    """Write OUT beside its place first, so that a stopped run leaves no part of it there."""
    new = out.with_name(f"{out.name}.new")
    old = [path for path in (new, out) if os.path.lexists(path)]
    for path in old:
        if not ours(path):
            refuse(f"{path} is there, but was not made by this program: move it or delete it")
    for path in old:
        for name in ("packages", "recipes"):
            if (path / name).exists():
                shutil.rmtree(path / name)
        (path / "SHA256SUMS").unlink(missing_ok=True)
        shutil.rmtree(path)
    release.write(new / "slopcc.lock", lock)
    for name, content in files.items():
        release.write(new / name, content, mode_of(name))
    release.write(new / "SHA256SUMS", release.sums(new).encode())
    new.rename(out)


def changed(out):
    """The first file of OUT that is not as unpack wrote it, or None."""
    try:
        old = {line.partition("  ")[2]: line
               for line in (out / "SHA256SUMS").read_text().splitlines()}
    except (OSError, UnicodeDecodeError):
        return "SHA256SUMS"
    now = {line.partition("  ")[2]: line for line in release.sums(out).splitlines()}
    for name in sorted(old.keys() | now.keys()):
        if old.get(name) != now.get(name) or \
                stat.S_IMODE((out / name).stat().st_mode) != mode_of(name):
            return name
    return None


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
    if (out / "slopcc.lock").is_file() and (out / "slopcc.lock").read_bytes() == lock:
        name = changed(out)
        if name is not None:
            refuse(f"{out / name} is not what {path} pins: delete {out} and run make again")
        return
    digest, url = (part.decode() for part in pin.groups())
    files = read(fetch(digest, url, downloads))
    unpack(files, lock, out)
    print(f"slopcc-pin: {len(files)} files of {url} in {out}")


if __name__ == "__main__":
    main()
