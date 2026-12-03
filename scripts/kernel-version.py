#!/usr/bin/env python3
"""Print the version string embedded in an x86 Linux bzImage.

Follows the x86 boot protocol (kernel Documentation/arch/x86/boot.rst): the setup
header has the magic "HdrS" at offset 0x202 and, from protocol 2.00, a 16-bit
little-endian kernel_version field at 0x20E. The NUL-terminated version string starts
at kernel_version + 0x200. The image is treated as untrusted input: every offset is
bounds-checked and the string must be printable ASCII.

Exit status: 0 and the version on stdout; otherwise a reason on stderr and
  1  the file is a bzImage (it has the HdrS magic) but its header is malformed;
  2  the file cannot be read or is not a bzImage (for example an ELF vmlinux, which
     QEMU can still boot, or a root-only /boot/vmlinuz-* on some distributions).
Used by run-qemu.sh to record which kernel a QEMU report belongs to (D-010).
"""

from __future__ import annotations  # list[str] annotations on Python 3.8

import sys

HDRS_OFFSET = 0x202
VERSION_PROTOCOL_OFFSET = 0x206
KERNEL_VERSION_OFFSET = 0x20E
SETUP_BASE = 0x200
MAX_VERSION_LEN = 256
HEADER_BYTES = 0x8000  # the setup code is at most 32 KiB; enough for the string


class NotBzImage(ValueError):
    """The data has no x86 boot header at all (as opposed to a malformed one)."""


def kernel_version(data: bytes) -> str:
    if len(data) < KERNEL_VERSION_OFFSET + 2:
        raise NotBzImage("file too short for an x86 boot header (not a bzImage)")
    if data[HDRS_OFFSET:HDRS_OFFSET + 4] != b"HdrS":
        raise NotBzImage("no 'HdrS' boot header magic (not a bzImage)")
    protocol = int.from_bytes(data[VERSION_PROTOCOL_OFFSET:VERSION_PROTOCOL_OFFSET + 2],
                              "little")
    if protocol < 0x200:
        raise ValueError(f"boot protocol {protocol:#x} has no kernel_version field")
    pointer = int.from_bytes(data[KERNEL_VERSION_OFFSET:KERNEL_VERSION_OFFSET + 2],
                             "little")
    if pointer == 0:
        raise ValueError("kernel_version field is 0")
    start = pointer + SETUP_BASE
    if start >= len(data):
        raise ValueError("kernel_version points past the data read (the end of the "
                         f"file or the first {HEADER_BYTES // 1024} KiB setup area)")
    end = data.find(b"\0", start, start + MAX_VERSION_LEN)
    if end < 0:
        raise ValueError("version string is not NUL-terminated within "
                         f"{MAX_VERSION_LEN} bytes")
    raw = data[start:end]
    if not raw or any(b < 0x20 or b > 0x7E for b in raw):
        raise ValueError("version string is empty or not printable ASCII")
    return raw.decode("ascii")


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("usage: kernel-version.py <bzImage>", file=sys.stderr)
        return 1
    try:
        with open(argv[1], "rb") as f:
            data = f.read(HEADER_BYTES)
        print(kernel_version(data))
    except (OSError, NotBzImage) as e:
        print(f"kernel-version: {argv[1]}: {e}", file=sys.stderr)
        return 2
    except ValueError as e:
        print(f"kernel-version: {argv[1]}: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
