#!/usr/bin/env python3
"""Build the SDK's test image (D-240): the initramfs that a component's boot tests start from.

usage: make-sdk-image.py BIN ARCHIVE PROGRAM...

The image is config/slop/sdk-image/ with the named programs of the directory BIN:
slopinit is /init, the others are in /bin, and every slopbox command is a link there.
sdk.mk appends a second archive with the component's programs and its test script /test.
"""
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    if len(sys.argv) < 4:
        sys.exit("usage: make-sdk-image.py BIN ARCHIVE PROGRAM...")
    programs, archive = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    if ROOT / "build" not in archive.parents:
        sys.exit("make-sdk-image: the archive must be below the repository's build/")
    tree = archive.with_name("rootfs-" + archive.stem)
    shutil.rmtree(tree, ignore_errors=True)
    shutil.copytree(ROOT / "config/slop/sdk-image", tree, symlinks=True)
    for name in ("dev", "proc", "run", "sys", "tmp", "root"):
        (tree / name).mkdir()
    for name in sys.argv[3:]:
        shutil.copy(programs / name, tree / ("init" if name == "slopinit" else f"bin/{name}"))
    usage = subprocess.run([tree / "bin/slopbox", "--help"], check=True, text=True,
                           capture_output=True).stdout
    for command in usage.partition("commands: ")[2].split():
        (tree / "bin" / command).symlink_to("slopbox")
    # Not the modes of this checkout, which depend on the umask.
    for path in [tree, *tree.rglob("*")]:
        if not path.is_symlink():
            path.chmod(0o755 if path.is_dir() or path.stat().st_mode & 0o100 else 0o644)
    (tree / "tmp").chmod(0o1777)
    (tree / "root").chmod(0o700)
    subprocess.run([sys.executable, ROOT / "scripts/mkcpio.py", tree, archive,
                    "--device", "dev/console:600:5:1"], check=True)


if __name__ == "__main__":
    main()
