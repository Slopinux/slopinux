#!/usr/bin/env python3
"""Build a network test image of slopnet (Stage 9 #7) from the SDK's test image (D-240).

usage: make-slopnet-initramfs.py BASE SLOPNET KMODS UNITS ARCHIVE OVERLAY...

BASE is the initramfs of make-sdk-image.py, the same in the Slopinux repository and in
slopnet's own (slopnet-001). SLOPNET replaces its /bin/slopnet, and the directory UNITS its
units. The modules and the load-order in the directory KMODS, written by kernel-module.py, go
to /lib/modules (D-071). The files of each directory OVERLAY are copied over the root; later
ones win. MKCPIO names mkcpio.py (default scripts/mkcpio.py).
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def fill(tree, slopnet, kmods, units, overlays):
    services = tree / "etc/slop/services"
    # The units of the base would run its own test and power off.
    services.rename(tree.parent / "unused")
    shutil.copytree(units, services, symlinks=True)
    modules = tree / "lib/modules"
    modules.mkdir(parents=True)
    for name in ["load-order", *(kmods / "load-order").read_text().split()]:
        shutil.copy(kmods / name, modules / name)
    for overlay in overlays:
        shutil.copytree(overlay, tree, dirs_exist_ok=True)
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
        sys.exit("make-slopnet-initramfs: the archive must be below the repository's build/")
    mkcpio = [sys.executable, os.environ.get("MKCPIO", ROOT / "scripts/mkcpio.py")]
    with tempfile.TemporaryDirectory(prefix="slopnet-image-", dir=archive.parent) as work:
        tree = Path(work, "root")
        subprocess.run([*mkcpio, "--extract", base, tree], check=True)
        fill(tree, slopnet, kmods, units, overlays)
        subprocess.run([*mkcpio, tree, archive, "--device", "dev/console:600:5:1"], check=True)


if __name__ == "__main__":
    main()
