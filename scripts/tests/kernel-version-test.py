#!/usr/bin/env python3
"""Unit tests for scripts/kernel-version.py (Stage 2 #7, D-010).

Builds synthetic x86 boot headers following Documentation/arch/x86/boot.rst and checks
that the version string is read correctly and that malformed headers are rejected
with an error instead of producing a wrong or garbled version.
"""

import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "kernel_version", ROOT / "scripts" / "kernel-version.py"
)
KV = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(KV)

failures = 0


def header(version=b"6.1.0-test (builder@host) #1 SMP", pointer=0x0E00,
           protocol=0x20F, magic=b"HdrS", size=0x2000, terminate=True):
    data = bytearray(size)
    data[0x202:0x206] = magic
    data[0x206:0x208] = protocol.to_bytes(2, "little")
    data[0x20E:0x210] = pointer.to_bytes(2, "little")
    start = pointer + 0x200
    # With pointer 0 there is no string; writing one at 0x200 would hide the magic.
    if version is not None and pointer != 0 and start < size:
        body = version + (b"\0" if terminate else b"")
        data[start:start + len(body)] = body[:max(0, size - start)]
    return bytes(data)


def accept(name, data, expected):
    global failures
    try:
        got = KV.kernel_version(data)
    except ValueError as e:
        failures += 1
        print(f"kernel-version-test: FAIL: {name}: rejected: {e}", file=sys.stderr)
        return
    if got == expected:
        print(f"kernel-version-test: PASS: {name}")
    else:
        failures += 1
        print(f"kernel-version-test: FAIL: {name}: expected {expected!r}, got {got!r}",
              file=sys.stderr)


def reject(name, data, not_bzimage=False):
    """Malformed headers raise ValueError; data with no header raises NotBzImage."""
    global failures
    try:
        got = KV.kernel_version(data)
    except ValueError as e:
        if isinstance(e, KV.NotBzImage) == not_bzimage:
            print(f"kernel-version-test: PASS: {name} (rejected)")
        else:
            failures += 1
            kind = "NotBzImage" if not_bzimage else "a malformed-header error"
            print(f"kernel-version-test: FAIL: {name}: expected {kind}, got "
                  f"{type(e).__name__}: {e}", file=sys.stderr)
        return
    failures += 1
    print(f"kernel-version-test: FAIL: {name}: accepted, returned {got!r}", file=sys.stderr)


accept("valid header", header(), "6.1.0-test (builder@host) #1 SMP")
accept("string ends at the last byte before NUL",
       header(version=b"x", pointer=0x2000 - 0x200 - 2), "x")
reject("too short for the header", b"\0" * 0x20F, not_bzimage=True)
reject("empty file", b"", not_bzimage=True)
reject("missing HdrS magic", header(magic=b"XXXX"), not_bzimage=True)
reject("ELF file", b"\x7fELF" + b"\0" * 0x1000, not_bzimage=True)
reject("protocol below 2.00", header(protocol=0x1FF))
reject("kernel_version pointer 0", header(pointer=0))
reject("pointer past the end of the data", header(pointer=0xFF00))
reject("no NUL terminator before the end", header(terminate=False, version=b"a" * 10,
                                                  pointer=0x2000 - 0x200 - 10))
reject("no NUL within the length limit", header(version=b"b" * 300))
reject("empty version string", header(version=b""))
reject("non-printable byte", header(version=b"6.1\x07bell"))
reject("non-ASCII byte", header(version=b"6.1\xff"))

if failures:
    print(f"kernel-version-test: FAIL ({failures} case(s))", file=sys.stderr)
    sys.exit(1)
print("kernel-version-test: PASS")
