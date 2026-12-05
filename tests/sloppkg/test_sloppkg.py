#!/usr/bin/env python3
"""Host tests for sloppkg (Stage 8, docs/SLOPPKG.md). Run by scripts/tests/sloppkg-test.sh.

Usage: test_sloppkg.py BUILD-DIR SLOPPKG-BINARY [fault-injection]

With fault-injection (the UBSan build, which has the SLOPPKG_FAIL_AT hook) every
install, upgrade and removal is also stopped after each of its steps.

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
        (signed([file_line("a" * 246, b"A")]), "a 246-byte component", "longer than 245"),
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


# ---- Stage 8 #4: install, upgrade, remove ------------------------------------------

def snapshot(top):
    """Every path below `top` with its type, mode and content, except the lock file."""
    state = {}
    for dirpath, dirnames, filenames in os.walk(top):
        for name in dirnames + filenames:
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, top)
            if rel == "var/lib/slop/pkg/lock":
                continue
            st = os.lstat(full)
            if stat.S_ISLNK(st.st_mode):
                state[rel] = ("link", os.readlink(full))
            elif stat.S_ISDIR(st.st_mode):
                state[rel] = ("dir", stat.S_IMODE(st.st_mode))
            else:
                with open(full, "rb") as handle:
                    state[rel] = ("file", stat.S_IMODE(st.st_mode),
                                  hashlib.sha256(handle.read()).hexdigest())
    return state


class Packages:
    def __init__(self, env):
        self.env = env
        self.count = 0

    def build(self, name, version, files, dirs=(), depends=(), conflicts=(), config=()):
        self.count += 1
        stage = staging_tree(self.env, "pkgstage-%d" % self.count, files, dirs)
        spec = self.env.path("pkg-%d.spec" % self.count)
        lines = ["name = " + name, "version = " + version, "arch = x86_64",
                 "summary = Test package " + name]
        lines += ["depends = " + d for d in depends] + ["conflicts = " + c for c in conflicts]
        lines += ["config = " + c for c in config]
        write(spec, ("\n".join(lines) + "\n").encode())
        out = self.env.path("%s-%s.slpkg" % (name, version))
        rc, _o, err = self.env.run("build", "-k", self.env.secret, "-o", out, spec, stage,
                                   root=False)
        if rc != 0:
            raise RuntimeError("cannot build %s %s: %s" % (name, version, err))
        return out


def fresh_root(env, name):
    root = env.path(name)
    keys = os.path.join(root, "etc/slop/pkg/keys")
    os.makedirs(keys)
    for rel in ("", "etc", "etc/slop", "etc/slop/pkg", "etc/slop/pkg/keys"):
        os.chmod(os.path.join(root, rel), 0o755)
    shutil.copy(os.path.join(HERE, "keys", "test.pub"), keys)
    os.chmod(os.path.join(keys, "test.pub"), 0o644)
    return root


def run_at(env, root, *args, fail_at=None):
    argv = [env.binary, "--root", root] + list(args)
    envp = dict(os.environ)
    if fail_at is not None:
        envp["SLOPPKG_FAIL_AT"] = str(fail_at)
    try:
        proc = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              timeout=60, env=envp)
    except subprocess.TimeoutExpired:
        return 124, "", "timed out after 60 s"
    return proc.returncode, proc.stdout.decode("latin-1"), proc.stderr.decode("latin-1")


def test_install(env, pk):
    hello1 = pk.build("hello", "1.0", {
        "bin/hello": (b"hello v1\n", 0o755), "bin/oldtool": (b"old\n", 0o700),
        "etc/hello.conf": (b"greeting = v1\n", 0o644),
        "share/hello/readme": (b"read me\n", 0o644)}, config=["etc/hello.conf"])
    hello2 = pk.build("hello", "2.0", {
        "bin/hello": (b"hello v2\n", 0o755), "etc/hello.conf": (b"greeting = v2\n", 0o640),
        "share/hello/readme": (b"read me 2\n", 0o644), "share/hello/new": (b"n\n", 0o600)},
        config=["etc/hello.conf"])
    root = fresh_root(env, "inst")
    os.makedirs(os.path.join(root, "etc/existing"))
    rc, out, err = run_at(env, root, "install", hello1)
    check(rc == 0 and out == "installed hello 1.0\n", "install: hello 1.0 (%s)" % err.strip())
    st = os.stat(os.path.join(root, "bin/oldtool"))
    check(stat.S_IMODE(st.st_mode) == 0o700, "install: the manifest mode is applied")
    check(open(os.path.join(root, "bin/hello"), "rb").read() == b"hello v1\n",
          "install: file contents")
    check(run_at(env, root, "list")[1] == "hello 1.0\n", "list after install")
    rc, out, _e = run_at(env, root, "files", "hello")
    check(out == "/bin/\n/bin/hello\n/bin/oldtool\n/etc/\n/etc/hello.conf\n/share/\n"
                 "/share/hello/\n/share/hello/readme\n", "files lists the package paths")
    check(run_at(env, root, "owner", "/bin/hello")[1] == "hello\n", "owner of a file")
    rc, _o, err = run_at(env, root, "owner", "/bin/none")
    check(rc == 1 and "not owned" in err, "owner of an unowned path fails")
    rc, _o, err = run_at(env, root, "owner", "../etc")
    check(rc == 1 and "not a valid package path" in err, "owner refuses a hostile path")
    created = open(os.path.join(root, "var/lib/slop/pkg/created-dirs")).read()
    check(created == "bin\nshare\nshare/hello\n", "created-dirs lists only the new directories "
          "(%r)" % created)
    check(not os.path.exists(os.path.join(root, "var/lib/slop/pkg/journal")),
          "no journal is left after a transaction")
    rc, _o, err = run_at(env, root, "install", hello1)
    check(rc == 1 and "use upgrade" in err, "install refuses an installed package")
    rc, _o, err = run_at(env, root, "upgrade", hello1)
    check(rc == 1 and "not newer" in err, "upgrade refuses the same version")

    # Upgrade: unmodified config replaced; modified config kept with .slpkgnew.
    unmodified = env.path("inst-unmodified")
    shutil.copytree(root, unmodified, symlinks=True)
    rc, out, err = run_at(env, unmodified, "upgrade", hello2)
    check(rc == 0 and out == "upgraded hello 1.0 -> 2.0\n", "upgrade: hello 2.0")
    check(open(os.path.join(unmodified, "etc/hello.conf"), "rb").read() == b"greeting = v2\n"
          and stat.S_IMODE(os.stat(os.path.join(unmodified, "etc/hello.conf")).st_mode) == 0o640,
          "upgrade replaces an unmodified config file")
    check(not os.path.exists(os.path.join(unmodified, "bin/oldtool")),
          "upgrade removes a file the new version dropped")
    check(os.path.exists(os.path.join(unmodified, "share/hello/new")), "upgrade adds new files")
    write(os.path.join(root, "etc/hello.conf"), b"greeting = local\n")
    rc, out, err = run_at(env, root, "upgrade", hello2)
    check(rc == 0 and "kept modified config file etc/hello.conf" in err,
          "upgrade reports the kept config file")
    check(open(os.path.join(root, "etc/hello.conf"), "rb").read() == b"greeting = local\n",
          "upgrade keeps a modified config file")
    check(open(os.path.join(root, "etc/hello.conf.slpkgnew"), "rb").read() ==
          b"greeting = v2\n", "upgrade writes the new config as .slpkgnew")

    # Remove: everything of the package, sloppkg-created directories, nothing else.
    rc, out, err = run_at(env, unmodified, "remove", "hello")
    check(rc == 0 and out == "removed hello 2.0\n", "remove hello")
    left = sorted(snapshot(unmodified))
    check(left == ["etc", "etc/existing", "etc/slop", "etc/slop/pkg", "etc/slop/pkg/keys",
                   "etc/slop/pkg/keys/test.pub", "var", "var/lib", "var/lib/slop",
                   "var/lib/slop/pkg", "var/lib/slop/pkg/cache",
                   "var/lib/slop/pkg/created-dirs", "var/lib/slop/pkg/installed"],
          "remove leaves exactly the pre-existing tree and the database (%r)" % left)
    rc, _o, err = run_at(env, root, "remove", "hello")
    check(rc == 0 and "kept modified config file etc/hello.conf" in err and
          os.path.exists(os.path.join(root, "etc/hello.conf")),
          "remove keeps a modified config file")
    rc, _o, err = run_at(env, root, "remove", "hello")
    check(rc == 1 and "not installed" in err, "remove refuses a package that is not installed")


def test_install_refusals(env, pk):
    a = pk.build("alpha", "1.0", {"share/common/a": (b"a", 0o644), "bin/a": (b"a", 0o755)})
    b = pk.build("beta", "1.0", {"share/common/b": (b"b", 0o644), "bin/a": (b"b", 0o755)})
    c = pk.build("gamma", "1.0", {"share/common/c": (b"c", 0o644)})
    needs = pk.build("needy", "1.0", {"share/needy": (b"n", 0o644)},
                     depends=["alpha < 2", "gamma"])
    needs_new = pk.build("needy2", "1.0", {"share/needy2": (b"n", 0o644)},
                         depends=["alpha >= 2"])
    hater = pk.build("hater", "1.0", {"share/hater": (b"h", 0o644)}, conflicts=["alpha"])
    hated = pk.build("hated", "1.0", {"share/hated": (b"h", 0o644)})
    hater2 = pk.build("hater2", "1.0", {"share/hater2": (b"h", 0o644)}, conflicts=["hated < 2"])
    alpha2 = pk.build("alpha", "2.0", {"share/common/a": (b"a2", 0o644)})
    root = fresh_root(env, "refuse")
    check(run_at(env, root, "install", a)[0] == 0, "install alpha")

    def refused(args, what, needle):
        before = snapshot(root)
        rc, out, err = run_at(env, root, *args)
        check(rc == 1 and needle in err,
              "%s is refused (wanted %r, got %r)" % (what, needle, err.strip()))
        check(snapshot(root) == before, "%s leaves the root unchanged" % what)

    refused(["install", b], "a file owned by another package", "belongs to the installed package alpha")
    write(os.path.join(root, "share/common/c"), b"stray")
    refused(["install", c], "an unowned existing file", "exists and is not owned")
    os.unlink(os.path.join(root, "share/common/c"))
    refused(["install", needs], "a missing dependency", "depends on 'gamma', which is not installed")
    refused(["install", needs_new], "an unsatisfied version", "but alpha 1.0 is installed")
    refused(["install", hater], "a package that conflicts with an installed one",
            "conflicts with the installed alpha")
    check(run_at(env, root, "install", c)[0] == 0 and run_at(env, root, "install", needs)[0] == 0,
          "install gamma and the package that depends on alpha and gamma")
    refused(["remove", "alpha"], "removing a dependency", "the installed needy depends on alpha")
    check(run_at(env, root, "install", hater2)[0] == 0, "install hater2")
    refused(["install", hated], "a package an installed one conflicts with",
            "the installed hater2 conflicts with hated")
    refused(["upgrade", alpha2], "an upgrade that breaks a dependent",
            "would break the installed needy")
    refused(["upgrade", env.path("missing.slpkg")], "a missing package file", "missing.slpkg")
    refused(["upgrade", pk.build("zeta", "1.0", {"z": (b"z", 0o644)})],
            "upgrading a package that is not installed", "not installed; use install")

    # A tampered second file: the first one was already staged when the hash failed.
    good = pk.build("delta", "1.0", {"d/one": (b"1" * 1000, 0o644), "d/two": (b"2" * 1000, 0o644)})
    data = bytearray(open(good, "rb").read())
    data[-1] ^= 1
    bad = env.path("delta-bad.slpkg")
    write(bad, bytes(data))
    refused(["install", bad], "a package whose second file is damaged", "SHA-256 mismatch")
    check(not os.path.exists(os.path.join(root, "var/lib/slop/pkg/journal")),
          "a refused install leaves no journal")

    # Symlinks in the target tree are never followed.
    outside = env.path("outside")
    os.makedirs(outside)
    os.symlink(outside, os.path.join(root, "linkdir"))
    evil = pk.build("evil", "1.0", {"linkdir/x": (b"x", 0o644)})
    refused(["install", evil], "a symlinked directory in the target", "not a directory")
    check(os.listdir(outside) == [], "nothing was written through the symlink")
    os.unlink(os.path.join(root, "linkdir"))
    os.makedirs(os.path.join(root, "real"))
    os.symlink(outside, os.path.join(root, "real/sub"))
    evil2 = pk.build("evil2", "1.0", {"real/sub/x": (b"x", 0o644)})
    refused(["install", evil2], "a symlink deeper in the path", "not a directory")
    evil3 = pk.build("evil3", "1.0", {"real/x": (b"x", 0o644)})
    os.symlink(outside, os.path.join(root, "real2"))
    write(os.path.join(outside, "y"), b"outside file")
    refused(["install", pk.build("evil4", "1.0", {"real2/y": (b"y", 0o644)})],
            "a file below a symlinked directory", "not a directory")
    check(open(os.path.join(outside, "y"), "rb").read() == b"outside file",
          "the file behind the symlink is untouched")
    os.unlink(os.path.join(outside, "y"))
    check(run_at(env, root, "install", evil3)[0] == 0,
          "a package next to the symlink, in a real directory, installs")
    check(os.listdir(outside) == [], "nothing was written through the deeper symlink")
    write(os.path.join(root, "notadir"), b"file")
    refused(["install", pk.build("nd", "1.0", {"notadir/x": (b"x", 0o644)})],
            "a file where a directory is needed", "exists and is not a directory")

    # A second sloppkg fails at once while the lock is held.
    import fcntl
    with open(os.path.join(root, "var/lib/slop/pkg/lock"), "r+") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        refused(["remove", "gamma"], "a second writer", "another sloppkg is running")
        rc, _o, err = run_at(env, root, "list")
        check(rc == 1 and "another sloppkg is running" in err, "list while a writer runs")

    # The database is trusted only with a safe mode.
    inst = os.path.join(root, "var/lib/slop/pkg/installed/alpha")
    os.chmod(inst, 0o666)
    rc, _o, err = run_at(env, root, "list")
    check(rc == 1 and "safe owner" in err, "a world-writable database file is refused")
    os.chmod(inst, 0o644)
    with open(inst, "ab") as handle:
        handle.write(b"garbage\n")
    rc, _o, err = run_at(env, root, "list")
    check(rc == 1 and "installed/alpha" in err, "a damaged database entry is refused")


def test_shared_dirs(env, pk):
    root = fresh_root(env, "shared")
    one = pk.build("one", "1.0", {"opt/shared/one": (b"1", 0o644)})
    two = pk.build("two", "1.0", {"opt/shared/two": (b"2", 0o644)})
    check(run_at(env, root, "install", one, two)[0] == 0, "install two packages sharing a directory")
    check(run_at(env, root, "owner", "opt/shared")[1] == "one two\n",
          "owner lists every package of a shared directory")
    run_at(env, root, "remove", "one")
    check(os.path.isdir(os.path.join(root, "opt/shared")),
          "a directory another package lists is kept")
    run_at(env, root, "remove", "two")
    check(not os.path.exists(os.path.join(root, "opt")),
          "the shared directory goes with its last package")


def test_interrupted(env, pk):
    """Stop each transaction after every step; the result must be the old or new state."""
    v1 = pk.build("crash", "1.0", {"bin/crash": (b"one\n", 0o755), "etc/crash.conf":
                                   (b"c1\n", 0o644), "lib/crash/a": (b"a" * 3000, 0o644),
                                   "lib/crash/gone": (b"g\n", 0o644)},
                  config=["etc/crash.conf"])
    v2 = pk.build("crash", "2.0", {"bin/crash": (b"two\n", 0o755), "etc/crash.conf":
                                   (b"c2\n", 0o644), "lib/crash/a": (b"b" * 3000, 0o644),
                                   "lib/crash/new/x": (b"x\n", 0o600)},
                  config=["etc/crash.conf"])
    base = fresh_root(env, "crash-base")
    # The empty database is created by the first writing command, outside any
    # transaction; create it first so the "old" state includes it.
    check(run_at(env, base, "recover")[0] == 0 and
          os.path.isdir(os.path.join(base, "var/lib/slop/pkg/installed")),
          "recover on a fresh root creates the empty database")
    scenarios = []
    after_install = env.path("crash-after-install")
    shutil.copytree(base, after_install, symlinks=True)
    run_at(env, after_install, "install", v1)
    write(os.path.join(after_install, "etc/crash.conf"), b"local\n")
    after_upgrade = env.path("crash-after-upgrade")
    shutil.copytree(after_install, after_upgrade, symlinks=True)
    run_at(env, after_upgrade, "upgrade", v2)
    after_remove = env.path("crash-after-remove")
    shutil.copytree(after_upgrade, after_remove, symlinks=True)
    run_at(env, after_remove, "remove", "crash")
    scenarios = [("install", base, ["install", v1], after_install),
                 ("upgrade", after_install, ["upgrade", v2], after_upgrade),
                 ("remove", after_upgrade, ["remove", "crash"], after_remove)]
    for name, start, args, end in scenarios:
        old_state, new_state = snapshot(start), snapshot(end)
        if name == "install":
            # The install scenario's end state has the local config edit made afterwards.
            new_state["etc/crash.conf"] = ("file", 0o644, hashlib.sha256(b"c1\n").hexdigest())
        outcomes = {"old": 0, "new": 0}
        step = 0
        while True:
            step += 1
            work = env.path("crash-work")
            if os.path.exists(work):
                shutil.rmtree(work)
            shutil.copytree(start, work, symlinks=True)
            rc, _o, err = run_at(env, work, *args, fail_at=step)
            if rc == 0:
                break
            if rc != 99 or step > 200:
                check(False, "%s stopped at step %d exited %d (%s)" % (name, step, rc, err))
                break
            rc, _o, err = run_at(env, work, "list")
            check(rc == 0 and "interrupted transaction is pending" in err,
                  "%s step %d: list reports the pending transaction" % (name, step))
            rc, _o, err = run_at(env, work, "recover")
            state = snapshot(work)
            if state == old_state:
                outcomes["old"] += 1
                check(rc == 0 and "rolled back" in err,
                      "%s step %d: recover rolls back (%s)" % (name, step, err.strip()))
            elif state == new_state:
                outcomes["new"] += 1
                check(rc == 0 and "completed" in err,
                      "%s step %d: recover completes (%s)" % (name, step, err.strip()))
            else:
                diff = sorted(set(state.items()) ^ set(old_state.items()))[:4]
                check(False, "%s stopped at step %d is neither the old nor the new state: %r"
                      % (name, step, diff))
        check(snapshot(work) == new_state, "%s run to the end gives the new state" % name)
        check(outcomes["old"] > 0 and outcomes["new"] > 0,
              "%s: stops before and after the commit were both tested (%r, %d steps)"
              % (name, outcomes, step - 1))
        print("sloppkg-test: %s stopped at each of %d steps: %d rolled back, %d completed"
              % (name, step - 1, outcomes["old"], outcomes["new"]))


# ---- Stage 8 #5: repositories and dependency resolution ------------------------------

def make_index(text, seed=TEST_SEED):
    prefix = b"SLPIDX1\n" + struct.pack("<I", len(text))
    return prefix + ed25519.public_key(seed) + ed25519.sign(seed, prefix + text) + text


def write_repos_conf(root, text):
    path = os.path.join(root, "etc/slop/pkg/repos.conf")
    write(path, text.encode(), 0o644)


def test_repositories(env, pk):
    repo = env.path("repo")
    os.makedirs(repo)
    built = [
        pk.build("base", "1.0", {"lib/base/v": (b"1\n", 0o644)}),
        pk.build("base", "2.0", {"lib/base/v": (b"2\n", 0o644)}),
        pk.build("lib", "1.0", {"lib/lib/v": (b"lib\n", 0o644)}, depends=["base >= 1.0"]),
        pk.build("app", "1.0", {"bin/app": (b"app1\n", 0o755)}, depends=["lib"]),
        pk.build("app", "2.0", {"bin/app": (b"app2\n", 0o755)},
                 depends=["base >= 2", "lib"]),
        pk.build("cyca", "1.0", {"share/cyca": (b"a", 0o644)}, depends=["cycb"]),
        pk.build("cycb", "1.0", {"share/cycb": (b"b", 0o644)}, depends=["cyca"]),
        pk.build("loner", "1.0", {"share/loner": (b"l", 0o644)}, depends=["nothere"]),
        pk.build("greedy", "1.0", {"share/greedy": (b"g", 0o644)}, depends=["base > 5"]),
        pk.build("rival", "1.0", {"share/rival": (b"r", 0o644)}, conflicts=["base"]),
        pk.build("old", "1.0", {"share/old": (b"o", 0o644)}, depends=["base < 2"]),
        pk.build("pair", "1.0", {"share/pair": (b"p", 0o644)}, depends=["base < 2", "lib"]),
    ]
    for path in built:
        shutil.copy(path, repo)
    c_index, py_index = env.path("index-c.slpidx"), env.path("index-py.slpidx")
    rc, _o, err = env.run("index", "-k", env.secret, "-s", "5", "-o", c_index, repo, root=False)
    check(rc == 0, "index: sloppkg index builds (%s)" % err.strip())
    proc = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "scripts/slpkg.py"),
                           "index", "-k", env.secret, "-s", "5", "-o", py_index, repo],
                          stderr=subprocess.PIPE)
    check(proc.returncode == 0 and os.path.exists(c_index) and
          open(c_index, "rb").read() == open(py_index, "rb").read(),
          "index: C and Python indexes are byte-identical (%s)" % proc.stderr.decode().strip())
    index_bytes = open(c_index, "rb").read()
    text = index_bytes[108:].decode()
    check(text.startswith("format = 1\nserial = 5\npackage = app 1.0\nfile = app-1.0.slpkg "),
          "index: canonical order (name, then version)")
    check("package = base 1.0\n" in text and text.index("package = base 1.0") <
          text.index("package = base 2.0"), "index: versions in ascending order")
    shutil.copy(c_index, os.path.join(repo, "index.slpidx"))

    root = fresh_root(env, "reporoot")
    write_repos_conf(root, "# test repository\n\nrepo = main file://%s\n" % repo)
    rc, out, err = run_at(env, root, "update")
    check(rc == 0 and out == "main: serial 5, 12 packages\n", "update stores the index (%s%s)"
          % (out, err))
    stored = os.path.join(root, "var/lib/slop/pkg/repos/main")
    check(os.path.exists(stored) and open(stored, "rb").read() == index_bytes,
          "update keeps the signed index")
    rc, out, _e = run_at(env, root, "available")
    check(rc == 0 and "app 2.0 main\n" in out and out.count("\n") == 12, "available lists packages")

    def refused(args, what, needle):
        before = snapshot(root)
        rc, out, err = run_at(env, root, *args)
        check(rc == 1 and needle in err,
              "%s is refused (wanted %r, got %r)" % (what, needle, err.strip()))
        check(snapshot(root) == before, "%s leaves the root unchanged" % what)

    refused(["install", "cyca"], "a dependency cycle", "dependency cycle: cyca -> cycb -> cyca")
    refused(["install", "loner"], "a missing dependency", "no package nothere")
    refused(["install", "greedy"], "an unsatisfiable relation",
            "no version of base satisfies 'base > 5' (from greedy)")
    refused(["install", "nosuch"], "an unknown package", "no package nosuch")
    refused(["install", "pair", "app"], "relations no version can meet together",
            "no version of base satisfies 'base < 2' (from pair), 'base >= 2' (from app)")

    rc, out, err = run_at(env, root, "install", "app")
    check(rc == 0 and out == "installed base 2.0\ninstalled lib 1.0\ninstalled app 2.0\n",
          "install by name resolves the highest versions, dependencies first (%r %r)"
          % (out, err))
    check(run_at(env, root, "list")[1] == "app 2.0\nbase 2.0\nlib 1.0\n", "list after resolution")
    check(not os.listdir(os.path.join(root, "var/lib/slop/pkg/cache")),
          "the download cache is emptied")
    refused(["install", "rival"], "a conflict with an installed package",
            "rival 1.0 conflicts with base 2.0")
    refused(["install", "old"], "a relation an installed package cannot meet",
            "the installed base 2.0 does not satisfy 'base < 2' (from old)")
    refused(["install", "app"], "installing an installed package by name", "use upgrade")
    rc, out, _e = run_at(env, root, "upgrade")
    check(rc == 0 and out == "everything is up to date\n", "upgrade with nothing newer")

    # Upgrades by name and of everything.
    root2 = fresh_root(env, "reporoot2")
    write_repos_conf(root2, "repo = main file://%s\n" % repo)
    run_at(env, root2, "update")
    rc, out, err = run_at(env, root2, "install", built[0])
    check(rc == 0, "install base 1.0 from a file (%s)" % err.strip())
    rc, out, err = run_at(env, root2, "install", "lib")
    check(rc == 0 and out == "installed lib 1.0\n", "an installed dependency is kept")
    rc, out, err = run_at(env, root2, "upgrade", "base")
    check(rc == 0 and out == "upgraded base 1.0 -> 2.0\n", "upgrade by name (%s)" % err.strip())
    rc, out, err = run_at(env, root2, "upgrade", "base")
    check(rc == 1 and "no newer version of base" in err, "upgrade by name with nothing newer")

    # Index rollback, replay and tampering are refused; the stored index is kept.
    def refused_update(index, what, needle):
        shutil.copy(index if isinstance(index, str) else c_index, os.path.join(repo, "index.slpidx"))
        if not isinstance(index, str):
            write(os.path.join(repo, "index.slpidx"), index)
        before = open(stored, "rb").read()
        rc, _o, err = run_at(env, root, "update")
        check(rc == 1 and needle in err, "update refuses %s (wanted %r, got %r)"
              % (what, needle, err.strip()))
        check(open(stored, "rb").read() == before, "update keeps the stored index after %s" % what)

    older = env.path("index-4.slpidx")
    env.run("index", "-k", env.secret, "-s", "4", "-o", older, repo, root=False)
    refused_update(older, "an older serial", "older than the stored 5 (rollback refused)")
    replay = make_index(index_bytes[108:].replace(b"serial = 5", b"serial = 5", 1) +
                        b"package = zzz 1.0\nfile = zzz-1.0.slpkg 1 " + b"0" * 64 + b"\n")
    refused_update(replay, "the same serial with other contents", "unchanged but its contents differ")
    damaged = bytearray(index_bytes)
    damaged[200] ^= 1
    refused_update(bytes(damaged), "a damaged index", "bad index signature")
    refused_update(make_index(index_bytes[108:], OTHER_SEED), "an index signed by an unknown key",
                   "unknown key")
    refused_update(make_index(b"format = 1\nserial = 9\npackage = a 1\n"), "a malformed index",
                   "expected 'file = NAME SIZE SHA256'")
    refused_update(make_index(b"format = 1\nserial = 9\npackage = b 1\nfile = b.slpkg 1 " +
                              b"0" * 64 + b"\npackage = a 1\nfile = a.slpkg 1 " + b"0" * 64 + b"\n"),
                   "an unsorted index", "not sorted or repeat")
    refused_update(make_index(b"format = 1\nserial = 9\npackage = a 1\nfile = ../a.slpkg 1 " +
                              b"0" * 64 + b"\n"), "a hostile file name", "bad file name")
    newer = env.path("index-6.slpidx")
    env.run("index", "-k", env.secret, "-s", "6", "-o", newer, repo, root=False)
    shutil.copy(newer, os.path.join(repo, "index.slpidx"))
    rc, out, _e = run_at(env, root, "update")
    check(rc == 0 and out == "main: serial 6, 12 packages\n", "update accepts a newer serial")
    rc, out, _e = run_at(env, root, "update")
    check(rc == 0 and "(unchanged)" in out, "update accepts the same index again")

    # A package file that differs from the index, or whose manifest differs from it.
    root3 = fresh_root(env, "reporoot3")
    write_repos_conf(root3, "repo = main file://%s\n" % repo)
    run_at(env, root3, "update")
    good_base = open(os.path.join(repo, "base-2.0.slpkg"), "rb").read()
    impostor = pk.build("base", "2.0", {"lib/base/v": (b"3\n", 0o644)})
    check(len(open(impostor, "rb").read()) == len(good_base), "the impostor has the same size")
    shutil.copy(impostor, os.path.join(repo, "base-2.0.slpkg"))
    before = snapshot(root3)
    rc, _o, err = run_at(env, root3, "install", "base")
    check(rc == 1 and "differs from the index" in err and snapshot(root3) == before,
          "install refuses a package whose hash differs from the index (%s)" % err.strip())
    bigger = pk.build("base", "2.0", {"lib/base/v": (b"much longer\n", 0o644)})
    shutil.copy(bigger, os.path.join(repo, "base-2.0.slpkg"))
    rc, _o, err = run_at(env, root3, "install", "base")
    check(rc == 1 and "larger than" in err and snapshot(root3) == before,
          "install refuses a package larger than the index says (%s)" % err.strip())
    write(os.path.join(repo, "base-2.0.slpkg"), good_base)
    lying = index_bytes[108:].replace(b"package = lib 1.0\nfile = lib-1.0.slpkg", b"package = lib 1.0\nfile = lib-1.0.slpkg", 1)
    lines = lying.decode().split("\n")
    lines = [l for l in lines if l != "depends = base >= 1.0"]
    lines[1] = "serial = 100"
    lying_index = os.path.join(root3, "lying.slpidx")
    write(os.path.join(repo, "index.slpidx"), make_index(("\n".join(lines)).encode()))
    rc, _o, err = run_at(env, root3, "update")
    rc, _o, err = run_at(env, root3, "install", "lib")
    check(rc == 1 and "does not match its index entry" in err,
          "install refuses a package whose depends differ from the index (%s)" % err.strip())
    shutil.copy(newer, os.path.join(repo, "index.slpidx"))

    # repos.conf is checked.
    for text, what, needle in [
            ("repo = main\n", "a line without URL", "repos.conf:1"),
            ("repo = Main file:///x\n", "a bad repository name", "repos.conf:1: bad repository name"),
            ("# x\nrepo = a ftp://host/x\n", "an unknown URL scheme", "repos.conf:2: bad URL"),
            ("repo = a file://relative\n", "a relative file URL", "bad URL"),
            ("repo = a file:///x\nrepo = a file:///y\n", "a repeated name", "repeats"),
            ("repository = a file:///x\n", "an unknown key", "expected 'repo = NAME URL'")]:
        write_repos_conf(root3, text)
        rc, _o, err = run_at(env, root3, "update")
        check(rc == 1 and needle in err, "repos.conf: %s is refused (%r)" % (what, err.strip()))
    os.chmod(os.path.join(root3, "etc/slop/pkg/repos.conf"), 0o666)
    rc, _o, err = run_at(env, root3, "update")
    check(rc == 1 and "safe owner and mode" in err, "a world-writable repos.conf is refused")


# ---- Stage 8 #6: HTTP repositories -----------------------------------------------------

class RepoServer:
    """A loopback HTTP server for the repository directory, with misbehaving modes."""

    def __init__(self, directory):
        import socket
        import threading
        self.directory = directory
        self.mode = "length"
        self.tamper = None          # file name whose body gets one flipped byte
        self.requests = []
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.stop = False
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        import threading
        while not self.stop:
            try:
                conn, _addr = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.handle, args=(conn,), daemon=True).start()

    def handle(self, conn):
        import time
        try:
            conn.settimeout(30)
            data = b""
            while b"\r\n\r\n" not in data and len(data) < 65536:
                piece = conn.recv(4096)
                if not piece:
                    return
                data += piece
            head = data.split(b"\r\n\r\n")[0].decode("latin-1")
            self.requests.append(head)
            path = head.split(" ")[1]
            name = path.rsplit("/", 1)[-1]
            mode = self.mode
            if mode == "stall":
                time.sleep(15)
                return
            full = os.path.join(self.directory, name)
            if mode == "404" or not path.startswith("/repo/") or not os.path.isfile(full):
                conn.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
                return
            body = open(full, "rb").read()
            if self.tamper == name:
                body = bytearray(body)
                body[-1] ^= 1
                body = bytes(body)
            if mode == "length":
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\nServer: test\r\n\r\n"
                             % len(body) + body)
            elif mode == "chunked":
                out = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                for i in range(0, len(body), 97):
                    piece = body[i:i + 97]
                    out += b"%x;ext=1\r\n" % len(piece) + piece + b"\r\n"
                conn.sendall(out + b"0\r\nX-Trailer: yes\r\n\r\n")
            elif mode == "close":
                conn.sendall(b"HTTP/1.0 200 OK\r\n\r\n")
                for i in range(0, len(body), 50):
                    conn.sendall(body[i:i + 50])
            elif mode == "huge-length":
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n" + body)
            elif mode == "both":
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n"
                             b"Transfer-Encoding: chunked\r\n\r\n" % len(body) + body)
            elif mode == "short":
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n"
                             % len(body) + body[:-10])
            elif mode == "bad-chunk":
                conn.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n")
        except OSError:
            pass
        finally:
            conn.close()

    def close(self):
        self.stop = True
        self.sock.close()


def test_http(env, pk):
    import socket
    repo = env.path("repo")             # built by test_repositories
    server = RepoServer(repo)
    try:
        url = "http://127.0.0.1:%d/repo" % server.port
        for mode in ("length", "chunked", "close"):
            server.mode = mode
            root = fresh_root(env, "http-" + mode)
            write_repos_conf(root, "repo = net %s\n" % url)
            rc, out, err = run_at(env, root, "update")
            check(rc == 0 and out.startswith("net: serial 6, "),
                  "http %s: update (%r %r)" % (mode, out, err))
            rc, out, err = run_at(env, root, "install", "app")
            check(rc == 0 and out == "installed base 2.0\ninstalled lib 1.0\ninstalled app 2.0\n",
                  "http %s: install by name over HTTP (%r %r)" % (mode, out, err))
            app = os.path.join(root, "bin/app")
            check(os.path.exists(app) and open(app, "rb").read() == b"app2\n",
                  "http %s: the installed file" % mode)
        check(any(r.startswith("GET /repo/index.slpidx HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                               % server.port) for r in server.requests),
              "http: the request line and Host header")

        server.mode = "length"
        root = fresh_root(env, "http-bad")
        write_repos_conf(root, "repo = net %s\n" % url)
        check(run_at(env, root, "update")[0] == 0, "http: update before the refusals")

        def refused(args, what, needle):
            before = snapshot(root)
            rc, out, err = run_at(env, root, *args)
            check(rc == 1 and needle in err,
                  "http: %s is refused (wanted %r, got %r)" % (what, needle, err.strip()))
            check(snapshot(root) == before, "http: %s leaves the root unchanged" % what)

        server.tamper = "index.slpidx"
        refused(["update"], "a tampered index", "bad index signature")
        server.tamper = "base-2.0.slpkg"
        refused(["install", "base"], "a tampered package", "differs from the index")
        server.tamper = None
        for mode, what, needle in [
                ("404", "a 404", "the server answered 404"),
                ("huge-length", "a Content-Length over the limit", "larger than allowed"),
                ("both", "Content-Length with chunked", "both Content-Length and chunked"),
                ("short", "a body shorter than Content-Length", "closed before the body ended"),
                ("bad-chunk", "a malformed chunk size", "bad chunk size")]:
            server.mode = mode
            refused(["install", "base"], what, needle)
        server.mode = "stall"
        start = __import__("time").time()
        refused(["update"], "a stalled server", "did not answer within 10 s")
        check(__import__("time").time() - start < 30, "http: the stall is given up in time")
        server.mode = "length"

        write_repos_conf(root, "repo = net http://localhost:%d/repo\n" % server.port)
        refused(["update"], "a host name", "only numeric IPv4 hosts")
        probe = socket.socket()
        probe.bind(("127.0.0.1", 0))
        closed_port = probe.getsockname()[1]
        probe.close()
        write_repos_conf(root, "repo = net http://127.0.0.1:%d/repo\n" % closed_port)
        refused(["update"], "a closed port", "Connection refused")
        write_repos_conf(root, "repo = net http://127.0.0.1:0/repo\n")
        refused(["update"], "port 0", "bad port")
    finally:
        server.close()


def main(argv):
    if len(argv) not in (3, 4):
        print(__doc__, file=sys.stderr)
        return 2
    env = Env(argv[1], argv[2])
    fault = len(argv) == 4 and argv[3] == "fault-injection"
    good_path, good = test_builders(env)
    test_builder_refusals(env)
    test_reader_refusals(env, good_path, good)
    test_keys(env, good_path)
    test_versions(env)
    pk = Packages(env)
    test_install(env, pk)
    test_install_refusals(env, pk)
    test_shared_dirs(env, pk)
    test_repositories(env, pk)
    test_http(env, pk)
    if fault:
        test_interrupted(env, pk)
    if FAILURES:
        print("sloppkg-test: FAIL (%d of %d checks)" % (len(FAILURES), CHECKS))
        return 1
    print("sloppkg-test: PASS (%d checks, %d version-table cases)" % (CHECKS, len(VERSION_TABLE)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
