#!/usr/bin/env python3
"""Check make run's actual QEMU arguments without booting a guest."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", "build")).resolve()
work = build / "test"
work.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="run-network-", dir=work) as tmp:
    tmp = Path(tmp)
    kernel = tmp / "kernel"
    image = tmp / "image.cpio"
    kernel.touch()
    image.touch()
    fake = tmp / "qemu-system-x86_64"
    fake.write_text('#!/bin/sh\nprintf "%s\\n" "$@" >"$FAKE_QEMU_ARGS"\n')
    fake.chmod(0o755)
    for target in ("run", "run-slopsh"):
        argsfile = tmp / "args"
        env = dict(os.environ, PATH=f"{tmp}:{os.environ['PATH']}",
                   QEMU_ACCEL="tcg", FAKE_QEMU_ARGS=str(argsfile))
        result = subprocess.run([os.environ.get("MAKE", "make"), "--no-print-directory",
            "-o", str(image), target, f"BUILD={build}", f"KERNEL={kernel}",
            f"RUN_INITRAMFS={image}"], cwd=root, env=env, capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr
        args = argsfile.read_text().splitlines()
        assert args[args.index("-initrd") + 1] == str(image), args
        assert args[args.index("-nic") + 1] == "user,model=virtio-net-pci", args
        assert not any("hostfwd" in arg for arg in args), args
print("run-network-test: PASS (run and run-slopsh use user networking)")
