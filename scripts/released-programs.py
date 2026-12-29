#!/usr/bin/env python3
"""Fetch the programs of released packages that a lock names (D-286).

usage: released-programs.py LOCK DOWNLOADS OUT

Each line of LOCK is like the one of the other locks: the SHA-256 and the https address of the
release.tar that a component's CI made and an owner put on the release page. The files are kept in
DOWNLOADS, and curl runs only for one that is not there with its sum.

OUT then has the programs of these packages, without directories: those that packages/base.toml names.
Anything else in OUT stops the program, because a test that is given OUT would use it. OUT is written
again each time, but a file that is right already stays.
"""
import importlib.util
import io
import os
from pathlib import Path
import stat
import sys
import tarfile
import tempfile
import tomllib

import base_packages
import release

# slopcc-pin.py has a dash in its name, so it is loaded by path. Its fetch() is used here too.
_spec = importlib.util.spec_from_file_location("slopcc_pin", Path(__file__).with_name("slopcc-pin.py"))
slopcc_pin = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(slopcc_pin)


def refuse(message):
    sys.exit(f"released-programs: {message}")


slopcc_pin.refuse = refuse


def programs(content, url):
    """{name: bytes} of the programs in a release.tar. Its SHA-256 is right, so CI made it."""
    def file(name):
        try:
            return archive.extractfile(f"release/tree/{name}").read()
        except (KeyError, AttributeError):  # not there, or a directory
            refuse(f"{url} has no file {name}")

    try:
        with tarfile.open(fileobj=io.BytesIO(content), mode="r:") as archive:
            package = tomllib.loads(file("package.toml").decode())["package"]["name"]
            if package not in base_packages.EVERY:
                refuse(f"{url} is the package {package}, which packages/base.toml does not have")
            return {Path(place).name: file(f"payload/{place}")
                    for place in base_packages.EVERY[package]["programs"]}
    except (tarfile.TarError, tomllib.TOMLDecodeError, UnicodeDecodeError, KeyError) as error:
        refuse(f"{url} is not the release of a package: {error}")


def write(path, content):
    """Several runs may write the same file at a time, so each has a part of its own."""
    if path.is_file() and not path.is_symlink() and path.read_bytes() == content \
            and stat.S_IMODE(path.stat().st_mode) == 0o755:
        return
    descriptor, part = tempfile.mkstemp(dir=path.parent.parent, prefix=f"{path.name}.")
    with os.fdopen(descriptor, "wb") as file:
        file.write(content)
    os.chmod(part, 0o755)
    os.replace(part, path)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.split("\n\n")[1])
    path, downloads, out = map(Path, sys.argv[1:])
    os.umask(0o022)
    try:
        lines = path.read_bytes().splitlines()
    except OSError as error:
        refuse(f"{path}: {error.strerror}")
    pins = [release.PIN.fullmatch(line) for line in lines]
    if not pins or None in pins:
        refuse(f"{path} must have one line with a SHA-256 and an https address for each release")
    found = {}
    for pin in pins:
        digest, url = (part.decode() for part in pin.groups())
        for name, content in programs(slopcc_pin.fetch(digest, url, downloads), url).items():
            if name in found:
                refuse(f"{path} has two releases with the program {name}")
            found[name] = content
    out.mkdir(parents=True, exist_ok=True)
    other = sorted(set(os.listdir(out)) - found.keys())
    if other:
        refuse(f"{out / other[0]} is not from {path}: delete {out} and run make again")
    for name, content in found.items():
        write(out / name, content)


if __name__ == "__main__":
    main()
