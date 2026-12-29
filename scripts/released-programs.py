#!/usr/bin/env python3
"""Fetch the programs of released packages that a lock names (D-286).

usage: released-programs.py LOCK DOWNLOADS OUT PROGRAM...
       released-programs.py --tree LOCK DOWNLOADS OUT

Each line of LOCK is like the one of the other locks: the SHA-256 and the https address of the
release.tar that a component's CI made and an owner put on the release page. The files are kept in
DOWNLOADS, and curl runs only for one that is not there with its sum.

OUT then has the programs of these packages, without directories: those that packages/base.toml names.
They must be exactly the PROGRAMs, or nothing is written. Make has other programs in OUT too, so an old file
there must not pass for one that LOCK no longer has. A file that is right already stays as it is, so make
builds only what a change affects.

--tree is for a library: LOCK has one line, and OUT, which must not exist, gets package.toml and payload/
of that release.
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


def tree(content, url, out):
    """Write the package of a release.tar to out."""
    try:
        with tarfile.open(fileobj=io.BytesIO(content), mode="r:") as archive:
            found = {member.name.removeprefix("release/tree/"): archive.extractfile(member).read()
                     for member in archive if member.isfile() and member.name.startswith("release/tree/")}
    except tarfile.TarError as error:
        refuse(f"{url} is not the release of a package: {error}")
    if "package.toml" not in found:
        refuse(f"{url} has no file package.toml")
    if os.path.lexists(out):
        refuse(f"{out} is there already")
    for name, content in found.items():
        release.write(out / release.plain(name), content, 0o755 if name.startswith("payload/bin/") else 0o644)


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
    arguments = sys.argv[1:]
    whole = arguments[:1] == ["--tree"]
    if len(arguments) != 4 if whole else len(arguments) < 4:
        sys.exit(__doc__.split("\n\n")[1])
    path, downloads, out = map(Path, arguments[whole:whole + 3])
    wanted = set(arguments[3:])
    os.umask(0o022)
    try:
        lines = path.read_bytes().splitlines()
    except OSError as error:
        refuse(f"{path}: {error.strerror}")
    pins = [release.PIN.fullmatch(line) for line in lines]
    if not pins or None in pins:
        refuse(f"{path} must have one line with a SHA-256 and an https address for each release")
    if whole:
        if len(pins) != 1:
            refuse(f"{path} has more than one release")
        digest, url = (part.decode() for part in pins[0].groups())
        tree(slopcc_pin.fetch(digest, url, downloads), url, out)
        return
    found = {}
    for pin in pins:
        digest, url = (part.decode() for part in pin.groups())
        for name, content in programs(slopcc_pin.fetch(digest, url, downloads), url).items():
            if name in found:
                refuse(f"{path} has two releases with the program {name}")
            found[name] = content
    for names, what in ((wanted - set(found), "has no release with"),
                        (set(found) - wanted, "has a release that is not asked for, with")):
        if names:
            refuse(f"{path} {what} {', '.join(sorted(names))}")
    out.mkdir(parents=True, exist_ok=True)
    for name, content in found.items():
        write(out / name, content)


if __name__ == "__main__":
    main()
