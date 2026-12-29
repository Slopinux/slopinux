#!/usr/bin/env python3
"""The installer with the packages of this tree, signed with keys that are made for it (make iso).

tree_installer.py OUT
  Write slopinux.iso and its two reports to OUT, below build/. The keys are thrown away. So a system
  that this ISO installs never gets an update from the official `core`: it is only for a virtual
  machine. The ISO can install for 30 days (D-284).

Environment: BUILD, KERNEL, and PROGRAMS, a directory with the released `spam`, `slopdisk` and
`slopinstall` (D-286). Any other program of the images that is there is taken too, the rest from BUILD/bin.

medium-test.py and locked-image-test.py use the functions.
"""
import os
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile

sys.path.insert(1, str(Path(__file__).resolve().parents[1]))
import base_packages
from package_repository import ROOT, Repository, run

DISK = base_packages.PACKAGES["slopbase"]["runtime"]  # the packages of an installed system
NAMES = ("slopinstall", "slopdisk", "slopbase", *DISK)


def binaries(out, build, programs):
    """A new directory with every program of these packages."""
    out.mkdir()
    for name in (Path(place).name for package in NAMES
                 for place in base_packages.EVERY[package]["programs"]):
        own = programs / name
        shutil.copy(own if own.exists() else build / "bin" / name, out / name)
    return out


def trees(directory, programs, version, names=NAMES):
    """Write the packages, ready to be signed; returns their directories."""
    made = [directory / f"{name}-{version}" for name in names]
    for tree, name in zip(made, names, strict=True):
        base_packages.write(tree, name, programs, version)
    return made


def metadata(repository, file):
    """What `admin.py medium` of Slopinux/spam-tools writes."""
    with tarfile.open(file, "x", format=tarfile.USTAR_FORMAT) as archive:
        for path in sorted(repository.path.rglob("*.json")):
            archive.add(path, path.relative_to(repository.path))
    return file


def locked(command, lock, repository, *more, **options):
    """Run locked_image.py for the installer."""
    build = Path(os.environ["BUILD"]).resolve()
    arguments = [sys.executable, "-B", ROOT / "scripts/locked_image.py", command, "installer", lock,
                 repository.path, "--spam", repository.program, "--kernel", os.environ["KERNEL"],
                 "--loader", build / "slopboot/BOOTX64.EFI"]
    if command == "write":
        arguments += ["--name", "core", "--root-sha256", repository.fingerprint]
    return run([*arguments, *more], repository.scratch, **options)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: tree_installer.py OUT")
    build, programs = Path(os.environ["BUILD"]).resolve(), Path(os.environ["PROGRAMS"]).resolve()
    out = Path(sys.argv[1]).resolve()
    os.umask(0o022)
    with tempfile.TemporaryDirectory(dir=build, prefix="tree-installer-") as directory:
        scratch = Path(directory)
        repository = Repository(scratch, programs / "spam", "core")
        repository.publish(*trees(scratch / "trees", binaries(scratch / "bin", build, programs), "0.0.0"))
        file = metadata(repository, scratch / "medium.tar")
        locked("write", scratch / "installer.lock", repository, "--metadata", file)
        locked("build", scratch / "installer.lock", repository, "--metadata", file, "--out", out)
    print(f"tree_installer: {out / 'slopinux.iso'} installs for 30 days, only in a virtual machine")


if __name__ == "__main__":
    main()
