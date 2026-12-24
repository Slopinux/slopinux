#!/usr/bin/env python3
"""Pack the SDK into one archive and print its SHA-256 (D-240).

usage: make-sdk-archive.py SDK ARCHIVE.tar.gz

The archive has one top directory, sdk/. It depends only on the names, the contents and the
executable bits of the files: sorted, owner and group 0, time 0 everywhere. A component's
repository pins the archive's address and SHA-256.
"""
import gzip
import hashlib
from pathlib import Path
import sys
import tarfile


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: make-sdk-archive.py SDK ARCHIVE.tar.gz")
    sdk, archive = Path(sys.argv[1]), Path(sys.argv[2])
    with (open(archive, "wb") as raw,
          gzip.GzipFile(filename="", mode="wb", fileobj=raw, compresslevel=9, mtime=0) as packed,
          tarfile.open(fileobj=packed, mode="w", format=tarfile.USTAR_FORMAT) as tar):
        for path in [sdk, *sorted(sdk.rglob("*"))]:
            entry = tarfile.TarInfo((Path("sdk") / path.relative_to(sdk)).as_posix())
            if path.is_dir():
                entry.type, entry.mode = tarfile.DIRTYPE, 0o755
                tar.addfile(entry)
                continue
            entry.mode = 0o755 if path.stat().st_mode & 0o100 else 0o644
            entry.size = path.stat().st_size
            with open(path, "rb") as file:
                tar.addfile(entry, file)
    print(f"{hashlib.sha256(archive.read_bytes()).hexdigest()}  {archive.name}")


if __name__ == "__main__":
    main()
