#!/usr/bin/env python3
"""Which kernel `make run-test-sdk` boots (make run-test-sdk-kernel, D-288), only with slophello's repository.

Each case runs the real target twice: as a user starts it here, where it goes through a second make,
and in the tree with the sources.

  ordinary      the copy that the repository fetched as its SDK's kernel.lock says
  broken lock   no boot and a failure, although this repository has its own kernel
  KERNEL=FILE   FILE, and nothing is fetched: the lock is the broken one here too
  other kernel  a failure: the lock names an archive whose kernel has the same version, but is another one

The curl in the PATH is a stand-in without a network. The first run has the real one, because it
may be the first use of what the locks of this repository name.

Environment: BUILD, MAKE, SOURCE (the tree with the sources), PINNED (this repository's kernel),
SLOPCC_DOWNLOADS, and optionally QEMU_ACCEL.
"""
import gzip
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ["BUILD"]).resolve() / "test/sdk-kernel"
SOURCE = Path(os.environ["SOURCE"]).resolve()
REPOSITORY = SOURCE / "build/test/sdk-boot-only/slophello"
DOWNLOADS = Path(os.environ["SLOPCC_DOWNLOADS"]).resolve()
PINNED = Path(os.environ["PINNED"]).read_bytes()
TREES = {"here": (ROOT, os.environ["BUILD"]), "in the tree with the sources": (SOURCE, f"{SOURCE}/build")}
checks = 0


def check(ok, what, output=""):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"{output}\nsdk-kernel-test: FAIL: {what}")


def run(tree, *args, lock=None, curl=True):
    """(status, output, the kernel of the boot or None, whether something was fetched)"""
    shutil.rmtree(REPOSITORY, ignore_errors=True)
    (WORK / "fetched").unlink(missing_ok=True)
    names = ("PATH", "HOME", "TMPDIR", "RUSTUP_HOME", "CARGO_HOME", "RUSTUP_TOOLCHAIN", "QEMU_ACCEL")
    env = {name: os.environ[name] for name in names if name in os.environ}
    env |= {"SDK_BOOT_ONLY": "slophello", "SLOPCC_DOWNLOADS": str(DOWNLOADS)}
    if lock:
        env["SDK_BOOT_LOCK"] = str(lock)
    if curl:
        env["PATH"] = f"{WORK}/bin:{env['PATH']}"
    directory, build = TREES[tree]
    result = subprocess.run([os.environ["MAKE"], "--no-print-directory", "-C", directory, f"BUILD={build}",
                             "run-test-sdk", *args], env=env, text=True, errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
    reports = list((REPOSITORY / "build/reports").glob("qemu-*.txt"))
    check(len(reports) < 2, f"{len(reports)} boots, not one", result.stdout)
    kernel = reports and Path(re.search(r"^kernel: (.*)$", reports[0].read_text(), re.M)[1])
    return result.returncode, result.stdout, kernel or None, (WORK / "fetched").exists()


def other_kernel():
    """The pinned kernel with another text after its version, which the kernel does not read."""
    start = 0x200 + int.from_bytes(PINNED[0x20E:0x210], "little")
    text = PINNED[start:PINNED.index(b"\0", start)]
    changed = re.sub(rb"[0-9]$", b"X", text.replace(b" UTC", b""))
    check(changed != text and changed.split()[0] == text.split()[0], "no other kernel could be made")
    return PINNED[:start] + changed.ljust(len(text), b" ") + PINNED[start + len(text):]


def archive(kernel):
    """The pinned archive with that kernel, in DOWNLOADS. Returns (its lock, the file)."""
    sys.path.insert(0, str(ROOT / "scripts"))
    spec = importlib.util.spec_from_file_location("kernel_pin", ROOT / "scripts/kernel-pin.py")
    kernel_pin = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(kernel_pin)
    digest, _ = (ROOT / "scripts/kernel.lock").read_text().split()
    files, _ = kernel_pin.read((DOWNLOADS / digest).read_bytes())
    files[next(name for name in files if kernel_pin.KERNEL.fullmatch(name))] = kernel
    del files["SHA256SUMS"]
    files["SHA256SUMS"] = "".join(f"{hashlib.sha256(content).hexdigest()}  {name}\n"
                                  for name, content in sorted(files.items())).encode()
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w") as tar:
        for name, content in files.items():
            entry = tarfile.TarInfo(f"other/{name}")
            entry.size = len(content)
            tar.addfile(entry, io.BytesIO(content))
    content = gzip.compress(data.getvalue(), 1)
    place = DOWNLOADS / hashlib.sha256(content).hexdigest()
    place.write_bytes(content)
    lock = WORK / "other.lock"
    lock.write_text(f"{place.name} https://release.invalid/other.tar.gz\n")
    return lock, place


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    (WORK / "bin").mkdir(parents=True)
    (WORK / "bin/curl").write_text(f'#!/bin/sh\necho "$@" >"{WORK}/fetched"\nexit 6\n')
    (WORK / "bin/curl").chmod(0o755)
    broken = WORK / "broken.lock"
    broken.write_text(f"{'0' * 64} https://release.invalid/kernel.tar.gz\n")
    given = WORK / "other-vmlinuz"
    given.write_bytes(other_kernel())
    own = REPOSITORY / "build/kernel/vmlinuz"

    for number, tree in enumerate(TREES):
        status, output, kernel, _ = run(tree, curl=number > 0)
        check(status == 0 and kernel == own, f"{tree}: an ordinary run booted {kernel}", output)
        check(own.read_bytes() == PINNED, f"{tree}: the repository has another kernel", output)

        status, output, kernel, fetched = run(tree, lock=broken)
        check(status != 0 and kernel is None and fetched and "curl failed" in output,
              f"{tree}: with a broken lock in the SDK: status {status}, booted {kernel}", output)

        status, output, kernel, fetched = run(tree, f"KERNEL={given}", lock=broken)
        check(status == 0 and kernel == given and not fetched and not own.exists(),
              f"{tree}: with KERNEL={given}: status {status}, booted {kernel}, fetched: {fetched}", output)

    lock, place = archive(given.read_bytes())
    try:
        for tree in TREES:
            status, output, kernel, _ = run(tree, lock=lock)
            check(status != 0 and kernel == own and "is not the kernel that scripts/kernel.lock pins" in output,
                  f"{tree}: another kernel with the same version: status {status}, booted {kernel}", output)
    finally:
        place.unlink()
    print(f"sdk-kernel-test: PASS ({checks} checks, the pinned, a given and another kernel)")


if __name__ == "__main__":
    main()
