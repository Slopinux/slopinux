#!/usr/bin/env python3
"""Reference builder for .slpkg packages (docs/SLOPPKG.md), a build-time tool.

It builds the test packages at build time (where the static sloppkg binary may not
run, D-052) and is the second implementation the tests compare `sloppkg build` with:
both must produce byte-identical packages from the same spec, staging tree and key.

Usage:
  slpkg.py build -k SECRET -o OUT SPEC DIR
  slpkg.py index -k SECRET -s SERIAL -o OUT DIR
  slpkg.py public SECRET            print the public key file contents
"""

import hashlib
import os
import re
import stat
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ed25519  # noqa: E402  (the independent oracle, D-061)

MAGIC = b"SLPKG01\n"
FILE_SIZE_MAX = 256 * 1024 * 1024
PAYLOAD_MAX = 1024 * 1024 * 1024
ENTRIES_MAX = 65536
NAME_RE = re.compile(r"[a-z0-9][a-z0-9+._-]{0,63}\Z")
VERSION_RE = re.compile(r"[0-9][0-9A-Za-z.+~-]{0,63}\Z")
COMPONENT_RE = re.compile(r"[A-Za-z0-9._+@-]{1,245}\Z")
RELATION_RE = re.compile(r"([a-z0-9][a-z0-9+._-]{0,63})( (=|<|<=|>|>=) (\S+))?\Z")


class BuildError(Exception):
    pass


def version_valid(version):
    if not VERSION_RE.match(version):
        return False
    return not re.search(r"(?<![0-9])0[0-9]", version)


def path_problem(path):
    if not path:
        return "empty path"
    if len(path.encode()) > 1024:
        return "path longer than 1024 bytes"
    if path.startswith("/"):
        return "absolute path"
    for component in path.split("/"):
        if component == "":
            return "empty path component"
        if component in (".", ".."):
            return "'%s' path component" % component
        if not COMPONENT_RE.match(component):
            return "disallowed byte in path"
        if ".slpkg" in component:
            return "path component containing '.slpkg'"
    if path == "var/lib/slop/pkg" or path.startswith("var/lib/slop/pkg/"):
        return "path inside the package database"
    return None


def relation_valid(text):
    match = RELATION_RE.match(text)
    return bool(match) and (match.group(4) is None or version_valid(match.group(4)))


def read_key(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if len(data) != 65 or data[64:] != b"\n" or not re.fullmatch(rb"[0-9a-f]{64}", data[:64]):
        raise BuildError("%s: not a key file" % path)
    return bytes.fromhex(data[:64].decode())


def parse_spec(path):
    fields = {"depends": [], "conflicts": [], "config": []}
    with open(path, "rb") as handle:
        data = handle.read()
    if not data.endswith(b"\n") and data:
        raise BuildError("%s: no final newline" % path)
    for number, raw in enumerate(data.decode("ascii").split("\n")[:-1], 1):
        if raw == "" or raw.startswith("#"):
            continue
        if " = " not in raw:
            raise BuildError("%s:%d: expected 'key = value'" % (path, number))
        key, value = raw.split(" = ", 1)
        if key in ("name", "version", "arch", "summary"):
            if key in fields:
                raise BuildError("%s:%d: repeated key" % (path, number))
            fields[key] = value
        elif key in ("depends", "conflicts"):
            if not relation_valid(value):
                raise BuildError("%s:%d: bad relation" % (path, number))
            fields[key].append(value)
        elif key == "config":
            problem = path_problem(value)
            if problem:
                raise BuildError("%s:%d: %s" % (path, number, problem))
            fields[key].append(value)
        else:
            raise BuildError("%s:%d: unknown key" % (path, number))
    for key in ("name", "version", "arch", "summary"):
        if key not in fields:
            raise BuildError("%s: name, version, arch and summary are required" % path)
    if not NAME_RE.match(fields["name"]):
        raise BuildError("%s: bad package name" % path)
    if not version_valid(fields["version"]):
        raise BuildError("%s: bad version" % path)
    if fields["arch"] not in ("x86_64", "noarch"):
        raise BuildError("%s: arch must be x86_64 or noarch" % path)
    summary = fields["summary"]
    if not 1 <= len(summary) <= 200 or summary[0] == " " or summary[-1] == " ":
        raise BuildError("%s: bad summary" % path)
    for key in ("depends", "conflicts"):
        fields[key].sort()
        if len(set(fields[key])) != len(fields[key]):
            raise BuildError("%s: repeated %s line" % (path, key))
    return fields


def walk(staging):
    items = []
    payload = 0

    def visit(directory, prefix):
        nonlocal payload
        for name in os.listdir(directory):
            rel = prefix + name
            problem = path_problem(rel)
            if problem:
                raise BuildError("%s: %s" % (rel, problem))
            full = os.path.join(directory, name)
            st = os.lstat(full)
            if st.st_mode & 0o7000:
                raise BuildError("%s: setuid, setgid and sticky bits cannot be packaged" % rel)
            mode = st.st_mode & 0o777
            if stat.S_ISDIR(st.st_mode):
                items.append(("dir", mode, 0, None, rel))
                visit(full, rel + "/")
            elif stat.S_ISREG(st.st_mode):
                if st.st_size > FILE_SIZE_MAX or payload + st.st_size > PAYLOAD_MAX:
                    raise BuildError("%s: file too large for a package" % rel)
                payload += st.st_size
                with open(full, "rb") as handle:
                    data = handle.read()
                items.append(("file", mode, len(data), hashlib.sha256(data).hexdigest(), rel))
            elif stat.S_ISLNK(st.st_mode):
                raise BuildError("%s: symlinks cannot be packaged" % rel)
            else:
                raise BuildError("%s: only directories and regular files can be packaged" % rel)

    visit(staging, "")
    if len(items) > ENTRIES_MAX:
        raise BuildError("more than %d entries in the staging tree" % ENTRIES_MAX)
    items.sort(key=lambda item: item[4].encode())
    return items


def build(secret_path, out_path, spec_path, staging):
    spec = parse_spec(spec_path)
    seed = read_key(secret_path)
    items = walk(staging)
    for config in spec["config"]:
        matches = [i for i, item in enumerate(items) if item[4] == config]
        if not matches:
            raise BuildError("%s: config file not in the staging tree" % config)
        index = matches[0]
        if items[index][0] == "dir":
            raise BuildError("%s: a config entry must be a regular file" % config)
        items[index] = ("config",) + items[index][1:]
    lines = ["format = 1", "name = " + spec["name"], "version = " + spec["version"],
             "arch = " + spec["arch"], "summary = " + spec["summary"]]
    lines += ["depends = " + value for value in spec["depends"]]
    lines += ["conflicts = " + value for value in spec["conflicts"]]
    for kind, mode, size, digest, rel in items:
        if kind == "dir":
            lines.append("dir 0%03o 0 0 %s" % (mode, rel))
        else:
            lines.append("%s 0%03o 0 0 %d %s %s" % (kind, mode, size, digest, rel))
    manifest = ("\n".join(lines) + "\n").encode("ascii")
    if len(manifest) > 1024 * 1024:
        raise BuildError("manifest larger than 1 MiB")
    prefix = MAGIC + struct.pack("<I", len(manifest))
    signature = ed25519.sign(seed, prefix + manifest)
    public = ed25519.public_key(seed)
    with open(out_path + ".tmp", "wb") as out:
        out.write(prefix + public + signature + manifest)
        for kind, _mode, _size, _digest, rel in items:
            if kind != "dir":
                with open(os.path.join(staging, rel), "rb") as handle:
                    out.write(handle.read())
    os.replace(out_path + ".tmp", out_path)


def version_key_tokens(version):
    """Tokens of a version for docs/SLOPPKG.md section 4."""
    return re.findall(r"[0-9]+|[A-Za-z]+|[.+~-]", version)


_RANK = {"~": 0, "-": 2, "+": 3, ".": 4}


def _rank(token):
    if token is None:
        return 1
    if token in _RANK:
        return _RANK[token]
    return 5 if token[0].isalpha() else 6


def version_compare(a, b):
    ta, tb = version_key_tokens(a), version_key_tokens(b)
    for i in range(max(len(ta), len(tb))):
        x = ta[i] if i < len(ta) else None
        y = tb[i] if i < len(tb) else None
        rx, ry = _rank(x), _rank(y)
        if rx != ry:
            return -1 if rx < ry else 1
        if rx == 6:
            if len(x) != len(y):
                return -1 if len(x) < len(y) else 1
            if x != y:
                return -1 if x < y else 1
        elif rx == 5 and x != y:
            return -1 if x.encode() < y.encode() else 1
    return 0


def read_package_header(path):
    """Return (manifest text, verified) for a package signed by its own embedded key."""
    with open(path, "rb") as handle:
        header = handle.read(108)
        if len(header) != 108 or header[:8] != MAGIC:
            raise BuildError("%s: not a .slpkg file" % path)
        length = struct.unpack("<I", header[8:12])[0]
        manifest = handle.read(length)
    if len(manifest) != length or not ed25519.verify(header[12:44], header[:12] + manifest,
                                                     header[44:108]):
        raise BuildError("%s: bad signature" % path)
    return manifest.decode("ascii")


def build_index(secret_path, serial, out_path, directory):
    import functools
    seed = read_key(secret_path)
    entries = []
    for name in os.listdir(directory):
        if not name.endswith(".slpkg") or len(name) < 7:
            continue
        if not re.fullmatch(r"[A-Za-z0-9._+-]{1,245}", name):
            raise BuildError("%s: not a valid repository file name" % name)
        path = os.path.join(directory, name)
        manifest = read_package_header(path)
        fields = {"depends": [], "conflicts": []}
        for line in manifest.split("\n"):
            for key in ("name", "version", "depends", "conflicts"):
                if line.startswith(key + " = "):
                    value = line[len(key) + 3:]
                    if key in ("depends", "conflicts"):
                        fields[key].append(value)
                    else:
                        fields[key] = value
        with open(path, "rb") as handle:
            data = handle.read()
        entries.append((fields, name, len(data), hashlib.sha256(data).hexdigest()))

    def order(x, y):
        if x[0]["name"] != y[0]["name"]:
            return -1 if x[0]["name"].encode() < y[0]["name"].encode() else 1
        return version_compare(x[0]["version"], y[0]["version"])

    entries.sort(key=functools.cmp_to_key(order))
    lines = ["format = 1", "serial = %d" % serial]
    for i, (fields, name, size, digest) in enumerate(entries):
        if i and order(entries[i - 1], entries[i]) == 0:
            raise BuildError("%s %s is in the directory twice" % (fields["name"],
                                                                   fields["version"]))
        lines.append("package = %s %s" % (fields["name"], fields["version"]))
        lines.append("file = %s %d %s" % (name, size, digest))
        lines += ["depends = " + d for d in fields["depends"]]
        lines += ["conflicts = " + c for c in fields["conflicts"]]
    text = ("\n".join(lines) + "\n").encode("ascii")
    prefix = b"SLPIDX1\n" + struct.pack("<I", len(text))
    with open(out_path + ".tmp", "wb") as out:
        out.write(prefix + ed25519.public_key(seed) + ed25519.sign(seed, prefix + text) + text)
    os.replace(out_path + ".tmp", out_path)


def main(argv):
    try:
        if len(argv) == 8 and argv[1] == "build" and argv[2] == "-k" and argv[4] == "-o":
            build(argv[3], argv[5], argv[6], argv[7])
            return 0
        if (len(argv) == 9 and argv[1] == "index" and argv[2] == "-k" and argv[4] == "-s"
                and argv[6] == "-o"):
            build_index(argv[3], int(argv[5]), argv[7], argv[8])
            return 0
        if len(argv) == 3 and argv[1] == "public":
            print(ed25519.public_key(read_key(argv[2])).hex())
            return 0
    except BuildError as error:
        print("slpkg.py: %s" % error, file=sys.stderr)
        return 1
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
