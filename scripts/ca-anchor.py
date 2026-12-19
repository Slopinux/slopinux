#!/usr/bin/env python3
"""Copy one pinned CA certificate out of a host PEM file for the run-full image (D-193).

Usage: ca-anchor.py SHA256 SOURCE OUTPUT

SOURCE is a PEM file on the build host: a single certificate such as
/etc/ssl/certs/GTS_Root_R4.pem or a whole bundle. The certificate whose DER
encoding has the SHA-256 SHA256 (64 lowercase hex digits) is written to OUTPUT
as a plain PEM block with 64-column lines and nothing else, so the output does
not depend on the host distribution's comments or line layout. Any other
certificate in SOURCE is ignored. The host file is only a carrier: the pin, not
the host, decides what the image trusts.

Exit status: 0 on success; 1 if SOURCE cannot be read or holds no certificate
with that fingerprint; 2 on usage errors.
"""

from __future__ import annotations

import base64
import binascii
import hashlib
import os
import re
import sys
from pathlib import Path

BEGIN = "-----BEGIN CERTIFICATE-----"
END = "-----END CERTIFICATE-----"
MAX_SOURCE = 4 * 1024 * 1024  # a full system bundle is about 200 KiB


def certificates(text: str):
    """Yield the DER bytes of every well-formed PEM certificate block in text."""
    position = 0
    while True:
        start = text.find(BEGIN, position)
        if start < 0:
            return
        end = text.find(END, start + len(BEGIN))
        if end < 0:
            return
        body = "".join(text[start + len(BEGIN):end].split())
        position = end + len(END)
        try:
            yield base64.b64decode(body, validate=True)
        except (binascii.Error, ValueError):
            continue


def pem(der: bytes) -> str:
    encoded = base64.b64encode(der).decode("ascii")
    lines = [encoded[i:i + 64] for i in range(0, len(encoded), 64)]
    return BEGIN + "\n" + "\n".join(lines) + "\n" + END + "\n"


def main(argv: list[str]) -> int:
    if len(argv) != 4 or not re.fullmatch(r"[0-9a-f]{64}", argv[1]):
        print("usage: ca-anchor.py SHA256 SOURCE OUTPUT", file=sys.stderr)
        return 2
    pin, source, output = argv[1], Path(argv[2]), Path(argv[3])
    try:
        with source.open("rb") as stream:
            data = stream.read(MAX_SOURCE + 1)
    except OSError as error:
        print(f"ca-anchor: cannot read {source}: {error.strerror}; install the host's "
              "CA certificates or set FULL_CA_SOURCE to a PEM file that contains the "
              f"certificate with SHA-256 {pin}", file=sys.stderr)
        return 1
    if len(data) > MAX_SOURCE:
        print(f"ca-anchor: {source} is larger than {MAX_SOURCE} bytes", file=sys.stderr)
        return 1
    text = data.decode("ascii", "replace")
    for der in certificates(text):
        if hashlib.sha256(der).hexdigest() == pin:
            output.parent.mkdir(parents=True, exist_ok=True)
            temporary = output.with_name(output.name + f".tmp.{os.getpid()}")
            temporary.write_text(pem(der), encoding="ascii")
            temporary.chmod(0o644)
            temporary.replace(output)
            return 0
    print(f"ca-anchor: {source} holds no certificate with SHA-256 {pin}; set "
          "FULL_CA_SOURCE to a PEM file that does", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
