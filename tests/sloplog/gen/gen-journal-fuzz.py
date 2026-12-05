#!/usr/bin/env python3
"""Generate a deterministic journal-record fuzz corpus (Stage 6 #7/#8).

Usage: gen-journal-fuzz.py OUTDIR [COUNT] [SEED]

Each file is one or more bytes fed to `journal_decode`, the parser for untrusted
on-disk records. The corpus mixes valid records with a correct length and CRC, and
records with bad magic, length, field ranges, checksum and truncation, plus random
bytes and concatenations so the decoder's restart points are exercised.

Only the standard library is used. The output directory is replaced by the caller.
"""

import os
import random
import struct
import sys

MAGIC = b"SLOPJNL1"
HEADER = 48
SERVICE_MAX = 64
IDENT_MAX = 64
DATA_MAX = 4096
RECORD_MAX = HEADER + SERVICE_MAX - 1 + IDENT_MAX - 1 + DATA_MAX
MAX_INPUT = RECORD_MAX * 8
DEFAULT_COUNT = 10000
DEFAULT_SEED = 0x6A11


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0x82F63B78 if crc & 1 else 0)
    return crc ^ 0xFFFFFFFF


def make_record(rng: random.Random, valid: bool = True) -> bytes:
    if valid:
        service_len = rng.choice([0, 1, 3, 8, 63])
        ident_len = rng.choice([0, 1, 4, 16, 63])
        data_len = rng.choice([0, 1, 7, 64, 512, 4096])
        sequence = rng.getrandbits(64)
        timestamp = rng.getrandbits(64)
        pid = rng.getrandbits(32)
        uid = rng.getrandbits(32)
        gid = rng.getrandbits(32)
        origin = rng.randrange(2)
        stream = rng.randrange(2)
    else:
        service_len = rng.choice([0, 1, 63, 64, 65, 255])
        ident_len = rng.choice([0, 1, 63, 64, 65, 255])
        data_len = rng.choice([0, 1, 4096, 4097, 8192])
        sequence = rng.getrandbits(64)
        timestamp = rng.getrandbits(64)
        pid = rng.getrandbits(32)
        uid = rng.getrandbits(32)
        gid = rng.getrandbits(32)
        origin = rng.randrange(256)
        stream = rng.randrange(256)

    total = HEADER + service_len + ident_len + data_len
    if not valid:
        total = rng.choice([0, 1, HEADER - 1, HEADER, HEADER + 1,
                            RECORD_MAX - 1, RECORD_MAX, RECORD_MAX + 1,
                            rng.getrandbits(32)])
    service = bytes(rng.randrange(32, 127) for _ in range(service_len))
    ident = bytes(rng.randrange(32, 127) for _ in range(ident_len))
    payload = rng.randbytes(data_len)
    header = MAGIC + struct.pack("<IIQQIIIBBBB", total, 0, sequence,
                                 timestamp, pid, uid, gid, origin, stream,
                                 service_len, ident_len)
    body = service + ident + payload
    if valid:
        checksum = crc32c(header[16:] + body)
    else:
        checksum = rng.getrandbits(32)
    header = header[:12] + struct.pack("<I", checksum) + header[16:]
    return header + body


def mutate(rng: random.Random, data: bytes) -> bytes:
    if not data:
        return data
    out = bytearray(data)
    for _ in range(rng.randrange(1, 9)):
        index = rng.randrange(len(out))
        out[index] ^= 1 << rng.randrange(8)
    return bytes(out)


def make_case(rng: random.Random) -> bytes:
    kind = rng.randrange(10)
    if kind == 0:
        return rng.randbytes(rng.randrange(0, MAX_INPUT + 1))
    if kind == 1:
        return b"\x00" * rng.randrange(0, MAX_INPUT + 1)
    if kind == 2:
        return b"\xff" * rng.randrange(0, MAX_INPUT + 1)
    if kind == 3:
        record = make_record(rng, valid=False)
        return record[:rng.randrange(0, len(record) + 1)]
    if kind == 4:
        record = make_record(rng, valid=True)
        cut = rng.randrange(0, len(record))
        return record[:cut]
    if kind == 5:
        return mutate(rng, make_record(rng, valid=True))
    if kind == 6:
        return make_record(rng, valid=False)
    if kind == 7:
        parts = [make_record(rng, valid=True)]
        for _ in range(rng.randrange(1, 4)):
            parts.append(rng.choice([make_record(rng, valid=True),
                                     make_record(rng, valid=False),
                                     rng.randbytes(rng.randrange(0, 256))]))
        data = b"".join(parts)
        return data[:MAX_INPUT]
    if kind == 8:
        record = bytearray(make_record(rng, valid=True))
        if len(record) >= 16:
            length = struct.unpack("<I", record[8:12])[0]
            record[8:12] = struct.pack("<I", rng.choice(
                [0, 1, HEADER - 1, HEADER, HEADER + 1, length - 1, length + 1,
                 rng.getrandbits(32)]))
        return bytes(record)
    header = MAGIC + rng.randbytes(HEADER - len(MAGIC))
    return header + rng.randbytes(rng.randrange(0, 512))


def main() -> int:
    if len(sys.argv) < 2 or len(sys.argv) > 4:
        print("usage: gen-journal-fuzz.py OUTDIR [COUNT] [SEED]", file=sys.stderr)
        return 2
    outdir = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) >= 3 else DEFAULT_COUNT
    seed = int(sys.argv[3], 0) if len(sys.argv) >= 4 else DEFAULT_SEED
    if count <= 0 or count > 100000:
        print("count must be between 1 and 100000", file=sys.stderr)
        return 2
    rng = random.Random(seed)
    os.makedirs(outdir, exist_ok=True)
    for index in range(count):
        data = make_case(rng)
        with open(os.path.join(outdir, "case-%05d" % index), "wb") as handle:
            handle.write(data)
    print("gen-journal-fuzz: wrote %d files to %s (seed 0x%X)" %
          (count, outdir, seed), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
