#!/usr/bin/env python3
"""Generate the .slpkg reader fuzz corpus (Stage 8 #3, criterion 2).

Usage: gen-fuzz.py OUT-DIR MANIFESTS PACKAGES INDEXES HTTP SEED

INDEXES repository index texts (index-NNNNN, Stage 8 #5) are generated the same way,
and HTTP responses (http-NNNNN, Stage 8 #6): Content-Length, chunked (with extensions
and trailers) and close-delimited bodies, valid or with hostile mutations.

Writes OUT-DIR/keys/test.pub (the trusted test key), MANIFESTS raw manifests named
manifest-NNNNN and PACKAGES whole packages named package-NNNNN.slpkg. The corpus is
deterministic for a given seed. About a third of the manifests are valid; the rest are
valid manifests with one to three hostile mutations (flipped, inserted or deleted bytes,
control bytes, duplicated, swapped or repeated lines, numbers at and beyond their
limits, hostile paths, oversized fields, truncation). Packages are signed with the test
key whether or not their manifest is valid, so the parser behind the signature check is
exercised too; others have a damaged header, signature or payload.
"""

import hashlib
import os
import random
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import ed25519  # noqa: E402

HOSTILE_PATHS = [
    "../etc/passwd", "/etc/passwd", "a//b", "a/./b", "a/../b", ".", "..", "a/", "",
    "a b", "a\\b", "a$b", "a/.slpkgnew", "x.slpkg-tmp", "var/lib/slop/pkg",
    "var/lib/slop/pkg/db", "a" * 245, "a" * 246, "/".join(["d"] * 600), "é".encode().decode("latin-1"),
]
HOSTILE_NUMBERS = ["", "-1", "00", "01", "65536", "65535", "268435456", "268435457",
                   "18446744073709551616", "99999999999999999999999", "0x10", "1e3", " 1"]
HOSTILE_MODES = ["", "755", "00755", "0778", "1755", "4755", "07777", "0x75", "-755"]


def rand_name(rng):
    first = rng.choice("abcdefghijklmnopqrstuvwxyz0123456789")
    rest = "".join(rng.choice("abcdefghijklmnopqrstuvwxyz0123456789+._-")
                   for _ in range(rng.randrange(0, 12)))
    return first + rest


def rand_version(rng):
    parts = [str(rng.randrange(0, 30)) for _ in range(rng.randrange(1, 4))]
    version = ".".join(parts)
    if rng.random() < 0.3:
        version += rng.choice(["-1", "-2", "~rc1", "+b1", "a"])
    return version


def rand_relation(rng):
    name = rand_name(rng)
    if rng.random() < 0.4:
        return name
    return "%s %s %s" % (name, rng.choice(["=", "<", "<=", ">", ">="]), rand_version(rng))


def valid_package(rng):
    """Return (manifest bytes, payload bytes) of a random valid package."""
    lines = ["format = 1", "name = " + rand_name(rng), "version = " + rand_version(rng),
             "arch = " + rng.choice(["x86_64", "noarch"]),
             "summary = " + rng.choice(["Test package", "x", "A" * 200, "Fuzz input 42"])]
    for key in ("depends", "conflicts"):
        values = sorted({rand_relation(rng) for _ in range(rng.randrange(0, 4))})
        lines += ["%s = %s" % (key, v) for v in values]
    entries = {}
    for _ in range(rng.randrange(0, 8)):
        depth = rng.randrange(1, 4)
        comps = [rng.choice(["bin", "etc", "usr", "share", "x", "a.b", "c_d", "e+f", "g@h"])
                 for _ in range(depth)]
        for i in range(1, depth):
            entries.setdefault("/".join(comps[:i]), ("dir", None))
        path = "/".join(comps)
        if path in entries:
            continue
        if rng.random() < 0.3:
            entries[path] = ("dir", None)
        else:
            data = bytes(rng.randrange(256) for _ in range(rng.randrange(0, 200)))
            entries[path] = (rng.choice(["file", "config"]), data)
    # A path can be both a file and a parent; drop such files.
    for path in list(entries):
        if any(other.startswith(path + "/") for other in entries) and entries[path][0] != "dir":
            entries[path] = ("dir", None)
    payload = b""
    for path in sorted(entries, key=lambda p: p.encode()):
        kind, data = entries[path]
        mode = rng.choice(["0755", "0644", "0600", "0000", "0777"])
        if kind == "dir":
            lines.append("dir %s 0 0 %s" % (mode, path))
        else:
            lines.append("%s %s %d %d %d %s %s" % (
                kind, mode, rng.choice([0, 0, 1000]), rng.choice([0, 0, 100]), len(data),
                hashlib.sha256(data).hexdigest(), path))
            payload += data
    return ("\n".join(lines) + "\n").encode(), payload


def valid_index(rng):
    """A random valid repository index text (docs/SLOPPKG.md section 8)."""
    lines = ["format = 1", "serial = %d" % rng.choice([0, 1, 7, 2 ** 63 - 1, 123456])]
    packages = set()
    for _ in range(rng.randrange(0, 8)):
        packages.add((rand_name(rng), "%d.%d" % (rng.randrange(0, 20), rng.randrange(0, 20))))
    import functools
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    import slpkg

    def order(x, y):
        if x[0] != y[0]:
            return -1 if x[0] < y[0] else 1
        return slpkg.version_compare(x[1], y[1])

    for name, version in sorted(packages, key=functools.cmp_to_key(order)):
        lines.append("package = %s %s" % (name, version))
        lines.append("file = %s-%s.slpkg %d %s" % (name, version, rng.randrange(0, 100000),
                                                  hashlib.sha256(name.encode()).hexdigest()))
        for key in ("depends", "conflicts"):
            lines += ["%s = %s" % (key, v) for v in sorted({rand_relation(rng)
                                                          for _ in range(rng.randrange(0, 3))})]
    return ("\n".join(lines) + "\n").encode()


def valid_http(rng):
    body = bytes(rng.randrange(256) for _ in range(rng.randrange(0, 600)))
    status = b"HTTP/1.%d 200 %s\r\n" % (rng.randrange(2), rng.choice([b"OK", b"", b"Fine x"]))
    headers = [b"Server: x", b"X-A:\tb ", b"Date: today"][:rng.randrange(4)]
    kind = rng.randrange(3)
    if kind == 0:
        headers.append(b"Content-Length: %d" % len(body))
        rest = body
    elif kind == 1:
        headers.append(rng.choice([b"Transfer-Encoding: chunked", b"transfer-encoding: CHUNKED"]))
        rest, i = b"", 0
        while i < len(body):
            n = rng.randrange(1, 200)
            piece = body[i:i + n]
            ext = rng.choice([b"", b";a=b", b";x"])
            rest += (b"%x" % len(piece)).upper() + ext + b"\r\n" + piece + b"\r\n"
            i += n
        rest += b"0\r\n" + rng.choice([b"", b"T: v\r\n"]) + b"\r\n"
    else:
        rest = body
    rng.shuffle(headers)
    return status + b"".join(h + b"\r\n" for h in headers) + b"\r\n" + rest


def mutate(rng, data):
    data = bytearray(data)
    lines = data.split(b"\n")
    choice = rng.randrange(14)
    if choice == 0 and data:
        data[rng.randrange(len(data))] ^= 1 << rng.randrange(8)
    elif choice == 1:
        data.insert(rng.randrange(len(data) + 1),
                    rng.choice([0, 9, 13, 10, 32, 0x7f, 0x80, 0xff, ord("="), ord("/")]))
    elif choice == 2 and data:
        start = rng.randrange(len(data))
        del data[start:start + rng.randrange(1, 40)]
    elif choice == 3 and len(lines) > 2:
        i = rng.randrange(len(lines) - 1)
        lines.insert(i, lines[i])
        data = bytearray(b"\n".join(lines))
    elif choice == 4 and len(lines) > 3:
        i, j = rng.randrange(len(lines) - 1), rng.randrange(len(lines) - 1)
        lines[i], lines[j] = lines[j], lines[i]
        data = bytearray(b"\n".join(lines))
    elif choice == 5:
        data = data[:rng.randrange(len(data) + 1)]
    elif choice == 6 and len(lines) > 5:
        key = rng.choice([b"depends", b"conflicts"])
        extra = [key + b" = r%05d" % n for n in range(rng.choice([255, 256, 257, 300]))]
        lines[5:5] = extra
        data = bytearray(b"\n".join(lines))
    elif choice in (7, 8, 9):
        # Replace one field of an entry line with a hostile value.
        entry_lines = [i for i, l in enumerate(lines) if l.split(b" ")[0] in
                       (b"dir", b"file", b"config")]
        if entry_lines:
            i = rng.choice(entry_lines)
            fields = lines[i].split(b" ")
            if choice == 7:
                fields[-1] = rng.choice(HOSTILE_PATHS).encode("latin-1")
            elif choice == 8:
                fields[rng.randrange(2, len(fields) - 1) if len(fields) > 3 else 1] = \
                    rng.choice(HOSTILE_NUMBERS).encode()
            else:
                fields[1] = rng.choice(HOSTILE_MODES).encode()
            lines[i] = b" ".join(fields)
            data = bytearray(b"\n".join(lines))
    elif choice == 10 and len(lines) > 5:
        i = rng.randrange(1, 5)
        key = lines[i].split(b" = ")[0]
        lines[i] = key + b" = " + b"z" * rng.choice([64, 65, 200, 201, 5000])
        data = bytearray(b"\n".join(lines))
    elif choice == 11:
        data += b"dir 0755 0 0 " + rng.choice(HOSTILE_PATHS).encode("latin-1") + b"\n"
    elif choice == 12:
        data = data.replace(b" = ", rng.choice([b"=", b" =", b"= ", b"  =  ", b" : "]), 1)
    else:
        lines.insert(rng.randrange(len(lines)), b"")
        data = bytearray(b"\n".join(lines))
    return bytes(data)


def package_bytes(seed, manifest, payload, rng=None):
    prefix = b"SLPKG01\n" + struct.pack("<I", len(manifest) & 0xffffffff)
    signature = ed25519.sign(seed, prefix + manifest)
    data = bytearray(prefix + ed25519.public_key(seed) + signature + manifest + payload)
    if rng is None:
        return bytes(data)
    choice = rng.randrange(8)
    if choice == 0:
        data[rng.randrange(108, len(data))] ^= 1          # manifest or payload bit
    elif choice == 1:
        data[44 + rng.randrange(64)] ^= 1 << rng.randrange(8)  # signature
    elif choice == 2:
        data = data[:rng.randrange(len(data))]             # truncation
    elif choice == 3:
        data += bytes(rng.randrange(1, 9))                 # trailing data
    elif choice == 4:
        data[8:12] = struct.pack("<I", rng.choice([0, 1, 107, 1048577, 0xffffffff,
                                                   len(manifest) + 1]))
    elif choice == 5:
        data[0] ^= 0x20                                    # magic
    elif choice == 6:
        data[12 + rng.randrange(32)] ^= 1                  # signer key
    else:
        data = data[:108]                                  # header only
    return bytes(data)


def main(argv):
    if len(argv) != 7:
        print(__doc__, file=sys.stderr)
        return 2
    out, manifests, packages, indexes = argv[1], int(argv[2]), int(argv[3]), int(argv[4])
    responses = int(argv[5])
    seed_value = int(argv[6], 0)
    rng = random.Random(seed_value)
    os.makedirs(os.path.join(out, "keys"), exist_ok=True)
    os.chmod(out, 0o755)
    os.chmod(os.path.join(out, "keys"), 0o755)
    with open(os.path.join(ROOT, "tests/sloppkg/keys/test.sec")) as handle:
        key_seed = bytes.fromhex(handle.read().strip())
    pub = os.path.join(out, "keys", "test.pub")
    with open(pub, "w") as handle:
        handle.write(ed25519.public_key(key_seed).hex() + "\n")
    os.chmod(pub, 0o644)

    valid = 0
    for n in range(manifests):
        manifest, _payload = valid_package(rng)
        if rng.random() < 0.67:
            for _ in range(rng.randrange(1, 4)):
                manifest = mutate(rng, manifest)
        else:
            valid += 1
        with open(os.path.join(out, "manifest-%05d" % n), "wb") as handle:
            handle.write(manifest)
    for n in range(packages):
        manifest, payload = valid_package(rng)
        kind = rng.randrange(3)
        if kind == 0:
            data = package_bytes(key_seed, manifest, payload)
        elif kind == 1:
            data = package_bytes(key_seed, mutate(rng, manifest), payload)
        else:
            data = package_bytes(key_seed, manifest, payload, rng)
        with open(os.path.join(out, "package-%05d.slpkg" % n), "wb") as handle:
            handle.write(data)
    for n in range(indexes):
        index = valid_index(rng)
        if rng.random() < 0.67:
            for _ in range(rng.randrange(1, 4)):
                index = mutate(rng, index)
        with open(os.path.join(out, "index-%05d" % n), "wb") as handle:
            handle.write(index)
    for n in range(responses):
        response = valid_http(rng)
        if rng.random() < 0.67:
            for _ in range(rng.randrange(1, 4)):
                response = mutate(rng, response)
        with open(os.path.join(out, "http-%05d" % n), "wb") as handle:
            handle.write(response)
    print("gen-fuzz: %d manifests (%d left valid), %d packages, %d indexes, %d HTTP "
          "responses, seed %s" % (manifests, valid, packages, indexes, responses, argv[6]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
