#!/usr/bin/env python3
"""Generate a deterministic identity-database fuzz corpus (Stage 6 #2c).

Usage: gen-userdb-fuzz.py OUTDIR [COUNT] [SEED]

Each file is a small /etc/passwd, /etc/group or /etc/shadow fragment. The corpus
mixes valid entries, malformed fields, comments, CRLF, NUL bytes, long lines and random
bytes. The libc-test host mode `slop-userdb-fuzz DIR` feeds every file to all three
parsers; the fuzz runner builds and runs it with UBSan traps and the debug allocator.

Only the standard library is used. The output directory is replaced by the caller.
"""

import os
import random
import sys

DEFAULT_COUNT = 10000
DEFAULT_SEED = 0x6A10
NAMES = ["alice", "bob", "root", "carol", "dave", "user1", "users", "..", ".bad",
         "bad/name", "x" * 300, ""]


def passwd_line(rng: random.Random) -> bytes:
    name = rng.choice(NAMES)
    uid = rng.choice(["0", "1000", "4294967294", "4294967295", "-1",
                      "notnum", "", "01", str(rng.randrange(0, 10**10))])
    gid = rng.choice(["0", "1000", "4294967294", "4294967295", "-1",
                      "notnum", "", str(rng.randrange(0, 10**10))])
    home = rng.choice(["/home/" + name, "", "relative", "/", "/home/../root",
                       "/home/\t"])
    shell = rng.choice(["/bin/sh", "/bin/slopsh", "", "sh", "/bin/sh\n"])
    gecos = rng.choice(["", "User", "A,B", "x" * 40])
    fields = [name, rng.choice(["x", "", "!", "*"]), uid, gid, gecos, home, shell]
    if rng.random() < 0.15:
        fields = fields[:rng.randrange(0, len(fields) + 1)]
    if rng.random() < 0.05:
        fields.append("extra")
    line = ":".join(fields)
    return line.encode("utf-8", "surrogateescape")


def group_line(rng: random.Random) -> bytes:
    name = rng.choice(NAMES)
    gid = rng.choice(["0", "100", "4294967294", "4294967295", "-1",
                      "notnum", ""])
    members = rng.choice(["", "alice", "alice,bob", "alice,,bob", "..",
                          ",".join("u%d" % i for i in range(256)),
                          ",".join("u%d" % i for i in range(257))])
    fields = [name, rng.choice(["x", "", "!", "*"]), gid, members]
    if rng.random() < 0.15:
        fields = fields[:rng.randrange(0, len(fields) + 1)]
    if rng.random() < 0.05:
        fields.append("extra")
    return ":".join(fields).encode("utf-8", "surrogateescape")


def shadow_line(rng: random.Random) -> bytes:
    name = rng.choice(NAMES)
    values = []
    for _ in range(7):
        values.append(rng.choice(["", "-1", "0", "1", "19000", "2147483647",
                                  "2147483648", "-2", "notnum", "x"]))
    fields = [name, rng.choice(["!", "*", "$6$salt$hash", "", "x"]), *values]
    if rng.random() < 0.15:
        fields = fields[:rng.randrange(0, len(fields) + 1)]
    if rng.random() < 0.05:
        fields.append("extra")
    return ":".join(fields).encode("utf-8", "surrogateescape")


def make_case(rng: random.Random) -> bytes:
    parts = []
    lines = rng.randrange(1, 9)
    for _ in range(lines):
        kind = rng.randrange(4)
        if kind == 0:
            parts.append(passwd_line(rng))
        elif kind == 1:
            parts.append(group_line(rng))
        elif kind == 2:
            parts.append(shadow_line(rng))
        else:
            parts.append(rng.choice([b"# comment", b"", b"\r", b"\x00",
                                     b"x" * rng.choice([4095, 4096, 4097])]))
    separator = b"\r\n" if rng.random() < 0.1 else b"\n"
    data = separator.join(parts)
    if rng.random() < 0.05:
        data += rng.randbytes(rng.randrange(1, 32))
    return data


def main() -> int:
    if len(sys.argv) < 2 or len(sys.argv) > 4:
        print("usage: gen-userdb-fuzz.py OUTDIR [COUNT] [SEED]", file=sys.stderr)
        return 2
    outdir = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) >= 3 else DEFAULT_COUNT
    seed = int(sys.argv[3], 0) if len(sys.argv) >= 4 else DEFAULT_SEED
    if count <= 0 or count > 100000:
        print("gen-userdb-fuzz: count must be 1..100000", file=sys.stderr)
        return 2

    os.makedirs(outdir, exist_ok=True)
    rng = random.Random(seed)
    for index in range(count):
        path = os.path.join(outdir, "case-%05d" % index)
        with open(path, "wb") as stream:
            stream.write(make_case(rng))
    print("gen-userdb-fuzz: %d cases, seed 0x%x, dir %s" % (count, seed, outdir))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
