#!/usr/bin/env python3
"""Write the SDK (D-238): what a component needs to build without this repository.

OUT/include/        sloplibc's public headers and slopcrypto.h
OUT/lib/            start.o, libsloplibc.a and libslopcrypto.a, as the ordinary build made them
OUT/sloplibc/rust/  the source of the crate `sloplibc`, the Rust interface to both libraries
OUT/toolchain.mk    the tools, the flags and the rule for Rust programs
OUT/sdk.mk          the rules a component's Makefile includes
OUT/build-step.sh, OUT/elf-audit.py
OUT/SHA256SUMS      the SHA-256 of every other file

The output depends only on the contents of these files.
"""
import hashlib
import os
from pathlib import Path
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    if len(sys.argv) != 5:
        sys.exit("usage: make-sdk.py OUT START_O LIBSLOPLIBC_A LIBSLOPCRYPTO_A")
    out = Path(sys.argv[1]).resolve()
    if ROOT / "build" not in out.parents:
        sys.exit("make-sdk: the output directory must be below the repository's build/")
    files = {f"lib/{Path(name).name}": Path(name) for name in sys.argv[2:]}
    for include in (ROOT / "sloplibc/include", ROOT / "slopcrypto/include"):
        for path in include.rglob("*.h"):
            files[f"include/{path.relative_to(include)}"] = path
    for path in (ROOT / "sloplibc/rust").glob("*.rs"):
        files[f"sloplibc/rust/{path.name}"] = path
    for name in ("toolchain.mk", "sdk.mk", "build-step.sh", "elf-audit.py"):
        files[name] = ROOT / "scripts" / name

    os.umask(0o022)
    if out.exists():
        shutil.rmtree(out)
    sums = ""
    for name, source in sorted(files.items()):
        content = source.read_bytes()
        path = out / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
        path.chmod(0o755 if name in ("build-step.sh", "elf-audit.py") else 0o644)
        sums += f"{hashlib.sha256(content).hexdigest()}  {name}\n"
    (out / "SHA256SUMS").write_text(sums)
    print(f"sdk: {len(files)} files in {out.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
