#!/usr/bin/env python3
"""Build the reproducible QEMU-only SPAM repository integration image (D-114), or
with the argument `publish` the repository publishing image (D-116)."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
if not build.is_relative_to(root / "build"):
    raise SystemExit("BUILD must be inside the repository's build directory")
suite = "publish" if sys.argv[1:] == ["publish"] else "repo"
work = build / f"rootfs-spam-{suite}"
if work.exists():
    shutil.rmtree(work)
for name in ["bin", "dev"]:
    (work / name).mkdir(parents=True, mode=0o755)
for name, destination in [(f"spam-{suite}-selftest", "init"), ("spam", "bin/spam"), ("slophello", "bin/slophello")]:
    shutil.copyfile(build / "bin" / name, work / destination)
    (work / destination).chmod(0o755)
subprocess.run([sys.executable, root / "scripts/mkcpio.py", work,
                build / f"spam-{suite}-initramfs.cpio", "--device", "dev/console:0600:5:1"], check=True)
