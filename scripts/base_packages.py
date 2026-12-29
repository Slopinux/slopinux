#!/usr/bin/env python3
"""Write the packages of the base system, ready to be signed (D-245).

base_packages.py BIN OUT
  OUT/NAME/     package.toml and payload/, for `spam package`: one for each package of
                packages/base.toml that is not test-only, with its programs from BIN. slopbase
                has no programs and no payload/: a `spam` with spam-004 is needed to sign it
  OUT/SHA256SUMS
  OUT is below the repository's build/ and is replaced. The output depends only on the
  definitions and the programs. Nothing is signed and no key is read.

The tests of the images from packages use the functions.
"""
import os
from pathlib import Path
import shutil
import sys
import tomllib

import release

ROOT = Path(__file__).resolve().parents[1]


def load():
    """The definitions. A place is joined to the directory of a package or of a profile, so it
    must not lead out of that: an absolute one would even replace the directory (D-250)."""
    packages = tomllib.loads((ROOT / "packages/base.toml").read_text())
    for package in packages.values():
        for place in package["programs"]:
            release.plain(place)
    return packages


EVERY = load()
# Those that are written from the programs of this tree.
PACKAGES = {name: package for name, package in EVERY.items() if "repository" not in package}


def manifest(name, version, description, runtime=()):
    return release.fill(ROOT / "packages/package.toml.in",
                        {"NAME": name, "VERSION": version, "DESCRIPTION": description,
                         "RUNTIME": ", ".join(f'"{package}"' for package in runtime)})


def write(tree, name, binaries, version=None):
    """The tree of a package, by default in the version of its definition. The tests also write
    packages of programs from other repositories."""
    package = EVERY[name]
    release.write_tree(tree, manifest(name, version or package["version"],
                                      package.get("description", "A program of another repository"),
                                      package.get("runtime", ())),
                       {place: release.contents(binaries / Path(place).name)
                        for place in package["programs"]}, {})


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: base_packages.py BIN OUT")
    binaries, out = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
    if ROOT / "build" not in out.parents:
        release.refuse(f"{out}: not below the repository's build/")
    if out.exists():
        shutil.rmtree(out)
    os.umask(0o022)  # the directories' modes are part of the packages
    names = [name for name, package in PACKAGES.items() if not package.get("test-only")]
    for name in names:
        write(out / name, name, binaries)
    release.write(out / "SHA256SUMS", release.sums(out).encode())
    print(f"packages: {len(names)} packages in {out}, ready for spam package")


if __name__ == "__main__":
    main()
