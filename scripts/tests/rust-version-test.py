#!/usr/bin/env python3
"""Exercise check-env with versioned fake Rust tools and a scratch sysroot."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", "build")).resolve()
work = build / "test"
work.mkdir(parents=True, exist_ok=True)
cases = [
    ("1.95.0", "0.1.95", False),
    ("1.96.0", "0.1.96", True),
    ("1.96.1", "0.1.96", True),
    ("1.99.1", "0.1.99", True),
    ("1.100.0", "0.1.100", True),
    ("1.100.1", "0.1.100", True),
    ("1.100.1", "0.1.1000", False),
    ("1.100.1", "0.1.100-beta", False),
    ("1.9.9", "0.1.9", False),
    ("1.96.0-beta.1", "0.1.96", False),
    ("garbage", "0.1.96", False),
    ("1.96", "0.1.96", False),
    ("1.99.1", "0.1.96", False),
    ("1.96.0", "0.1.99", False),
]
with tempfile.TemporaryDirectory(prefix="rust-version-", dir=work) as tmp:
    tmp = Path(tmp)
    lib = tmp / "lib/rustlib/x86_64-unknown-linux-gnu/lib"
    lib.mkdir(parents=True)
    for crate in ("core", "alloc", "compiler_builtins"):
        (lib / f"lib{crate}-test.rlib").touch()
    rust = tmp / "rustc"
    rust.write_text('#!/bin/sh\ncase "$1" in\n--version) echo "rustc $TEST_RUST (test)";;\n--print) echo "$TEST_SYSROOT";;\nesac\n')
    rust.chmod(0o755)
    clippy = tmp / "clippy-driver"
    clippy.write_text('#!/bin/sh\necho "clippy $TEST_CLIPPY$TEST_SUFFIX"\n')
    clippy.chmod(0o755)
    for release, lint, expected in cases:
        env = dict(os.environ, RUSTC=str(rust), CLIPPY=str(clippy),
                   RUST_VERSION="1.96.0", TEST_RUST=release, TEST_CLIPPY=lint,
                   TEST_SUFFIX="" if release == "1.100.1" else " (test)", TEST_SYSROOT=str(tmp))
        result = subprocess.run(["sh", "scripts/check-env.sh", "--no-optional"],
                                cwd=root, env=env, capture_output=True, text=True)
        assert (result.returncode == 0) == expected, (release, lint, result.stdout, result.stderr)
print(f"rust-version-test: PASS ({len(cases)} cases)")
