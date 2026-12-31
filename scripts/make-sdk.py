#!/usr/bin/env python3
"""Write the SDK (D-238, D-240): what a component needs to build and test without this repository.

OUT/VERSION         the number of this SDK: raise scripts/sdk-version with the first change
                    to the SDK after an archive with the current number was published
OUT/include/        sloplibc's public headers
OUT/slopcrypto/include/  slopcrypto.h, apart from sloplibc's: a component that builds a
                    candidate of sloplibc must not find the SDK's headers of it (D-260)
OUT/lib/            start.o, libsloplibc.a and libslopcrypto.a, as the ordinary build made them
OUT/test/           only for test programs: the UBSan builds of both libraries, sloplibc with the
                    debug allocator (D-273) and slopcrypto's rsa.c with its test-only entry (D-248)
OUT/sloplibc/rust/  the source of the crate `sloplibc`, the Rust interface to that library
OUT/slopcrypto/rust/  that of the crate `slopcrypto`, for the other one (D-263)
OUT/source/sloplibc/  what libsloplibc.a and start.o are made from, and the list of the
                    objects, for slopcc, which compiles them itself (D-248)
OUT/bin/spam        the package manager SPAM (SDK_SPAM in the Makefile), which also runs on the build host
OUT/image/base.cpio the test image (make-sdk-image.py)
OUT/sdk.mk          the rules a component's Makefile includes
OUT/component.mk    the main targets of a component's own repository (D-249)
OUT/toolchain.mk    the tools, the flags, the kernel to boot and the rule for Rust programs
OUT/SHA256SUMS      the SHA-256 of every other file

and the scripts in SCRIPTS: slopcc-build.py and slopcc-record.sh build slopcc with itself (D-255),
slopcc-pin.py and run-recipe.py make a library's package with its recipe (D-280), and kernel-pin.py
fetches the kernel of the boot tests (D-288). Every file is a copy, and the output depends only on the
contents of the files and on which of them are executable.
"""
import hashlib
import os
from pathlib import Path
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ("sdk.mk", "component.mk", "toolchain.mk", "build-step.sh", "elf-audit.py",
           "analyze.sh", "ubsan-check.sh", "hostcaps.py",
           "run-qemu.sh", "qemu-accel.sh", "kernel-version.py", "kernel-module.py",
           "make-initramfs.sh", "mkcpio.py", "dnsserver.py", "release.py", "slopcc-build.py",
           "slopcc-record.sh", "slopcc-pin.py", "run-recipe.py", "kernel-pin.py", "kernel.lock",
           "file_set.py")


def main():
    if len(sys.argv) < 8:
        sys.exit("usage: make-sdk.py OUT START_O LIBSLOPLIBC_A LIBSLOPCRYPTO_A SPAM IMAGE "
                 "TEST_FILE...")
    out, start, libc, crypto, spam, image, *test = map(Path, sys.argv[1:])
    out = out.resolve()
    if ROOT / "build" not in out.parents:
        sys.exit("make-sdk: the output directory must be below the repository's build/")
    files = {"VERSION": ROOT / "scripts/sdk-version", "bin/spam": spam, "image/base.cpio": image}
    for path in (start, libc, crypto):
        files[f"lib/{path.name}"] = path
    for path in test:
        files[f"test/{path.name}"] = path
    for include, place in (("sloplibc/include", "include"),
                           ("slopcrypto/include", "slopcrypto/include")):
        for path in (ROOT / include).rglob("*.h"):
            files[f"{place}/{path.relative_to(ROOT / include)}"] = path
    for path in (*(ROOT / "sloplibc/rust").glob("*.rs"), *(ROOT / "slopcrypto/rust").glob("*.rs")):
        files[str(path.relative_to(ROOT))] = path
    sources = [p for part in ("arch", "include", "src")
               for p in (ROOT / "sloplibc" / part).rglob("*") if p.suffix in (".c", ".h", ".S")]
    for path in (*sources, ROOT / "sloplibc/objects.mk"):
        files[f"source/{path.relative_to(ROOT)}"] = path
    for name in SCRIPTS:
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
        path.chmod(0o755 if os.access(source, os.X_OK) else 0o644)
        sums += f"{hashlib.sha256(content).hexdigest()}  {name}\n"
    (out / "SHA256SUMS").write_text(sums)
    print(f"sdk: {len(files)} files in {out.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
