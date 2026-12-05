#!/usr/bin/env python3
"""Host tests for sloppkg (Stage 8, docs/SLOPPKG.md). Run by scripts/tests/sloppkg-test.sh.

Usage: test_sloppkg.py BUILD-DIR SLOPPKG-BINARY

Every test works below BUILD-DIR/test/sloppkg and passes --root there; nothing outside
build/ is read or written (AGENTS.md §7). Packages with hostile manifests are signed
with the committed test key by the independent Python implementation, so the checks
behind the signature are reached.
"""

import hashlib
import os
import shutil
import stat
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import ed25519  # noqa: E402

CHECKS = 0
FAILURES = []


def check(condition, what):
    global CHECKS
    CHECKS += 1
    if not condition:
        FAILURES.append(what)
        print("sloppkg-test: FAIL: %s" % what, file=sys.stderr)


def read_seed(name):
    with open(os.path.join(HERE, "keys", name + ".sec")) as handle:
        return bytes.fromhex(handle.read().strip())


TEST_SEED = read_seed("test")
OTHER_SEED = read_seed("other")


class Env:
    def __init__(self, build, binary):
        self.base = os.path.join(build, "test", "sloppkg")
        self.binary = binary
        if os.path.exists(self.base):
            for dirpath, dirnames, _files in os.walk(self.base):
                for d in dirnames:
                    os.chmod(os.path.join(dirpath, d), 0o755)
            shutil.rmtree(self.base)
        os.makedirs(self.base)
        self.root = self.path("root")
        keys = os.path.join(self.root, "etc/slop/pkg/keys")
        os.makedirs(keys)
        for d in ("root", "root/etc", "root/etc/slop", "root/etc/slop/pkg",
                  "root/etc/slop/pkg/keys"):
            os.chmod(self.path(d), 0o755)
        shutil.copy(os.path.join(HERE, "keys", "test.pub"), keys)
        os.chmod(os.path.join(keys, "test.pub"), 0o644)
        self.secret = self.path("test.sec")
        shutil.copy(os.path.join(HERE, "keys", "test.sec"), self.secret)
        os.chmod(self.secret, 0o600)

    def path(self, *parts):
        return os.path.join(self.base, *parts)

    def run(self, *args, root=True):
        argv = [self.binary] + (["--root", self.root] if root else []) + list(args)
        try:
            proc = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  timeout=60)
        except subprocess.TimeoutExpired:
            return 124, "", "timed out after 60 s"
        return proc.returncode, proc.stdout.decode("latin-1"), proc.stderr.decode("latin-1")


def write(path, data, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(data)
    os.chmod(path, mode)


def make_package(manifest, payload=b"", seed=TEST_SEED, signature=None, length=None):
    prefix = b"SLPKG01\n" + struct.pack("<I", len(manifest) if length is None else length)
    sig = ed25519.sign(seed, prefix + manifest) if signature is None else signature
    return prefix + ed25519.public_key(seed) + sig + manifest + payload


def manifest_text(entries=(), header=None, depends=(), conflicts=()):
    lines = header or ["format = 1", "name = demo", "version = 1.0", "arch = x86_64",
                       "summary = Demo package"]
    lines = list(lines) + ["depends = " + d for d in depends] + \
        ["conflicts = " + c for c in conflicts] + list(entries)
    return ("\n".join(lines) + "\n").encode()


def file_line(path, data, kind="file", mode="0644"):
    return "%s %s 0 0 %d %s %s" % (kind, mode, len(data), hashlib.sha256(data).hexdigest(),
                                   path)


def staging_tree(env, name, files, dirs=()):
    top = env.path(name)
    os.makedirs(top)
    os.chmod(top, 0o755)
    for d in dirs:
        os.makedirs(os.path.join(top, d), exist_ok=True)
        os.chmod(os.path.join(top, d), 0o755)
    for rel, (data, mode) in files.items():
        full = os.path.join(top, rel)
        parent = os.path.dirname(full)
        if not os.path.isdir(parent):
            os.makedirs(parent)
            os.chmod(parent, 0o755)
        write(full, data, mode)
    return top


def test_builders(env):
    spec = env.path("hello.spec")
    write(spec, b"# test spec\nname = hello\nversion = 1.0-1\narch = x86_64\n"
                b"summary = Says hello\ndepends = slopbase >= 1.0\ndepends = alpha\n"
                b"conflicts = oldhello < 0.9\nconfig = etc/hello.conf\n\n")
    stage = staging_tree(env, "stage-hello", {
        "bin/hello": (b"#!/bin/sh\necho hello\n" * 50, 0o755),
        "etc/hello.conf": (b"greeting = hello\n", 0o644),
        "share/hello/a-b": (b"", 0o600),
        "share/hello/a/b": (b"nested\n", 0o640),
        "share/hello/a.b": (os.urandom(0) + bytes(range(256)) * 300, 0o444),
    }, dirs=["share/empty"])
    c_out, py_out = env.path("hello-c.slpkg"), env.path("hello-py.slpkg")
    rc, _o, err = env.run("build", "-k", env.secret, "-o", c_out, spec, stage, root=False)
    check(rc == 0, "build: sloppkg build succeeds (%s)" % err.strip())
    proc = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "scripts/slpkg.py"),
                           "build", "-k", env.secret, "-o", py_out, spec, stage],
                          stderr=subprocess.PIPE)
    check(proc.returncode == 0, "build: the Python reference builder succeeds")
    c_bytes = open(c_out, "rb").read() if os.path.exists(c_out) else b"c"
    py_bytes = open(py_out, "rb").read() if os.path.exists(py_out) else b"py"
    check(c_bytes == py_bytes, "build: C and Python packages are byte-identical")
    again = env.path("hello-c2.slpkg")
    env.run("build", "-k", env.secret, "-o", again, spec, stage, root=False)
    check(os.path.exists(again) and open(again, "rb").read() == c_bytes,
          "build: building twice gives identical bytes")

    rc, out, err = env.run("verify", c_out)
    check(rc == 0 and out == "%s: OK hello 1.0-1\n" % c_out,
          "verify: the built package (%r %r)" % (out, err))
    rc, out, _err = env.run("info", c_out)
    expected_manifest = c_bytes[108:108 + struct.unpack("<I", c_bytes[8:12])[0]].decode()
    check(rc == 0 and out == "signer = %s\n%s" % (ed25519.public_key(TEST_SEED).hex(),
                                                   expected_manifest),
          "info: prints the signer and the exact manifest")
    lines = expected_manifest.split("\n")
    check("depends = alpha" in lines and lines.index("depends = alpha") <
          lines.index("depends = slopbase >= 1.0"), "build: depends are sorted")
    check(any(l.startswith("config 0644 0 0 17 ") and l.endswith(" etc/hello.conf")
              for l in lines), "build: the config file is a config entry")
    check("dir 0755 0 0 share/empty" in lines, "build: an empty directory is kept")
    check(any(l.startswith("file 0444 0 0 76800 ") for l in lines),
          "build: mode and size come from the staging tree")
    paths = [l.split(" ")[-1] for l in lines if l.split(" ")[0] in ("dir", "file", "config")]
    check(paths == sorted(paths, key=lambda p: p.encode()), "build: paths are sorted bytewise")

    # An empty package (no entries) is valid.
    empty_stage = staging_tree(env, "stage-empty", {})
    empty_spec = env.path("empty.spec")
    write(empty_spec, b"name = empty\nversion = 0\narch = noarch\nsummary = Nothing\n")
    rc, _o, err = env.run("build", "-k", env.secret, "-o", env.path("empty.slpkg"),
                          empty_spec, empty_stage, root=False)
    check(rc == 0 and env.run("verify", env.path("empty.slpkg"))[0] == 0,
          "build: an empty package builds and verifies (%s)" % err.strip())
    return c_out, c_bytes


def test_builder_refusals(env):
    spec = env.path("r.spec")
    write(spec, b"name = r\nversion = 1\narch = x86_64\nsummary = R\n")

    def refused(stage, what, needle, spec_path=spec):
        rc, _o, err = env.run("build", "-k", env.secret, "-o", env.path("r.slpkg"),
                              spec_path, stage, root=False)
        check(rc == 1 and needle in err, "build refuses %s (got %r)" % (what, err.strip()))
        check(not os.path.exists(env.path("r.slpkg")), "build leaves no output for %s" % what)

    stage = staging_tree(env, "stage-link", {"a": (b"x", 0o644)})
    os.symlink("a", os.path.join(stage, "b"))
    refused(stage, "a symlink", "symlinks cannot be packaged")
    stage = staging_tree(env, "stage-suid", {"a": (b"x", 0o644)})
    os.chmod(os.path.join(stage, "a"), 0o4755)
    refused(stage, "a setuid file", "setuid")
    stage = staging_tree(env, "stage-fifo", {})
    os.mkfifo(os.path.join(stage, "p"))
    refused(stage, "a FIFO", "only directories and regular files")
    stage = staging_tree(env, "stage-badname", {"a b": (b"x", 0o644)})
    refused(stage, "a disallowed file name", "disallowed byte in path")
    stage = staging_tree(env, "stage-reserved", {"x.slpkgnew": (b"x", 0o644)})
    refused(stage, "a reserved .slpkg name", ".slpkg")
    stage = staging_tree(env, "stage-ok", {"a": (b"x", 0o644)})
    for text, what, needle in [
            (b"name = r\nversion = 1\narch = x86_64\n", "a spec without summary", "required"),
            (b"name = R\nversion = 1\narch = x86_64\nsummary = R\n", "a bad name", "bad package name"),
            (b"name = r\nversion = 01\narch = x86_64\nsummary = R\n", "a bad version", "bad version"),
            (b"name = r\nversion = 1\narch = arm\nsummary = R\n", "a bad arch", "arch"),
            (b"name = r\nversion = 1\narch = x86_64\nsummary = R\nfoo = bar\n", "an unknown key", "unknown key"),
            (b"name = r\nname = s\nversion = 1\narch = x86_64\nsummary = R\n", "a repeated key", "repeated key"),
            (b"name = r\nversion = 1\narch = x86_64\nsummary = R\ndepends = x >> 1\n", "a bad relation", "bad relation"),
            (b"name = r\nversion = 1\narch = x86_64\nsummary = R\nconfig = missing\n", "a missing config file", "config file not in"),
            (b"name = r\nversion = 1\narch = x86_64\nsummary = R\nconfig = ../a\n", "a hostile config path", "'..'"),
            (b"name = r\nversion = 1\narch = x86_64\nsummary = R", "a spec without final newline", "newline")]:
        bad_spec = env.path("bad.spec")
        write(bad_spec, text)
        refused(stage, what, needle, bad_spec)
    os.mkfifo(env.path("spec.fifo"))
    rc, _o, err = env.run("build", "-k", env.secret, "-o", env.path("r.slpkg"),
                          env.path("spec.fifo"), stage, root=False)
    check(rc == 1 and "not a regular file" in err,
          "build refuses a FIFO spec without waiting (regression)")
    os.mkfifo(env.path("out.fifo"))
    rc, _o, err = env.run("build", "-k", env.secret, "-o", env.path("out.fifo"), spec, stage,
                          root=False)
    check(rc == 1, "build refuses a FIFO output path without waiting (regression)")
    rc, _o, err = env.run("build", "-k", env.path("missing.sec"), "-o", env.path("r.slpkg"),
                          spec, stage, root=False)
    check(rc == 1 and "missing.sec" in err, "build refuses a missing key file")
    loose = env.path("loose.sec")
    shutil.copy(env.secret, loose)
    os.chmod(loose, 0o644)
    rc, _o, err = env.run("build", "-k", loose, "-o", env.path("r.slpkg"), spec, stage,
                          root=False)
    check(rc == 1 and "unsafe owner or mode" in err,
          "build refuses a secret key readable by others")


def test_reader_refusals(env, good_path, good):
    manifest_len = struct.unpack("<I", good[8:12])[0]
    manifest = good[108:108 + manifest_len]
    payload = good[108 + manifest_len:]

    def refused(data, what, needle):
        path = env.path("bad.slpkg")
        write(path, data)
        rc, out, err = env.run("verify", path)
        check(rc == 1 and needle in err and out == "",
              "verify refuses %s (wanted %r, got %r)" % (what, needle, err.strip()))

    fifo = env.path("pkg.fifo")
    os.mkfifo(fifo)
    rc, _o, err = env.run("verify", fifo)
    check(rc == 1 and "not a regular file" in err,
          "verify refuses a FIFO without waiting (regression)")
    refused(good[:44] + bytes(64) + good[108:], "an unsigned package (zero signature)",
            "bad signature")
    refused(make_package(manifest, payload, seed=OTHER_SEED), "an unknown key",
            "unknown key")
    flipped = bytearray(good)
    flipped[50] ^= 1
    refused(bytes(flipped), "a damaged signature", "bad signature")
    flipped = bytearray(good)
    flipped[120] ^= 1
    refused(bytes(flipped), "a changed manifest byte", "bad signature")
    flipped = bytearray(good)
    flipped[20] ^= 1
    refused(bytes(flipped), "a changed signer key", "unknown key")
    flipped = bytearray(good)
    flipped[-1] ^= 1
    refused(bytes(flipped), "a changed payload byte", "SHA-256 mismatch")
    refused(good[:-1], "a truncated payload", "truncated payload")
    refused(good + b"\0", "trailing data", "trailing data")
    refused(good[:100], "a truncated header", "truncated header")
    refused(good[:108 + manifest_len // 2], "a truncated manifest", "truncated manifest")
    refused(b"SLPKG02\n" + good[8:], "a wrong magic", "bad magic")
    refused(b"", "an empty file", "truncated header")
    refused(make_package(manifest, payload, length=0), "a zero manifest length", "outside")
    refused(make_package(manifest, payload, length=1048577), "an oversized manifest length",
            "outside")
    # A payload shorter than the manifest says, with every hash still right for what
    # is there, is truncated; one with an extra file is trailing data.
    refused(make_package(manifest, payload[:-1]), "a short payload under a valid signature",
            "truncated payload")

    ok_entries = ["dir 0755 0 0 bin", file_line("bin/a", b"A")]

    def signed(entries=ok_entries, payload=b"A", header=None, depends=(), conflicts=()):
        return make_package(manifest_text(entries, header, depends, conflicts), payload)

    check(env.run("verify", (write(env.path("ok.slpkg"), signed()), env.path("ok.slpkg"))[1])[0]
          == 0, "verify accepts the hand-made baseline package")
    hdr = ["format = 1", "name = demo", "version = 1.0", "arch = x86_64", "summary = Demo"]
    cases = [
        (signed(["dir 0755 0 0 bin", file_line("bin/a", b"A"), file_line("bin/a", b"A")],
                b"AA"), "a duplicate path", "not sorted or repeat"),
        (signed(["dir 0755 0 0 bin", file_line("bin/b", b"B"), file_line("bin/a", b"A")],
                b"BA"), "unsorted paths", "not sorted or repeat"),
        (signed(["dir 0755 0 0 bin", file_line("bin/../a", b"A")]), "a '..' path", "'..'"),
        (signed([file_line("/a", b"A")]), "an absolute path", "absolute path"),
        (signed(["dir 0755 0 0 bin", file_line("bin//a", b"A")]), "an empty component",
         "empty path component"),
        (signed(["dir 0755 0 0 bin", file_line("bin/./a", b"A")]), "a '.' component", "'.'"),
        (signed([file_line("a$b", b"A")]), "a disallowed byte", "disallowed byte"),
        (signed([file_line("a\\b", b"A")]), "a backslash", "disallowed byte"),
        (signed([file_line("a.slpkgnew", b"A")]), "a reserved .slpkg name", ".slpkg"),
        (signed(["dir 0755 0 0 var", "dir 0755 0 0 var/lib", "dir 0755 0 0 var/lib/slop",
                 "dir 0755 0 0 var/lib/slop/pkg"], b""), "the package database path",
         "package database"),
        (signed([file_line("a" * 256, b"A")]), "a 256-byte component", "longer than 255"),
        (signed(["dir 0755 0 0 " + "/".join(["d"] * i) for i in range(1, 514)], b""),
         "a path over 1024 bytes", "longer than 1024"),
        (signed([file_line("bin/a", b"A")]), "a missing parent directory", "parent directory"),
        (signed([file_line("bin", b"A"), file_line("bin/a", b"A")], b"AA"),
         "a file as parent", "parent directory"),
        (signed(["dir 0755 0 0 bin", file_line("bin/a", b"A") + " "]), "a trailing space",
         "extra field"),
        (signed(["dir 4755 0 0 bin"], b""), "a setuid mode", "bad mode"),
        (signed(["dir 0778 0 0 bin"], b""), "a non-octal mode", "bad mode"),
        (signed(["dir 755 0 0 bin"], b""), "a three-digit mode", "bad mode"),
        (signed(["dir 0755 65536 0 bin"], b""), "a uid over 65535", "bad uid"),
        (signed(["dir 0755 0 01 bin"], b""), "a gid with a leading zero", "bad gid"),
        (signed(["file 0644 0 0 268435457 %s a" % ("0" * 64)], b""), "a size over 256 MiB",
         "bad size"),
        (signed(["file 0644 0 0 01 %s a" % hashlib.sha256(b"A").hexdigest()]),
         "a size with a leading zero", "bad size"),
        (signed(["file 0644 0 0 1 %s a" % hashlib.sha256(b"A").hexdigest().upper()]),
         "an uppercase hash", "bad sha256"),
        (signed(["link 0777 0 0 a"], b""), "an unknown entry type", "unknown line"),
        (signed(header=hdr[:4] + ["summary = " + "s" * 201]), "a 201-byte summary", "summary"),
        (signed(header=hdr[:4] + ["summary = trailing "]), "a summary with a trailing space",
         "summary"),
        (signed(header=hdr[:1] + ["name = " + "n" * 65] + hdr[2:]), "a 65-byte name",
         "bad package name"),
        (signed(header=hdr[:2] + ["version = " + "1" * 65] + hdr[3:]), "a 65-byte version",
         "bad version"),
        (signed(header=hdr[:2] + ["version = 1.01"] + hdr[3:]), "a version with a leading zero",
         "bad version"),
        (signed(header=["format = 2"] + hdr[1:]), "format 2", "unsupported format"),
        (signed(header=hdr[1:]), "a missing format line", "expected 'format = '"),
        (signed(header=[hdr[0], hdr[2], hdr[1]] + hdr[3:]), "header lines out of order",
         "expected 'name = '"),
        (signed(header=hdr[:3] + ["arch = arm"] + hdr[4:]), "an unknown arch", "arch"),
        (signed(header=hdr[:4] + ["summary=Demo"]), "a key without spaces", "expected 'summary = '"),
        (signed(depends=["b", "a"]), "unsorted depends", "not sorted or repeat"),
        (signed(depends=["a", "a"]), "repeated depends", "not sorted or repeat"),
        (signed(depends=["a >> 1"]), "a bad relation", "bad depends relation"),
        (signed(conflicts=["x <= 01"]), "a bad relation version", "bad conflicts relation"),
        (signed(depends=["r%04d" % i for i in range(257)]), "257 depends lines", "more than 256"),
        (make_package(manifest_text(ok_entries)[:-1], b"A"), "no final newline", "no final newline"),
        (make_package(manifest_text(ok_entries).replace(b"\n", b"\r\n", 1), b"A"),
         "a CR byte", "not printable"),
        (make_package(manifest_text(ok_entries).replace(b"bin\n", b"bin\n\n", 1), b"A"),
         "an empty line", "empty line"),
        (make_package(manifest_text(ok_entries).replace(b"Demo", b"D\x00mo"), b"A"),
         "a NUL byte", "not printable"),
        (make_package(manifest_text(ok_entries).replace(b"Demo", b"D\xe9mo"), b"A"),
         "a non-ASCII byte", "not printable"),
        (make_package(manifest_text(ok_entries).replace(b"Demo", b"D\tmo"), b"A"),
         "a tab", "not printable"),
    ]
    for data, what, needle in cases:
        refused(data, what, needle)


def test_keys(env, good_path):
    keys = os.path.join(env.root, "etc/slop/pkg/keys")
    os.chmod(keys, 0o777)
    rc, _o, err = env.run("verify", good_path)
    check(rc == 1 and "unsafe owner or mode of the key directory" in err,
          "verify refuses a world-writable key directory")
    os.chmod(keys, 0o755)
    pub = os.path.join(keys, "test.pub")
    os.chmod(pub, 0o664)
    rc, _o, err = env.run("verify", good_path)
    check(rc == 1 and "unsafe owner or mode" in err, "verify refuses a group-writable key file")
    os.chmod(pub, 0o644)
    bad = os.path.join(keys, "broken.pub")
    write(bad, b"not a key\n")
    rc, _o, err = env.run("verify", good_path)
    check(rc == 1 and "not a key file" in err, "verify refuses a malformed trusted key file")
    os.unlink(bad)
    os.symlink("test.pub", os.path.join(keys, "link.pub"))
    rc, _o, err = env.run("verify", good_path)
    check(rc == 1, "verify refuses a symlinked key file")
    os.unlink(os.path.join(keys, "link.pub"))
    os.mkfifo(os.path.join(keys, "fifo.pub"))
    rc, _o, err = env.run("verify", good_path)
    check(rc == 1 and "not a regular file" in err,
          "verify refuses a FIFO in the key directory without waiting (regression)")
    os.unlink(os.path.join(keys, "fifo.pub"))
    rc, _o, _e = env.run("verify", good_path)
    check(rc == 0, "verify works again with the key directory repaired")
    empty_root = env.path("emptyroot")
    os.makedirs(empty_root)
    proc = subprocess.run([env.binary, "--root", empty_root, "verify", good_path],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    check(proc.returncode == 1 and b"unknown key" in proc.stderr,
          "verify with no trusted keys refuses every package")

    sec, pubfile = env.path("new.sec"), env.path("new.pub")
    rc, _o, err = env.run("keygen", sec, pubfile, root=False)
    check(rc == 0, "keygen creates a key pair (%s)" % err.strip())
    if rc == 0:
        check(stat.S_IMODE(os.stat(sec).st_mode) == 0o600, "keygen: the secret key is 0600")
        check(stat.S_IMODE(os.stat(pubfile).st_mode) == 0o644, "keygen: the public key is 0644")
        seed = bytes.fromhex(open(sec).read().strip())
        check(open(pubfile).read() == ed25519.public_key(seed).hex() + "\n",
              "keygen: the public key matches the secret key")
        rc, _o, err = env.run("keygen", sec, env.path("x.pub"), root=False)
        check(rc == 1 and "exists" in err.lower(), "keygen refuses to overwrite a key")
        rc2, _o, _e = env.run("keygen", env.path("new2.sec"), env.path("new2.pub"), root=False)
        check(rc2 == 0 and open(env.path("new2.sec")).read() != open(sec).read(),
              "keygen: two key pairs differ")


VERSION_TABLE = [
    ("1.0", "1.0", "="), ("1.0", "1.1", "<"), ("1.1", "1.0", ">"), ("1.9", "1.10", "<"),
    ("1.10", "1.9", ">"), ("1.0", "1.0.1", "<"), ("1.0~rc1", "1.0", "<"),
    ("1.0", "1.0~rc1", ">"), ("1.0~rc1", "1.0~rc2", "<"), ("1.0~", "1.0", "<"),
    ("1.0", "1.0-1", "<"), ("1.0-1", "1.0+b", "<"), ("1.0+b", "1.0.1", "<"),
    ("1.0.1", "1.0a", "<"), ("1.0a", "1.1", "<"), ("1.0a", "1.0b", "<"),
    ("1.0a", "1.0aa", "<"), ("1.0A", "1.0a", "<"), ("1.0Z", "1.0a", "<"),
    ("2", "10", "<"), ("10", "9", ">"), ("100", "99", ">"), ("0", "0", "="),
    ("0", "1", "<"), ("1", "1.0", "<"), ("1.0-2", "1.0-10", "<"), ("1.0-10", "1.0-9", ">"),
    ("1.2.3", "1.2.3", "="), ("1.2.3", "1.2.4", "<"), ("1.2", "1.2a", "<"),
    ("1.2b", "1.2.0", ">"), ("1~a", "1~b", "<"), ("1~", "1~~", ">"), ("1~~", "1~", "<"),
    ("1-1", "1.1", "<"), ("1+1", "1-1", ">"), ("1+1", "1.1", "<"), ("3.0", "3.0+1", "<"),
    ("2024.12", "2024.9", ">"), ("18446744073709551616", "18446744073709551615", ">"),
    ("99999999999999999999999", "100000000000000000000000", "<"), ("1a1", "1a2", "<"),
    ("1a10", "1a9", ">"), ("1a", "1-", ">"), ("1.a", "1.1", "<"), ("1.0.0", "1.0", ">"),
    ("0.9.9", "1", "<"), ("5", "5~beta", ">"), ("5-0", "5", ">"), ("7.1", "7.1~", ">"),
    ("1.2-3", "1.2-3", "="), ("4.5.6", "4.5.6~", ">"),
]


def test_versions(env):
    for a, b, want in VERSION_TABLE:
        rc, out, _e = env.run("vercmp", a, b, root=False)
        check(rc == 0 and out == want + "\n", "vercmp %s %s is %s (got %r)" % (a, b, want, out))
    for bad in ["", "a1", "01", "1.01", "1 0", "1/0", "1_0", "1" * 65]:
        rc, _o, _e = env.run("vercmp", bad, "1", root=False) if bad else (1, "", "")
        check(rc == 1, "vercmp refuses the invalid version %r" % bad)


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    env = Env(argv[1], argv[2])
    good_path, good = test_builders(env)
    test_builder_refusals(env)
    test_reader_refusals(env, good_path, good)
    test_keys(env, good_path)
    test_versions(env)
    if FAILURES:
        print("sloppkg-test: FAIL (%d of %d checks)" % (len(FAILURES), CHECKS))
        return 1
    print("sloppkg-test: PASS (%d checks, %d version-table cases)" % (CHECKS, len(VERSION_TABLE)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
