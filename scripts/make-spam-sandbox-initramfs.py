#!/usr/bin/env python3
"""Build the reproducible QEMU-only image of the SPAM build sandbox suite (D-112).

/init is spam-sandbox-selftest; /bin holds the real slopsh and slopbox (with the
command links the suite uses) and the sandbox-probe helper.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
if not build.is_relative_to(root / "build"):
    raise SystemExit("BUILD must be inside the repository's build directory")
work = build / "rootfs-spam-sandbox"
if work.exists():
    shutil.rmtree(work)
for name in ["bin", "dev"]:
    (work / name).mkdir(parents=True, mode=0o755)
for name, destination in [("spam-sandbox-selftest", "init"), ("slopsh", "bin/slopsh"),
                          ("slopbox", "bin/slopbox"), ("sandbox-probe", "bin/sandbox-probe")]:
    shutil.copyfile(build / "bin" / name, work / destination)
    (work / destination).chmod(0o755)
for command in ["cat", "chmod", "cp", "echo", "env", "kill", "ln", "ls", "mkdir", "rm", "sleep"]:
    os.symlink("slopbox", work / "bin" / command)
subprocess.run([sys.executable, os.environ.get("MKCPIO", root / "scripts/mkcpio.py"), work,
                build / "spam-sandbox-initramfs.cpio", "--device", "dev/console:0600:5:1"],
               check=True)
