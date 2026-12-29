#!/usr/bin/env python3
"""Write the packages that are made in this repository, ready to be signed (D-245, D-287).

base_packages.py OUT
  OUT/NAME/     package.toml for `spam package`: one for each package of packages/base.toml with a
                version. It has no programs and no payload/: a `spam` with spam-004 is needed to sign it
  OUT/SHA256SUMS
  OUT is below the repository's build/ and is replaced. The output depends only on the
  definitions. Nothing is signed and no key is read.

The tests of the images from packages also write the other packages, with programs of the releases.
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
# Those that are made here.
PACKAGES = {name: package for name, package in EVERY.items() if "version" in package}


def manifest(name, version, description, runtime=()):
    return release.fill(ROOT / "packages/package.toml.in",
                        {"NAME": name, "VERSION": version, "DESCRIPTION": description,
                         "RUNTIME": ", ".join(f'"{package}"' for package in runtime)})


def write(tree, name, binaries, version=None):
    """The tree of a package, by default in the version of its definition, with its programs from the
    directory `binaries`."""
    package = EVERY[name]
    release.write_tree(tree, manifest(name, version or package["version"],
                                      package.get("description", f"{name} in a test"),
                                      package.get("runtime", ())),
                       {place: release.contents(binaries / Path(place).name)
                        for place in package["programs"]}, {})


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: base_packages.py OUT")
    out = Path(sys.argv[1]).resolve()
    if ROOT / "build" not in out.parents:
        release.refuse(f"{out}: not below the repository's build/")
    if out.exists():
        shutil.rmtree(out)
    os.umask(0o022)  # the directories' modes are part of the packages
    for name in PACKAGES:
        write(out / name, name, out)
    release.write(out / "SHA256SUMS", release.sums(out).encode())
    print(f"packages: {', '.join(PACKAGES)} in {out}, ready for spam package")


if __name__ == "__main__":
    main()
