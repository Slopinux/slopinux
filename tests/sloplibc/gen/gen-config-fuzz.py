#!/usr/bin/env python3
"""Generate a deterministic fuzz corpus for the shared key = value parser (Stage 6 #6).

Usage: gen-config-fuzz.py OUTDIR [COUNT] [SEED]

Each file is one parser input. The corpus mixes valid units, comments, CRLF, missing
'=' signs, empty keys, NUL bytes, near-limit and over-limit lines, random bytes and one
over-large file. The libc-test host mode `slop-config-fuzz DIR` parses every file in the
debug, UBSan-trap and default builds. Only the standard library is used.
"""

import os
import random
import sys

DEFAULT_COUNT = 10000
DEFAULT_SEED = 0x6C0F
KEYS = ["exec", "arg", "description", "type", "restart", "start_timeout",
        "workdir", "console", "after", "requires", "key", "empty", "  spaced  ",
        "", "bad key", "#not-comment", "x" * 200]
VALUES = ["/bin/slopsh", "two words", "", "value # kept", "a = b", "\"quoted\"",
          "yes", "no", "0", "3600", "999999", "simple", "oneshot",
          "v" * 300, "\tvalue\t", "value\r", "~", "-"]


def valid_line(rng: random.Random) -> bytes:
    key = rng.choice(KEYS)
    value = rng.choice(VALUES)
    left = rng.choice(["", " ", "  ", "\t", " \t "])
    around = rng.choice(["=", " = ", "\t=\t", "= ", " ="])
    right = rng.choice(["", " ", "\t", "  "])
    return (left + key + around + value + right).encode("utf-8", "surrogateescape")


def bad_line(rng: random.Random) -> bytes:
    kind = rng.randrange(7)
    if kind == 0:
        return rng.choice([b"no equals sign", b" =", b"= value", b"   ",
                           b"\t", b"#"])
    if kind == 1:
        return b"bad\x00nul = value"
    if kind == 2:
        return b"key = " + b"v" * rng.choice([4090, 4095, 4096, 4097, 5000])
    if kind == 3:
        return rng.randbytes(rng.randrange(0, 64))
    if kind == 4:
        return b"# " + rng.randbytes(rng.randrange(0, 32))
    if kind == 5:
        return b"\xef\xbb\xbfkey = value"
    return b"key" + b" " * rng.randrange(0, 8) + b"=" + b"\t" * rng.randrange(0, 8)


def make_case(rng: random.Random, oversized: bool) -> bytes:
    if oversized:
        return b"# over-large file\n" * 4000 + b"exec = /bin/slopsh\n"
    lines = []
    for _ in range(rng.randrange(1, 9)):
        if rng.random() < 0.65:
            lines.append(valid_line(rng))
        else:
            lines.append(bad_line(rng))
    separator = b"\r\n" if rng.random() < 0.2 else b"\n"
    data = separator.join(lines)
    if rng.random() < 0.8:
        data += separator
    if rng.random() < 0.05:
        data += rng.randbytes(rng.randrange(1, 32))
    return data


def main() -> int:
    if len(sys.argv) < 2 or len(sys.argv) > 4:
        print("usage: gen-config-fuzz.py OUTDIR [COUNT] [SEED]", file=sys.stderr)
        return 2
    outdir = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) >= 3 else DEFAULT_COUNT
    seed = int(sys.argv[3], 0) if len(sys.argv) >= 4 else DEFAULT_SEED
    if count <= 0 or count > 100000:
        print("gen-config-fuzz.py: COUNT must be 1..100000", file=sys.stderr)
        return 2

    rng = random.Random(seed)
    os.makedirs(outdir, exist_ok=True)
    for index in range(count):
        data = make_case(rng, index == count - 1)
        path = os.path.join(outdir, "%05d.conf" % index)
        with open(path, "wb") as stream:
            stream.write(data)
    print("config-fuzz: generated %d files in %s (seed %#x)" %
          (count, outdir, seed))
    return 0


if __name__ == "__main__":
    sys.exit(main())
