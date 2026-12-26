#!/usr/bin/env python3
"""Build the reproducible QEMU-only SPAM repository integration image (D-114), or
with the argument `publish` the repository publishing image (D-116), or with `http`
the HTTP repository image (D-118: also /bin/slopnet and the network modules of
the directory KMODS names, in /lib/modules with their load-order, D-071), or with
`https` the HTTPS repository image (D-120: the same, with its own selftest; no
certificate is in it)."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
if not build.is_relative_to(root / "build"):
    raise SystemExit("BUILD must be inside the repository's build directory")
suite = sys.argv[1] if sys.argv[1:] in (["publish"], ["http"], ["https"]) else "repo"
network = suite in ("http", "https")
work = build / f"rootfs-spam-{suite}"
if work.exists():
    shutil.rmtree(work)
for name in ["bin", "dev"]:
    (work / name).mkdir(parents=True, mode=0o755)
programs = [(f"spam-{suite}-selftest", "init"), ("spam", "bin/spam")]
programs += [("slopnet", "bin/slopnet")] if network else [("slophello", "bin/slophello")]
for name, destination in programs:
    shutil.copyfile(build / "bin" / name, work / destination)
    (work / destination).chmod(0o755)
if network:
    kmods = Path(os.environ["KMODS"])
    modules = work / "lib/modules"
    modules.mkdir(parents=True, mode=0o755)
    (work / "lib").chmod(0o755)
    order = (kmods / "load-order").read_text().split()
    for name in ["load-order", *order]:
        shutil.copyfile(kmods / name, modules / name)
        (modules / name).chmod(0o644)
subprocess.run([sys.executable, os.environ.get("MKCPIO", root / "scripts/mkcpio.py"), work,
                build / f"spam-{suite}-initramfs.cpio", "--device", "dev/console:0600:5:1"], check=True)
