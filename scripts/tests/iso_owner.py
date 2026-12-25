"""The files of an ISO belong to root, whoever built it (#491)."""
import mmap
import re
import struct


def check(iso):
    """Read the owners from the Rock Ridge entries PX: mode, links, user and group, each as
    a little-endian and a big-endian number (IEEE P1282, 4.1.1)."""
    with open(iso, "rb") as file, mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
        # The directories come first, before the files' contents.
        owners = {struct.unpack_from("<I4xI", data, entry.start() + 20)
                  for entry in re.finditer(rb"PX[\x24\x2c]\x01", data[:1 << 20])}
    if owners != {(0, 0)}:
        raise SystemExit(f"{iso}: user and group of the files are {sorted(owners)}, not 0")
