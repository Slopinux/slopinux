#!/usr/bin/env python3
"""Build the reproducible QEMU-only SPAM core integration image."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
if not build.is_relative_to(root / "build"):
    raise SystemExit("BUILD must be inside the repository's build directory")
work = build / "rootfs-spam-core"
if work.exists():
    shutil.rmtree(work)
for name in ["bin", "dev"]:
    (work / name).mkdir(parents=True, mode=0o755)
for name, destination in [("spam-core-selftest", "init"), ("spam", "bin/spam"), ("slophello", "bin/slophello"),
                          ("slopsh", "bin/slopsh")]:
    shutil.copyfile(build / "bin" / name, work / destination)
    (work / destination).chmod(0o755)
subprocess.run([sys.executable, os.environ.get("MKCPIO", root / "scripts/mkcpio.py"), work,
                build / "spam-core-initramfs.cpio", "--device", "dev/console:0600:5:1"], check=True)
