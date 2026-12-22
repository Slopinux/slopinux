#!/usr/bin/env python3
"""Build the opt-in QEMU guest of the native Rust compiler package (R6, D-167).

The image starts without the toolchain. /init is an original Slopinux C fixture
that installs the signed package as an ordinary user with SPAM, verifies it,
compiles and runs a std Rust program with the packaged rustc/rust-slopld, removes the
package and checks the base system. The package is under BUILD/rust-native-toolchain.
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
r6 = build / "rust-native-toolchain"
work = r6 / "rootfs-native"
if work.exists():
    shutil.rmtree(work)
for name in ("bin", "dev", "input"):
    (work / name).mkdir(parents=True, mode=0o755)

files = [
    (r6 / "native-init", "init"),
    (build / "bin/spam", "bin/spam"),
    (build / "bin/slophello", "bin/slophello"),
    (r6 / "rust-1.100.1-x86_64.slpkg", "input/rust-1.100.1-x86_64.slpkg"),
    (r6 / "keys/packages.pub", "input/packages.pub"),
    (root / "tests/rust/native-hello.rs", "input/hello.rs"),
]
for source, dest in files:
    if not source.is_file():
        sys.exit(f"make-rust-native-initramfs: missing input {source}")
    shutil.copyfile(source, work / dest)
    (work / dest).chmod(0o755 if dest == "init" or dest.startswith("bin/") else 0o644)
subprocess.run(
    [sys.executable, root / "scripts/mkcpio.py", work,
     r6 / "rust-native-initramfs.cpio", "--device", "dev/console:0600:5:1"],
    check=True,
)
