#!/usr/bin/env python3
"""Build a network test image of slopnet (Stage 9 #7) from the SDK's test image (D-240).

usage: make-slopnet-initramfs.py BASE SLOPNET KMODS UNITS ARCHIVE OVERLAY...

BASE is the initramfs of make-sdk-image.py, the same in the Slopinux repository and in
slopnet's own (slopnet-001). SLOPNET replaces its /bin/slopnet, and the directory UNITS its
units. The modules and the load-order in the directory KMODS, written by kernel-module.py, go
to /lib/modules (D-071). The files of each directory OVERLAY are copied over the root; later
ones win. An overlay is in this repository and has only directories and regular files: a link
could bring a file of the host into the image. MKCPIO names mkcpio.py (default
scripts/mkcpio.py). If an input is refused, an ARCHIVE that is there stays as it is.
"""
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MODULE = re.compile(r"\w[\w-]*\.ko", re.ASCII)  # the file name of a kernel module


def refuse(message):
    sys.exit(f"make-slopnet-initramfs: {message}")


def modules_of(kmods):
    """The names in load-order, one in each line. There are none if the drivers are built in."""
    order = kmods / "load-order"
    if not order.is_file():
        refuse(f"missing {order}")
    names = order.read_text().splitlines()
    for name in names:
        if not MODULE.fullmatch(name):
            refuse(f"bad load-order entry: {name!r}")
        if not (kmods / name).is_file():
            refuse(f"missing {kmods / name}")
    return names


def check_overlay(overlay):
    if ROOT not in overlay.resolve().parents:
        refuse(f"overlay must be inside {ROOT}: {overlay}")
    if not overlay.is_dir():
        refuse(f"missing overlay directory: {overlay}")

    def failed(error):
        refuse(f"cannot read {error.filename}: {error.strerror}")

    for directory, directories, files in os.walk(overlay, onerror=failed):
        for path in (Path(directory, name) for name in directories + files):
            mode = path.lstat().st_mode
            if not stat.S_ISDIR(mode) and not stat.S_ISREG(mode):
                refuse(f"overlay entry is not a regular file or directory: {path}")


def fill(tree, slopnet, kmods, names, units, overlays):
    services = tree / "etc/slop/services"
    # The units of the base would run its own test and power off.
    services.rename(tree.parent / "unused")
    shutil.copytree(units, services, symlinks=True)
    modules = tree / "lib/modules"
    modules.mkdir(parents=True)
    for name in ["load-order", *names]:
        shutil.copy(kmods / name, modules / name)
    for overlay in overlays:
        # As a link, should one have come in after the check: never what it points to.
        shutil.copytree(overlay, tree, symlinks=True, dirs_exist_ok=True)
    shutil.copy(slopnet, tree / "bin/slopnet")
    # Not the modes of this checkout, which depend on the umask.
    for path in [tree, *tree.rglob("*")]:
        if not path.is_symlink():
            path.chmod(0o755 if path.is_dir() or path.stat().st_mode & 0o100 else 0o644)
    (tree / "tmp").chmod(0o1777)
    (tree / "root").chmod(0o700)


def main():
    if len(sys.argv) < 7:
        sys.exit("usage: make-slopnet-initramfs.py BASE SLOPNET KMODS UNITS ARCHIVE OVERLAY...")
    base, slopnet, kmods, units, archive, *overlays = map(Path, sys.argv[1:])
    archive = archive.resolve()
    if ROOT / "build" not in archive.parents:
        refuse("the archive must be below the repository's build/")
    names = modules_of(kmods)
    for overlay in overlays:
        check_overlay(overlay)
    mkcpio = [sys.executable, os.environ.get("MKCPIO", ROOT / "scripts/mkcpio.py")]
    with tempfile.TemporaryDirectory(prefix="slopnet-image-", dir=archive.parent) as work:
        tree = Path(work, "root")
        subprocess.run([*mkcpio, "--extract", base, tree], check=True)
        fill(tree, slopnet, kmods, names, units, overlays)
        subprocess.run([*mkcpio, tree, archive, "--device", "dev/console:600:5:1"], check=True)


if __name__ == "__main__":
    main()
