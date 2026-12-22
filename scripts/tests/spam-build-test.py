#!/usr/bin/env python3
"""Stage 8 #11 parts 3 and 4 (D-133, D-139): `spam build` and `spam package` on
the host, and build dependencies from repositories.

Runs `build/bin/spam-build-fixture`, the real command with a stand-in for the
build sandbox that never executes a build script (it follows plain instructions
in each unpacked source's `fake-install` file), plus `build/bin/spam` for what
needs no sandbox. Everything is written under BUILD/test/spam-build; sources are
served by a loopback HTTP server of Python's standard library.

Checks: every refusal of a recipe, an option, a source, a patch, the signing key,
the output and the tree a build leaves in $DESTDIR, each with its message and
with nothing written to the output directory or left in SPAM's build directory;
patches applied in their order; the fixed environment; byte-identical packages;
the build cache, its key and --no-cache; --install; spam package; injected
failures and kills at every checkpoint. Build dependencies (D-139) come from
local-directory and loopback HTTP repositories made with the real publisher
commands: what is shown to the build, the cache key, no profile touched, the
store objects and the commands that meet them afterwards, every refusal of the
trust path, hostile dependency content, the scope lock, and an injected error
and a kill at every checkpoint of a build with dependencies. The sandbox is
exercised by the QEMU suite run-test-spam-build.
"""
from contextlib import contextmanager
import functools
import gzip
import hashlib
import http.server
import io
import json
import fcntl
import os
from pathlib import Path
import select
import shutil
import socket
import ssl
import stat
import struct
import subprocess
import sys
import tarfile
import threading
import time

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
cli = build / "bin/spam"
fixture = build / "bin/spam-build-fixture"
scratch = build / "test/spam-build"
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
report = reports / f"spam-build-{stamp}.txt"


def remove_tree(path):
    """Remove a tree a killed build may have left with read-only directories."""
    if not path.exists():
        return
    path.chmod(0o700)
    for top, dirs, _ in os.walk(path):
        for d in dirs:
            if not os.path.islink(os.path.join(top, d)):
                os.chmod(os.path.join(top, d), 0o700)
    shutil.rmtree(path)


remove_tree(scratch)
scratch.mkdir(parents=True, mode=0o700)
home = scratch / "home"
home.mkdir(mode=0o700)
state = scratch / "state"
env = dict(os.environ, HOME=str(home))
for k in ["SPAM_TEST_STEP", "SPAM_TEST_KILL", "SPAM_TEST_HOLD"]:
    env.pop(k, None)
ROOT = os.geteuid() == 0
checks = 0
skipped = []
cases = 0


def check(ok, label):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(label)


def fresh(name):
    global cases
    cases += 1
    d = scratch / f"{cases:03d}-{name}"
    d.mkdir(mode=0o700)
    return d


SEED = bytes(range(32))
SEED2 = bytes(range(1, 33))
key = scratch / "key"
key.write_text(SEED.hex() + "\n")
key.chmod(0o600)
key2 = scratch / "key2"
key2.write_bytes(SEED2)
key2.chmod(0o600)


def spam(args, *, status=0, exe=fixture, root_state=True, cwd=None, extra_env=None):
    command = [str(exe), *map(str, args)]
    if root_state:
        command += ["--root", str(state)]
    e = dict(env, **(extra_env or {}))
    r = subprocess.run(command, cwd=cwd or scratch, env=e, capture_output=True, timeout=120)
    check(status is None or r.returncode == status,
          f"{command}: exit {r.returncode}, wanted {status}\n{r.stdout.decode(errors='replace')}\n{r.stderr.decode(errors='replace')}")
    return r


def err(r):
    return r.stderr.decode(errors="replace")


def tar_bytes(top, files, gz=False, extra_top=None):
    """files: {relative path: bytes or ('link', target) or ('dir',)}"""
    b = io.BytesIO()
    with tarfile.open(fileobj=b, mode="w", format=tarfile.PAX_FORMAT) as t:
        def add_dir(name):
            i = tarfile.TarInfo(name)
            i.type = tarfile.DIRTYPE
            i.mode = 0o755
            t.addfile(i)
        add_dir(top)
        if extra_top:
            add_dir(extra_top)
        for path, value in sorted(files.items()):
            name = f"{top}/{path}"
            if isinstance(value, tuple) and value[0] == "dir":
                add_dir(name)
            elif isinstance(value, tuple) and value[0] == "link":
                i = tarfile.TarInfo(name)
                i.type = tarfile.SYMTYPE
                i.linkname = value[1]
                t.addfile(i)
            else:
                i = tarfile.TarInfo(name)
                i.size = len(value)
                i.mode = 0o644
                t.addfile(i, io.BytesIO(value))
    data = b.getvalue()
    return gzip.compress(data, mtime=0) if gz else data


HEAD = """[package]
name = "{name}"
version = "{version}"
description = "test package"
license = "MIT"
maintainer = "tests"
architecture = [{arch}]

[dependencies]
runtime = []
build = [{build}]
optional = []
"""


def recipe(dirname, sources, *, name="hello", version="1.0", arch='"x86_64"', build_deps="",
           patches=None, options="", script="./build.sh", extra=""):
    """sources: list of (kind, filename, bytes, patch names, url override)."""
    d = fresh(dirname)
    r = d / "recipe"
    r.mkdir()
    (r / "build.sh").write_text("echo never run on the host\n")
    text = HEAD.format(name=name, version=version, arch=arch, build=build_deps)
    for kind, filename, data, plist, url in sources:
        digest = hashlib.sha256(data).hexdigest()
        text += "\n[[source]]\n"
        if kind == "file":
            (r / "sources").mkdir(exist_ok=True)
            (r / "sources" / filename).write_bytes(data)
            text += f'file = "{filename}"\n'
        else:
            (served / filename).write_bytes(data)
            text += f'url = "{url or base_url + "/" + filename}"\n'
        text += f'sha256 = "{digest}"\n'
        if plist:
            text += "patches = [" + ", ".join(f'"{p}"' for p in plist) + "]\n"
    text += f'\n[build]\nscript = "{script}"\n'
    if options:
        text += "\n[options]\n" + options
    text += extra
    (r / "package.toml").write_text(text)
    if patches:
        (r / "patches").mkdir()
        for pname, body in patches.items():
            (r / "patches" / pname).write_text(body)
    out = d / "out"
    out.mkdir()
    return d, r, out


def read_slpkg(path):
    data = Path(path).read_bytes()
    assert data[:8] == b"SLPKG\0\r\n"
    index_len, payload_len = struct.unpack("<QQ", data[16:32])
    index = json.loads(data[32:32 + index_len])
    payload = data[32 + index_len:32 + index_len + payload_len]
    files = {}
    for f in index["files"]:
        if f["kind"] == "file":
            files[f["path"]] = ("file", f["mode"], gzip.decompress(payload[f["offset"]:f["offset"] + f["length"]]))
        elif f["kind"] == "symlink":
            files[f["path"]] = ("symlink", f["mode"], f["target"])
        else:
            files[f["path"]] = ("dir", f["mode"], None)
    return index["package"], files


def build_dirs():
    p = state / "build"
    return sorted(p.iterdir()) if p.exists() else []


def nothing_left(out, label):
    check(not any(out.iterdir()), f"{label}: the output directory stays empty")
    check(build_dirs() == [], f"{label}: no build directory is left")


# A loopback HTTP server for http:// sources.
served = scratch / "served"
served.mkdir()


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=str(served)))
threading.Thread(target=server.serve_forever, daemon=True).start()
base_url = f"http://127.0.0.1:{server.server_address[1]}"

INSTALL = b"dir bin 755\ncopy hello.sh bin/hello 755\ndir share 755\nenv share/env\nsymlink hello bin/hi\n"
SRC = {"hello.sh": b"echo hello\n", "fake-install": INSTALL}
PATCH1 = "--- a/hello.sh\n+++ b/hello.sh\n@@ -1 +1 @@\n-echo hello\n+echo hello, patched\n"
PATCH2 = "--- a/hello.sh\n+++ b/hello.sh\n@@ -1 +1 @@\n-echo hello, patched\n+echo hello, patched twice\n"


def usage():
    d, r, out = recipe("usage", [("file", "hello-1.0.tar", tar_bytes("hello-1.0", SRC), [], None)])
    cases = [
        (["build", r], "build needs --sign-key FILE"),
        (["install", "--build", "hello"], "needs --sign-key FILE"),
        (["install", "--build", "hello", "--binary"], "choose one"),
        (["install", "hello", "--build", "--dry-run", "--sign-key", key], "does not accept"),
        (["install", "--binary", "./local.slpkg"], "require a repository"),
        (["install", "--build", "hello", "--with", "/tmp/file"], "require a repository"),
        (["build", "--binary", "hello"], "choose one"),
        (["install", "--binary", "hello", "--binary"], "duplicate --binary"),
        (["package", r], "package needs --sign-key FILE"),
        (["build", r, "--recipe", "--sign-key", key], "--recipe requires package"),
        (["build", r, "--sign-key", key, "--key", key], "--key is only valid for local install"),
        (["list", "--sign-key", key], "--sign-key requires build or package"),
        (["fetch-recipe", "hello", "--sign-key", key], "--sign-key requires build or package"),
        (["list", "--no-cache"], "--option, --no-cache, --install and --time-limit require build"),
        (["install", "x", "--install"], "--option, --no-cache, --install and --time-limit require build"),
        (["build", r, "--sign-key", key, "--time-limit", "0"], "--time-limit takes whole seconds"),
        (["build", r, "--sign-key", key, "--time-limit", "604801"], "--time-limit takes whole seconds"),
        (["build", r, "--sign-key", key, "--time-limit", "+5"], "--time-limit takes whole seconds"),
        (["build", r, "--sign-key", key, "--time-limit", "1", "--time-limit", "2"], "duplicate --time-limit"),
        (["build", r, "--sign-key", key, "--sign-key", key], "duplicate --sign-key"),
        (["build", r, "--sign-key", key, "--option", "lower=1"], "option lower: names are"),
        (["build", r, "--sign-key", key, "--option", "NOEQUALS"], "expected NAME=VALUE"),
        (["build", r, "--sign-key", key, "--option", "A=\x1b"], "printable ASCII"),
        (["build", r, "--sign-key", key, "--profile", "p"], "--profile with build requires --install"),
        (["build", r, "--sign-key", key, "--dry-run"], "--dry-run requires a mutation"),
        (["package", r, "--sign-key", key, "--profile", "p"], "do not apply to package"),
        (["build", "--sign-key", key], "wrong number of arguments"),
    ]
    for args, text in cases:
        res = spam(args, status=2, root_state=False)
        check(text in err(res), f"usage {args}: {err(res)}")
    nothing_left(out, "usage")


def success():
    d, r, out = recipe("success", [("file", "hello-1.0.tar.gz", tar_bytes("hello-1.0", SRC, gz=True), ["one.patch", "two.patch"], None)],
                       patches={"one.patch": PATCH1, "two.patch": PATCH2},
                       options='GREETING = "hi"\nLEVEL = "1"\n')
    res = spam(["build", r, "--sign-key", key, "--output", out, "--option", "LEVEL=2", "--json"])
    j = json.loads(res.stdout)
    pkg = out / "hello-1.0-x86_64.slpkg"
    check(j["package"] == f"{out}/hello-1.0-x86_64.slpkg" and pkg.exists() and not j["cached"], f"success: {j}")
    check(stat.S_IMODE(pkg.stat().st_mode) == 0o600, "success: the package file is created 0600")
    check(j["sha256"] == hashlib.sha256(pkg.read_bytes()).hexdigest(), "success: the reported SHA-256")
    meta, files = read_slpkg(pkg)
    check(meta.startswith((r / "package.toml").read_text()), "success: the recipe's text heads the metadata")
    check('\n[local-build]\ntarget = "x86_64"\n\n[local-build.options]\nGREETING = "hi"\nLEVEL = "2"\n' in meta, f"success: [local-build] {meta}")
    check(files["bin/hello"] == ("file", 0o755, b"echo hello, patched twice\n"), f"success: patches applied in order {files.get('bin/hello')}")
    check(files["bin/hi"] == ("symlink", 0o777, "hello") and files["bin"][0] == "dir", "success: link and directory")
    want_env = ["DESTDIR=/build/destdir", "HOME=/build/home", "LANG=C", "PATH=/bin", "SOURCE_DATE_EPOCH=0",
                "SPAM_OPT_GREETING=hi", "SPAM_OPT_LEVEL=2", "SPAM_TARGET=x86_64", "TMPDIR=/build/tmp", "TZ=UTC"]
    check(files["share/env"][2].decode().splitlines() == want_env, f"success: the fixed environment {files['share/env']}")
    log = err(res)
    check("stand-in: script=build.sh seconds=3600" in log, "success: script name and the one-hour default")
    check("stand-in: recipe input holds build.sh\n" in log, "success: the script's input directory holds only the script")
    check("stand-in: src holds hello-1.0\n" in log, "success: the source tree is src/NAME")
    check(SEED.hex() not in log and SEED.hex() not in meta and str(key) not in log, "success: no signing key material in the log or metadata")
    check(build_dirs() == [], "success: the build directory is removed")
    # Installable with the public key: verifies the signature.
    pub = scratch / "success.pub"
    pub.write_text(j["public_key"] + "\n")
    s2 = d / "state2"
    r2 = subprocess.run([str(cli), "install", str(pkg), "--key", str(pub), "--root", str(s2)], env=env, capture_output=True)
    check(r2.returncode == 0, f"success: the package installs with its public key: {r2.stderr}")
    check((s2 / "profiles/default/current/tree/bin/hello").read_bytes() == b"echo hello, patched twice\n", "success: installed content")
    # Reproducible: --no-cache twice gives the same bytes; the cache is not written.
    cache = state / "build-cache"
    before = sorted(cache.iterdir())
    o2 = d / "out2"
    o2.mkdir()
    o3 = d / "out3"
    o3.mkdir()
    a = spam(["build", r, "--sign-key", key, "--output", o2, "--option", "LEVEL=2", "--no-cache", "--json"])
    b = spam(["build", r, "--sign-key", key, "--output", o3, "--option", "LEVEL=2", "--no-cache", "--json"])
    check(json.loads(a.stdout)["cached"] is False and json.loads(b.stdout)["cached"] is False, "no-cache: rebuilt")
    check((o2 / pkg.name).read_bytes() == (o3 / pkg.name).read_bytes() == pkg.read_bytes(), "reproducible: three builds, identical bytes")
    check(sorted(cache.iterdir()) == before and len(before) == 1, "no-cache: the cache is neither read nor written")
    # Cached: a fourth build reuses the entry without running the stand-in.
    o4 = d / "out4"
    o4.mkdir()
    c = spam(["build", r, "--sign-key", key, "--output", o4, "--option", "LEVEL=2", "--json"])
    check(json.loads(c.stdout)["cached"] is True and "stand-in:" not in err(c), "cache: reused, nothing run")
    check((o4 / pkg.name).read_bytes() == pkg.read_bytes(), "cache: the same bytes")
    # Every input of the key changes it.
    def rebuilt(label, args, mutate=None, undo=None):
        o = fresh("out-" + label)
        if mutate:
            mutate()
        res = spam(["build", r, "--sign-key", args.get("key", key), "--output", o, *args.get("extra", ["--option", "LEVEL=2"]), "--json"])
        if undo:
            undo()
        check(json.loads(res.stdout)["cached"] is False, f"cache key: {label} changes it")
        return (o / pkg.name).read_bytes()
    toml_text = (r / "package.toml").read_text()
    level3 = rebuilt("option", {"extra": ["--option", "LEVEL=3"]})
    rebuilt("default", {"extra": []})
    rebuilt("signing key", {"key": key2})
    rebuilt("script", {}, lambda: (r / "build.sh").write_text("echo changed\n"), lambda: (r / "build.sh").write_text("echo never run on the host\n"))
    (r / "patches/two.patch").write_text(PATCH2.replace("twice", "twice!"))
    other_patch = rebuilt("patch text", {})
    (r / "patches/two.patch").write_text(PATCH2)
    rebuilt("package.toml", {}, lambda: (r / "package.toml").write_text(toml_text + "# a comment\n"), lambda: (r / "package.toml").write_text(toml_text))
    # The entry of this build (LEVEL=2): the only one after the first build.
    mine = before[0]
    check(mine.read_bytes() == pkg.read_bytes(), "cache: the entry holds this build's package")
    # Known limit (D-133 B9): a cache hit checks the signature and the metadata
    # (package.toml and [local-build]); the script and the patch bytes are not in
    # the metadata. An entry of a build with the same package.toml and options but
    # other patch bytes, placed under this build's key, is accepted. Pinned so that
    # a change to this is deliberate.
    mine.write_bytes(other_patch)
    o_swap = fresh("out-swapped")
    res = spam(["build", r, "--sign-key", key, "--output", o_swap, "--option", "LEVEL=2", "--json"])
    _, swapped = read_slpkg(o_swap / pkg.name)
    check(json.loads(res.stdout)["cached"] is True and swapped["bin/hello"][2] == b"echo hello, patched twice!\n",
          "cache, known limit: an entry with the same metadata but other patch bytes is accepted")
    mine.write_bytes(pkg.read_bytes())
    # An entry that cannot be used is an error that names it and says why; nothing
    # is removed, and --no-cache builds without reading or replacing it (agent's
    # choice, D-133 B9).
    remedy = "; remove it, or build with --no-cache (which neither reads nor replaces it)"
    def bad_entry(label, plant, why):
        mine.unlink()
        plant()
        o = fresh("out-bad-" + label)
        res = spam(["build", r, "--sign-key", key, "--output", o, "--option", "LEVEL=2", "--json"], status=1)
        e = json.loads(res.stderr)["error"]
        check(e == {"code": "build", "message": f"the build cache entry {mine} {why}{remedy}"}, f"cache, {label}: {e}")
        check(not any(o.iterdir()) and "stand-in:" not in err(res) and os.path.lexists(mine), f"cache, {label}: nothing written, run or removed")
        res = spam(["build", r, "--sign-key", key, "--output", o, "--option", "LEVEL=2", "--no-cache"])
        check((o / pkg.name).read_bytes() == pkg.read_bytes() and os.path.lexists(mine), f"cache, {label}: --no-cache builds and leaves the entry")
        if mine.is_dir() and not mine.is_symlink():
            mine.rmdir()
        else:
            mine.unlink()
        mine.write_bytes(pkg.read_bytes())
    flipped = bytearray(pkg.read_bytes())
    flipped[-1] ^= 1
    bad_entry("damaged", lambda: mine.write_bytes(bytes(flipped)),
              "does not verify with this signing key (it is damaged or was signed with another key)")
    # Validly signed, but another build's package (LEVEL=3): the metadata differs.
    bad_entry("metadata", lambda: mine.write_bytes(level3),
              "is not this recipe's package (its package.toml or [local-build] differs from this build's)")
    spare = d / "spare.slpkg"
    spare.write_bytes(pkg.read_bytes())
    bad_entry("symlink", lambda: mine.symlink_to(spare), "is a symbolic link, which spam does not follow")
    bad_entry("hard-link", lambda: os.link(spare, mine), "is not a single-link regular file of at most 128 MiB")
    bad_entry("directory", lambda: mine.mkdir(), "is not a single-link regular file of at most 128 MiB")
    # The output exists: refused before anything runs.
    res = spam(["build", r, "--sign-key", key, "--output", out, "--no-cache"], status=1)
    check("already exists" in err(res) and "stand-in:" not in err(res), "output: an existing package is never replaced")
    check(pkg.read_bytes() == (o2 / pkg.name).read_bytes(), "output: unchanged")
    # Default output: the working directory; --time-limit reaches the runner.
    res = spam(["build", "./recipe", "--sign-key", key, "--no-cache", "--time-limit", "5"], cwd=d)
    check((d / pkg.name).exists() and "seconds=5" in err(res), "output: the working directory by default; --time-limit")
    return pkg, j["public_key"]


def http_sources():
    data = tar_bytes("web-2.0", {"hello.sh": b"echo web\n", "fake-install": b"dir bin 755\ncopy hello.sh bin/web 755\n"}, gz=True)
    local = tar_bytes("extra-1", {"README": b"extra\n", "fake-install": b"file extra.txt 644 second source\n"})
    d, r, out = recipe("http", [("url", "web-2.0.tar.gz", data, [], None), ("file", "extra-1.tar", local, [], None)], name="web", version="2.0")
    res = spam(["build", r, "--sign-key", key, "--output", out])
    meta, files = read_slpkg(out / "web-2.0-x86_64.slpkg")
    check(files["bin/web"][2] == b"echo web\n" and files["extra.txt"][2] == b"second source\n", "http: a downloaded and a local source")
    check("stand-in: src holds extra-1 web-2.0" in err(res), "http: each source in its own src/NAME")
    # Wrong content on the server: refused after the download, before anything runs.
    (served / "web-2.0.tar.gz").write_bytes(data + b"x")
    out2 = fresh("http-bad")
    res = spam(["build", r, "--sign-key", key, "--output", out2, "--no-cache"], status=1)
    check("does not have the SHA-256" in err(res) and "stand-in:" not in err(res), f"http: a wrong SHA-256 is refused {err(res)}")
    nothing_left(out2, "http: wrong SHA-256")
    (served / "web-2.0.tar.gz").unlink()
    res = spam(["build", r, "--sign-key", key, "--output", out2, "--no-cache"], status=1)
    sys.path.insert(0, str(root / "tests/spam"))
    import httpfixture
    check("downloading" in err(res) and httpfixture.answered_status(err(res), 404), f"http: a missing file is refused {err(res)}")
    nothing_left(out2, "http: missing file")
    # Nothing listens: refused.
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    d, r, out = recipe("http-closed", [("url", "web-2.0.tar.gz", data, [], f"http://127.0.0.1:{port}/web-2.0.tar.gz")], name="web", version="2.0")
    res = spam(["build", r, "--sign-key", key, "--output", out, "--no-cache"], status=1)
    check("downloading" in err(res), "http: an unreachable server is refused")
    nothing_left(out, "http: unreachable")


def refusals():
    good = tar_bytes("hello-1.0", SRC)
    def case(label, text_in_error, *, sources=None, mutate=None, args=(), status=1, **kw):
        d, r, out = recipe(label, sources or [("file", "hello-1.0.tar", good, [], None)], **kw)
        if mutate:
            mutate(r)
        res = spam(["build", r, "--sign-key", key, "--output", out, "--no-cache", *args], status=status)
        check(text_in_error in err(res), f"refused {label}: {err(res)}")
        check("stand-in:" not in err(res), f"refused {label}: nothing ran")
        check("Io(" not in err(res) and "{ " not in err(res), f"refused {label}: no internal error text {err(res)}")
        check(b"\x1b" not in res.stderr and b"\x07" not in res.stderr, f"refused {label}: no control byte on standard error {res.stderr!r}")
        nothing_left(out, label)
    def toml_edit(old, new):
        def f(r):
            p = r / "package.toml"
            t = p.read_text()
            assert old in t, (old, t)
            p.write_text(t.replace(old, new))
        return f
    case("https", "https:// sources require --ca FILE", mutate=toml_edit('file = "hello-1.0.tar"', 'url = "https://example.com/hello-1.0.tar"'))
    case("build-deps", "this scope has no repository configured", build_deps='"cc"')
    case("two-archs", "exactly one entry", arch='"x86_64", "aarch64"')
    case("local-build", "[local-build] is written by spam build", extra='\n[local-build]\ntarget = "x86_64"\n')
    case("unknown-table", "unknown top-level key or table 'install'", extra="\n[install]\nx = 1\n")
    # Keys are recipe text too: one holding an escape sequence is shown escaped.
    case("escape-table", "spam: package.toml: unknown top-level key or table '\\x1b]0;PWNED\\x07' (",
         extra='\n["\\u001b]0;PWNED\\u0007"]\nx = 1\n')
    case("escape-option", "spam: option \\x1b[2J: names are", options='"\\u001b[2J" = "x"\n')
    case("not-toml", "package.toml: line", mutate=lambda r: (r / "package.toml").write_text("[package\n"))
    case("no-toml", "package.toml is missing", mutate=lambda r: (r / "package.toml").unlink())
    case("toml-link", "package.toml is a symbolic link", mutate=lambda r: ((r / "package.toml").rename(r / "real.toml"), (r / "package.toml").symlink_to("real.toml")))
    case("script-missing", "the build script build.sh is missing", mutate=lambda r: (r / "build.sh").unlink())
    case("script-link", "the build script build.sh is a symbolic link", mutate=lambda r: ((r / "build.sh").unlink(), (r / "build.sh").symlink_to("/bin/sh")))
    case("script-dotdot", "[build] script", script="../build.sh")
    case("sha", "does not have the SHA-256", mutate=lambda r: (r / "sources/hello-1.0.tar").write_bytes(good + b"\0" * 512))
    case("source-missing", "sources/hello-1.0.tar) is missing", mutate=lambda r: (r / "sources/hello-1.0.tar").unlink())
    case("sources-link", "no sources/ directory", mutate=lambda r: ((r / "sources").rename(r / "s2"), (r / "sources").symlink_to("s2")))
    case("patch-missing", "patches/nope.patch is missing", sources=[("file", "hello-1.0.tar", good, ["nope.patch"], None)], patches={"x": ""})
    case("no-patches-dir", "no patches/ directory", sources=[("file", "hello-1.0.tar", good, ["nope.patch"], None)])
    case("option-undeclared", "the recipe declares no such option", args=["--option", "NOPE=1"])
    case("option-twice", "given twice", args=["--option", "A=1", "--option", "A=2"], options='A = "0"\n')
    case("patch-order", "spam: source 1: patch two.patch does not apply: hello.sh: hunk 1 does not match the file at its stated lines\n", sources=[("file", "hello-1.0.tar", good, ["two.patch", "one.patch"], None)],
         patches={"one.patch": PATCH1, "two.patch": PATCH2})
    case("two-tops", "exactly one top-level directory", sources=[("file", "hello-1.0.tar", tar_bytes("hello-1.0", SRC, extra_top="other"), [], None)])
    case("escape", "spam: source 1: refused archive: a symbolic link is absolute, malformed or leads outside the archive\n", sources=[("file", "hello-1.0.tar", tar_bytes("hello-1.0", {"l": ("link", "../../x")}), [], None)])
    case("same-top", "already unpacked src/hello-1.0", sources=[("file", "hello-1.0.tar", good, [], None),
                                                               ("file", "hello-copy.tar", tar_bytes("hello-1.0", {"x": b"y"}), [], None)])
    case("mislabelled", "spam: source 1: not a valid .tar.gz archive: the gzip header is invalid\n", sources=[("file", "hello-1.0.tar.gz", good, [], None)])
    case("patch-through-link", "spam: source 1: patch m.patch does not apply: l/a: a directory on the way is a symbolic link or not a directory\n",
         sources=[("file", "hello-1.0.tar", tar_bytes("hello-1.0", {"real": ("dir",), "real/a": b"x\n", "l": ("link", "real")}), ["m.patch"], None)],
         patches={"m.patch": "--- a/l/a\n+++ b/l/a\n@@ -1 +1 @@\n-x\n+y\n"})
    case("patch-garbage", "spam: source 1: patch m.patch is refused at line 1: a line that is not part of a diff\n",
         sources=[("file", "hello-1.0.tar", good, ["m.patch"], None)], patches={"m.patch": "From: someone\n"})
    case("long-name", "longer than 255 bytes", name="n" * 128, version="1" * 125)
    # The package's metadata is package.toml plus the [local-build] table a build
    # adds; over D-096's 65,536 bytes it is refused before any source is read or
    # anything runs, with that reason. Exactly 65,536 bytes builds.
    def padded(total, options=None):
        def f(r):
            p = r / "package.toml"
            t = p.read_text()
            added = len('\n[local-build]\ntarget = "x86_64"\n')
            if options:
                added += len("\n[local-build.options]\n") + sum(len(f'{k} = "{v}"\n') for k, v in options.items())
            p.write_text(t + "#" * (total - added - len(t) - 1) + "\n")
        return f
    case("metadata-size", "spam: package.toml and the [local-build] table spam build adds come to 65,537 bytes; package metadata is at most 65,536 bytes (D-096)\n",
         mutate=padded(65537))
    case("metadata-size-option", "come to 65,537 bytes", mutate=padded(65537, {"LEVEL": "12"}), args=["--option", "LEVEL=12"], options='LEVEL = "1"\n')
    d, r, out = recipe("metadata-limit", [("file", "hello-1.0.tar", good, [], None)])
    padded(65536)(r)
    spam(["build", r, "--sign-key", key, "--output", out, "--no-cache"])
    meta, _ = read_slpkg(out / "hello-1.0-x86_64.slpkg")
    check(len(meta.encode()) == 65536, f"metadata-limit: exactly 65,536 bytes build {len(meta.encode())}")
    case("recipe-missing", "does not exist", mutate=lambda r: shutil.rmtree(r))
    case("recipe-unreadable", "/recipe cannot be opened: permission denied\n", mutate=lambda r: r.chmod(0o000))
    case("toml-unreadable", "spam: package.toml cannot be read: permission denied\n", mutate=lambda r: (r / "package.toml").chmod(0o000))
    # Key refusals.
    bad = scratch / "badkeys"
    bad.mkdir()
    for label, data, mode, message in [
        ("short", b"x" * 31, 0o600, "32-byte Ed25519 seed"),
        ("upper", (SEED.hex().upper() + "\n").encode(), 0o600, "32-byte Ed25519 seed"),
        ("keyfile-header", b"x" * 32 + SEED.hex().encode() + b"\n", 0o600, "32-byte Ed25519 seed"),
        ("header-only", b"slopinux-ed25519-private-key-v1\n", 0o600, "key-file header"),
        ("group-readable", SEED, 0o640, "readable by nobody else"),
        ("executable", SEED, 0o700, "chmod 600"),
        ("setuid", SEED, 0o4600, "chmod 600"),
        ("large", b"0" * 200, 0o600, "too large"),
    ]:
        p = bad / label
        p.write_bytes(data)
        p.chmod(mode)
        d, r, out = recipe("key-" + label, [("file", "hello-1.0.tar", good, [], None)])
        res = spam(["build", r, "--sign-key", p, "--output", out], status=1)
        check(message in err(res) and "stand-in:" not in err(res), f"key {label}: {err(res)}")
        nothing_left(out, "key " + label)
    # A public key file renamed to .pub must not become a seed after chmod 600.
    public = bad / "key.pub"
    public.write_bytes((SEED.hex() + "\n").encode())
    public.chmod(0o600)
    d, r, out = recipe("key-public-suffix", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", public, "--output", out], status=1)
    check("public key" in err(res) and "stand-in:" not in err(res), f"key public suffix: {err(res)}")
    nothing_left(out, "key public suffix")
    # The publisher commands refuse a key inside a repository; build/package
    # must use the same key-hygiene rule.
    repo_key = bad / "key-in-repo"
    repo_key.mkdir()
    shutil.copy2(role_key("package-keyfile"), repo_key / "key")
    (repo_key / "repository.json").write_text("{}")
    d, r, out = recipe("key-in-repo", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", repo_key / "key", "--output", out], status=1)
    check("repository directory" in err(res) and "stand-in:" not in err(res), f"key in repo: {err(res)}")
    nothing_left(out, "key in repo")
    state_key = bad / "key-in-state"
    state_key.mkdir()
    shutil.copy2(role_key("package-keyfile"), state_key / "key")
    (state_key / ".lock").write_text("")
    (state_key / "profiles").mkdir()
    d, r, out = recipe("key-in-state", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", state_key / "key", "--output", out], status=1)
    check("SPAM state directory" in err(res) and "stand-in:" not in err(res), f"key in state: {err(res)}")
    nothing_left(out, "key in state")
    missing_parent = bad / "absent" / "key"
    d, r, out = recipe("key-missing-parent", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", missing_parent, "--output", out], status=1)
    check(f"the signing key file {missing_parent} does not exist" in err(res) and "stand-in:" not in err(res),
          f"key missing parent: {err(res)}")
    nothing_left(out, "key missing parent")
    link = bad / "link"
    link.symlink_to(key)
    d, r, out = recipe("key-link", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", link, "--output", out], status=1)
    check("stand-in:" not in err(res), "key: a symbolic link is not followed")
    check(err(res) == f"spam: the signing key file {link} is a symbolic link, which spam does not follow\n", f"key: link message {err(res)}")
    nothing_left(out, "key link")


def keyfile_build():
    """D-146: the 97-byte key file signs a build as it signs a package."""
    keyfile = role_key("package-keyfile")
    src = {"hello.sh": b"echo built\n", "fake-install": b"dir bin 755\ncopy hello.sh bin/hello 755\n"}
    d, r, out = recipe("keyfile-build", [("file", "hello-1.0.tar", tar_bytes("hello-1.0", src), [], None)])
    res = spam(["build", r, "--sign-key", keyfile, "--output", out, "--json"])
    j = json.loads(res.stdout)
    check(j["public_key"] == (role_keys / "package-keyfile.pub").read_text().strip(),
          f"build keyfile: public key {j['public_key']}")
    check((out / "hello-1.0-x86_64.slpkg").exists(), "build keyfile: output exists")


def runs():
    def with_install(label, lines):
        src = {"hello.sh": b"x\n", "fake-install": lines}
        return recipe(label, [("file", "h-1.tar", tar_bytes("h-1", src), [], None)])
    for label, lines, text in [
        ("exit", b"exit 3\n", "failed with exit status 3"),
        ("signal", b"signal 9\n", "ended by signal 9"),
        ("timeout", b"timeout\n", "time limit of 3600 seconds"),
        ("empty", b"", "$DESTDIR is empty"),
        ("absolute-link", b"symlink /etc/passwd evil\n", "absolute or leads outside"),
        ("escaping-link", b"symlink ../../x evil\n", "absolute or leads outside"),
        ("setuid", b"file su 4755 x\n", "set-user-ID"),
        ("sticky-dir", b"dir t 1777\n", "sticky"),
    ]:
        d, r, out = with_install(label, lines)
        res = spam(["build", r, "--sign-key", key, "--output", out], status=1)
        check(text in err(res), f"run {label}: {err(res)}")
        nothing_left(out, "run " + label)
        check(not (state / "build-cache").exists() or all(p.stat().st_size for p in (state / "build-cache").iterdir()), f"run {label}: no cache entry")
    # The log is shown with control bytes escaped.
    d, r, out = with_install("log", b"log hello \\e[2J world\nfile f 644 x\n")
    res = spam(["build", r, "--sign-key", key, "--output", out])
    check(b"\x1b" not in res.stderr and "hello \\x1b[2J world" in err(res), "log: control bytes are shown escaped")


def hold_build(label, r, out, sign_key, at_hold, extra=("--no-cache",)):
    """Run a build held just before the stand-in runs, call at_hold(build
    directory), let it go on; returns (exit status, the rest of standard error)."""
    cmd = [str(fixture), "build", str(r), "--sign-key", str(sign_key), "--output", str(out), *extra, "--root", str(state)]
    p = subprocess.Popen(cmd, env=dict(env, SPAM_TEST_HOLD="build-run"), stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=scratch)
    while True:
        line = p.stderr.readline().decode()
        if not line or line.startswith("fault-hold:"):
            break
    dirs = build_dirs()
    check(len(dirs) == 1, f"{label}: one build directory while held")
    at_hold(dirs[0])
    p.stdin.write(b"x")
    p.stdin.close()
    rest = p.stderr.read().decode()
    p.wait(60)
    p.stdout.close()
    p.stderr.close()
    return p.returncode, rest


def key_changed():
    """The signing key file is read again before signing; a different key there
    fails the build (D-133 B15): nothing is written to the output or the cache."""
    d, r, out = recipe("key-changed", [("file", "h-1.tar", tar_bytes("h-1", {"fake-install": b"file ok 644 x\n"}), [], None)])
    changing = d / "key"
    changing.write_bytes(SEED)
    changing.chmod(0o600)
    cache = state / "build-cache"
    before = sorted(cache.iterdir()) if cache.exists() else []
    status, rest = hold_build("key-changed", r, out, changing, lambda _: changing.write_bytes(SEED2), extra=())
    check(status == 1 and "spam: the signing key file changed during the build" in rest, f"key changed: {rest}")
    nothing_left(out, "key changed")
    check((sorted(cache.iterdir()) if cache.exists() else []) == before, "key changed: no cache entry is written")
    # The same file holding the same key again: the build goes through.
    status, rest = hold_build("key-unchanged", r, out, changing, lambda _: changing.write_bytes(SEED2), extra=("--no-cache",))
    check(status == 0 and (out / "hello-1.0-x86_64.slpkg").exists(), f"key unchanged: {rest}")


def hostile_destdir():
    """Hold the build before the stand-in runs and plant what a script could leave."""
    def held(label, plant, text, install=b"file ok 644 x\n"):
        d, r, out = recipe(label, [("file", "h-1.tar", tar_bytes("h-1", {"fake-install": install}), [], None)])
        def at_hold(work):
            area = work / "area"
            plant(area / "destdir", area)
        status, rest = hold_build(label, r, out, key, at_hold)
        check(status == 1 and text in rest, f"{label}: {rest}")
        nothing_left(out, label)
    held("hardlink", lambda dd, a: ((dd / "a").write_text("a"), os.link(dd / "a", dd / "b")), "is a hard link")
    held("fifo", lambda dd, a: os.mkfifo(dd / "p"), "device, FIFO or socket")
    def sock(dd, a):
        # A socket node without bind(): sun_path is limited to 108 bytes and this
        # path grows with the checkout path (issue #190). mknod needs no privilege.
        os.mknod(dd / "s", stat.S_IFSOCK | 0o600)
    held("socket", sock, "device, FIFO or socket")
    held("setgid", lambda dd, a: ((dd / "g").write_text("g"), os.chmod(dd / "g", 0o2755)), "set-group-ID")
    held("non-utf8", lambda dd, a: open(os.path.join(bytes(dd), b"\xff"), "wb").close(), "not UTF-8")
    held("control-name", lambda dd, a: (dd / "a\nb").write_text("x"), "not a valid package path")
    # A name with a terminal escape sequence is shown escaped as the log is
    # (D-133): standard error holds no ESC or BEL byte.
    d, r, out = recipe("escape-name", [("file", "h-1.tar", tar_bytes("h-1", {"fake-install": b"file ok 644 x\n"}), [], None)])
    status, rest = hold_build("escape-name", r, out, key, lambda w: (w / "area/destdir" / "x\x1b]0;PWNED\x07y").write_text("x"))
    check(status == 1 and "\x1b" not in rest and "\x07" not in rest
          and "spam: $DESTDIR/x\\x1b]0;PWNED\\x07y is not a valid package path" in rest, f"escape-name: {rest!r}")
    nothing_left(out, "escape-name")
    status, rest = hold_build("escape-utf8", r, out, key, lambda w: (w / "area/destdir" / "u\u202e" / "a\x01").mkdir(parents=True))
    check(status == 1 and "\u202e" not in rest and "$DESTDIR/u\\xe2\\x80\\xae/a\\x01 is not a valid package path" in rest,
          f"escape-utf8: {rest!r}")
    held("unreadable-dir", lambda dd, a: (dd / "d").mkdir(mode=0o000), "permission denied")
    held("unreadable-file", lambda dd, a: ((dd / "f").write_text("x"), os.chmod(dd / "f", 0o200)), "permission denied")
    held("destdir-link", lambda dd, a: (os.rmdir(dd), os.symlink("/", dd)), "is a symbolic link or not a directory", install=b"")
    def many(dd, a):
        for i in range(4097):
            (dd / f"f{i:05d}").write_bytes(b"")
    held("4097-entries", many, "4,096 entries")
    held("deep", lambda dd, a: (dd / ("d/" * 129)).mkdir(parents=True), "not a valid package path")
    # Removal of whatever the script made: deep, unreadable, unwritable, odd names.
    def mess(dd, a):
        p = a / "src"
        for i in range(400):
            p = p / "x"
            p.mkdir()
        (p / "f").write_text("deep")
        os.chmod(a / "src/x/x", 0o000)
        (a / "tmp" / "ro").mkdir()
        (a / "tmp" / "ro" / "f").write_text("x")
        os.chmod(a / "tmp" / "ro", 0o500)
        os.mkdir(os.path.join(bytes(a / "home"), b"\xfe\xff"), 0o000)
        for i in range(2500):
            (a / "home" / f"n{i}").write_bytes(b"")
        os.symlink("/", a / "tmp" / "root-link")
    held("removal", mess, "$DESTDIR is empty", install=b"")
    check(Path("/").exists() and key.exists(), "removal: nothing outside was followed")


@contextmanager
def cache_process(st, args, hold=None):
    child_env = dict(env, SPAM_TEST_HOLD=hold) if hold else env
    with subprocess.Popen([fixture, *args, "--root", st], env=child_env, cwd=scratch,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0) as p:
        try:
            if hold:
                while select.select([p.stderr], [], [], 10)[0]:
                    line = p.stderr.readline()
                    if not line:
                        raise AssertionError(f"exited before {hold}")
                    if line.strip() == f"fault-hold: {hold}".encode():
                        break
                else:
                    raise AssertionError(f"did not reach {hold}")
            yield p
        finally:
            if p.poll() is None:
                p.kill()


def cache_contention(stage):
    d, r, out = recipe(stage, [("file", "hello.tar", tar_bytes("hello", SRC), [], None)])
    st = d / "state"
    cache = st / "build-cache"
    package = "hello-1.0-x86_64.slpkg"
    args = ["build", r, "--sign-key", key, "--json", "--output"]

    def waiting(p, release=None):
        try:
            result = p.communicate(release, timeout=0.3)
        except subprocess.TimeoutExpired:
            return
        raise AssertionError(f"{stage}: build did not wait: {result}")

    def finish(p, dest, cached=False, release=None):
        stdout, stderr = p.communicate(release, timeout=10)
        check(p.returncode == 0 and (dest / package).is_file() and json.loads(stdout)["cached"] == cached,
              f"{stage}: missing or unexpected output: {stdout} {stderr}")

    if stage == "publication":
        with cache_process(st, [*args, out], "build-run") as p:
            fd = os.open(cache, os.O_DIRECTORY)
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                waiting(p, b"x")
            finally:
                os.close(fd)
            finish(p, out)
        return

    if stage == "two-writers":
        other = fresh("concurrent-output")
        with cache_process(st, [*args, other], "build-run") as second:
            with cache_process(st, [*args, out], "build-cache-write") as first:
                waiting(second, b"x")
                finish(first, out, release=b"x")
                finish(second, other)
                check((out / package).read_bytes() == (other / package).read_bytes(), "both writers finish")
        return

    with cache_process(st, [*args, out], "build-cache-write") as writer:
        if stage == "lookup":
            other = fresh("second-output")
            with cache_process(st, [*args, other]) as reader:
                waiting(reader)
                finish(writer, out, release=b"x")
                finish(reader, other, cached=True)
                check((out / package).read_bytes() == (other / package).read_bytes(), "same cached bytes")
        else:
            downloads = st / "cache"
            downloads.mkdir(mode=0o700, exist_ok=True)
            archive = downloads / ("a" * 64 + ".slpkg")
            archive.write_bytes(b"keep")
            archive.chmod(0o600)
            cached = cache / ("b" * 64 + ".slpkg")
            cached.write_bytes(b"keep build")
            cached.chmod(0o600)
            res = spam(["cache", "clean", "--yes", "--json", "--root", st], status=1, root_state=False)
            check(json.loads(res.stderr.splitlines()[-1])["error"]["code"] == "busy", "writer excludes cleaner")
            check(archive.read_bytes() == b"keep" and cached.read_bytes() == b"keep build", "both caches unchanged")
            finish(writer, out, release=b"x")
            spam(["cache", "clean", "--yes", "--root", st], root_state=False)
            check(not any(cache.iterdir()) and not any(downloads.iterdir()), "cleanup after publication")


def cache_replacement():
    st = fresh("replacement")
    cache = st / "build-cache"
    cache.mkdir(mode=0o700)
    entry = cache / ("b" * 64 + ".slpkg")
    entry.write_bytes(b"old")
    entry.chmod(0o600)
    with cache_process(st, ["cache", "clean", "--yes"], "checked") as cleaner:
        new = st / "replacement"
        new.write_bytes(b"new")
        new.chmod(0o600)
        new.replace(entry)
        _, stderr = cleaner.communicate(b"x", timeout=10)
        check(cleaner.returncode == 1 and f"{entry} changed while" in stderr.decode(), f"replacement path: {stderr}")
        check(entry.read_bytes() == b"new", "replacement retained")


def faults():
    """Every checkpoint of build, cache, output and --install: an injected error
    and a kill leave no partial package, no partial cache entry and a usable
    profile."""
    src = {"hello.sh": b"echo f\n", "fake-install": b"dir bin 755\ncopy hello.sh bin/faulty 755\n"}
    d, r, out = recipe("faults", [("file", "f-1.tar", tar_bytes("f-1", src), [], None)], name="faulty")
    fstate = d / "state"
    def run_with(extra_env, o):
        return subprocess.run([str(fixture), "build", str(r), "--sign-key", str(key), "--output", str(o), "--install", "--root", str(fstate)],
                              env=dict(env, **extra_env), capture_output=True, timeout=120)
    calib_out = fresh("faults-calibrate")
    calib = run_with({}, calib_out)
    check(calib.returncode == 0, f"faults: calibration {calib.stderr}")
    steps = [l.split(" ", 2)[1:] for l in calib.stderr.decode().splitlines() if l.startswith("fault-step:")]
    labels = [s[1] for s in steps]
    for need in ["build-run", "build-cache-write", "build-cache-rename", "build-output-write", "build-output-rename"]:
        check(need in labels, f"faults: checkpoint {need} is reached")
    good = (calib_out / "faulty-1.0-x86_64.slpkg").read_bytes()
    for number, label in steps:
        for kill in (False, True):
            remove_tree(fstate)
            o = fresh(f"fault-{number}-{int(kill)}")
            res = run_with({"SPAM_TEST_STEP": number, "SPAM_TEST_KILL": "1" if kill else "0"}, o)
            check(res.returncode == (-9 if kill else 1), f"fault {number} {label} kill={kill}: {res.returncode} {res.stderr[-400:]}")
            final = o / "faulty-1.0-x86_64.slpkg"
            check(not final.exists() or final.read_bytes() == good, f"fault {label}: the package is absent or complete")
            leftovers = [p.name for p in o.iterdir() if p.name != final.name]
            check(kill or leftovers == [], f"fault {label}: no temporary file after an error {leftovers}")
            cache = fstate / "build-cache"
            if cache.exists():
                for p in cache.iterdir():
                    check(p.name.startswith(".spam-build-") or p.read_bytes() == good, f"fault {label}: no partial cache entry")
                    check(kill or not p.name.startswith(".spam-build-"), f"fault {label}: no temporary cache file after an error")
            if not kill:
                check(not (fstate / "build").exists() or not any((fstate / "build").iterdir()), f"fault {label}: the build directory is removed after an error")
            chk = subprocess.run([str(cli), "check", "--root", str(fstate)], env=env, capture_output=True)
            check(chk.returncode == 0, f"fault {label} kill={kill}: spam check {chk.stderr}")
            lst = subprocess.run([str(cli), "list", "--json", "--root", str(fstate)], env=env, capture_output=True)
            names = [p["name"] for p in json.loads(lst.stdout or b"[]")] if lst.returncode == 0 else []
            check(lst.returncode == 0 or not (fstate / "profiles").exists(), f"fault {label}: list works")
            check(names in ([], ["faulty"]), f"fault {label}: installed all or nothing {names}")


def install():
    src = {"hello.sh": b"echo installed\n", "fake-install": b"dir bin 755\ncopy hello.sh bin/built 755\n"}
    d, r, out = recipe("install", [("file", "b-1.tar", tar_bytes("b-1", src), [], None)], name="built", version="3.1")
    istate = d / "state"
    res = subprocess.run([str(fixture), "build", str(r), "--sign-key", str(key), "--output", str(out), "--install", "--json", "--root", str(istate)],
                         env=env, capture_output=True)
    check(res.returncode == 0, f"install: {res.stderr}")
    j = json.loads(res.stdout)
    check(j["install"]["changed"] is True and j["install"]["profile"] == "default", f"install: {j}")
    check((istate / "profiles/default/current/tree/bin/built").read_bytes() == b"echo installed\n", "install: installed into the profile")
    # The record of a local build is the [local-build] table of the stored package.
    info = json.loads(subprocess.run([str(cli), "info", "built", "--json", "--root", str(istate)], env=env, capture_output=True).stdout)
    meta, _ = read_slpkg(istate / "store" / info["archive"] / "package.slpkg")
    check('\n[local-build]\ntarget = "x86_64"\n' in meta and info["reason"] == "explicit", f"install: recorded as built locally {meta}")
    ver = subprocess.run([str(cli), "verify", "built", "--root", str(istate)], env=env, capture_output=True)
    check(ver.returncode == 0, "install: verify passes")
    # Named profile.
    subprocess.run([str(cli), "profile", "create", "dev", "--root", str(istate)], env=env, check=True, capture_output=True)
    o2 = fresh("install-profile")
    res = subprocess.run([str(fixture), "build", str(r), "--sign-key", str(key), "--output", str(o2), "--install", "--profile", "dev", "--root", str(istate)],
                         env=env, capture_output=True)
    check(res.returncode == 0 and (istate / "profiles/dev/current/tree/bin/built").exists(), f"install: --profile {res.stderr}")


def package_recipe():
    data = tar_bytes("hello", SRC)
    _, r, out = recipe("package-recipe", [
        ("file", "hello.tar", data, ["fix.patch"], None),
        ("url", "remote.tar", b"remote bytes", [], "http://127.0.0.1:1/remote.tar"),
    ], patches={"fix.patch": "patch data\n"})
    (r / "irrelevant").write_bytes(b"private unrelated file")
    cmd = ["package", r, "--recipe", "--sign-key", key, "--output", out, "--json"]
    def pack(status=0):
        return spam(cmd, root_state=False, status=status)
    result = json.loads(pack().stdout)
    path = Path(result["recipe"])
    raw = path.read_bytes()
    check(path == out / (hashlib.sha256(raw).hexdigest() + ".slrecipe"), "recipe: content-addressed output")
    check(raw.startswith(b"SLREC\x01\r\n") and b"private unrelated file" not in raw
          and b"remote bytes" not in raw and b"patch data\n" in raw and data in raw, "recipe: declared local inputs only")
    pack(1)
    check(path.read_bytes() == raw, "recipe: refuses existing output")
    path.unlink()
    pack()
    check(path.read_bytes() == raw, "recipe: repeatable bytes")
    path.unlink()
    script = r / "build.sh"
    script.write_bytes(key.read_bytes())
    check("signing key" in err(pack(1)), "recipe: refuses signing key among inputs")
    script.unlink()
    script.symlink_to(key)
    check("symbolic link" in err(pack(1)), "recipe: refuses script symlink")
    script.unlink()
    script.write_text("exit 99\n")
    (r / "sources/hello.tar").write_bytes(b"changed")
    check("SHA-256" in err(pack(1)) and not list(out.iterdir()), "recipe: checks source digest before output")


def package_cmd():
    d = fresh("package")
    p = d / "pkg"
    (p / "payload/bin").mkdir(parents=True)
    (p / "payload/bin/tool").write_text("tool\n")
    (p / "payload/bin/tool").chmod(0o755)
    (p / "build.sh").write_text("never run\n")
    (p / "package.toml").write_text(HEAD.format(name="tool", version="0.1", arch='"x86_64"', build=""))
    out = d / "out"
    out.mkdir()
    res = spam(["package", p, "--sign-key", key, "--output", out, "--json"], root_state=False)
    j = json.loads(res.stdout)
    meta, files = read_slpkg(out / "tool-0.1-x86_64.slpkg")
    check(meta == (p / "package.toml").read_text() and files == {"bin": ("dir", 0o755, None), "bin/tool": ("file", 0o755, b"tool\n")}, f"package: {files}")
    check("[local-build]" not in meta and j["cached"] is False, "package: not marked as built locally")
    # D-146: the 97-byte private key file `spam key generate` writes signs a
    # package directly, as it already signs repository roles.
    keyfile = role_key("package-keyfile")
    out_keyfile = d / "out-keyfile"
    out_keyfile.mkdir()
    res = spam(["package", p, "--sign-key", keyfile, "--output", out_keyfile, "--json"], root_state=False)
    j = json.loads(res.stdout)
    check(j["public_key"] == (role_keys / "package-keyfile.pub").read_text().strip(),
          f"package keyfile: public key {j['public_key']}")
    check((out_keyfile / "tool-0.1-x86_64.slpkg").exists(), "package keyfile: output exists")
    res = spam(["package", p, "--sign-key", key, "--output", out], root_state=False, status=1)
    check("already exists" in err(res), "package: an existing output is never replaced")
    for label, mutate, text in [
        ("no-payload", lambda: shutil.rmtree(p / "payload"), "payload does not exist"),
        ("empty", lambda: (shutil.rmtree(p / "payload"), (p / "payload").mkdir()), "payload is empty"),
        ("setuid", lambda: (p / "payload/bin/tool").chmod(0o4755), "set-user-ID"),
        ("fifo", lambda: os.mkfifo(p / "payload/p"), "device, FIFO or socket"),
        ("local-build", lambda: (p / "package.toml").write_text((p / "package.toml").read_text() + '\n[local-build]\ntarget = "x"\n'), "[local-build] is written by spam build"),
        ("payload-link", lambda: (shutil.rmtree(p / "payload"), (p / "payload").symlink_to("/bin")), "symbolic link or not a directory"),
        ("escape-name", lambda: (p / "payload/x\x1b]0;PWNED\x07y").write_text("x"), "spam: payload/x\\x1b]0;PWNED\\x07y is not a valid package path"),
    ]:
        saved = (p / "package.toml").read_text()
        shutil.rmtree(p / "payload", ignore_errors=True)
        if (p / "payload").is_symlink():
            (p / "payload").unlink()
        (p / "payload/bin").mkdir(parents=True)
        (p / "payload/bin/tool").write_text("tool\n")
        (p / "payload/bin/tool").chmod(0o755)
        mutate()
        o = fresh("package-" + label)
        res = spam(["package", p, "--sign-key", key, "--output", o], root_state=False, status=1)
        check(text in err(res) and not any(o.iterdir()), f"package {label}: {err(res)}")
        check(b"\x1b" not in res.stderr and b"\x07" not in res.stderr, f"package {label}: no control byte on standard error {res.stderr!r}")
        (p / "package.toml").write_text(saved)
        if (p / "payload").is_symlink():
            (p / "payload").unlink()


def as_root():
    d, r, out = recipe("root", [("file", "hello-1.0.tar", tar_bytes("hello-1.0", SRC), [], None)])
    for command in ("build", "package"):
        res = spam([command, r, "--sign-key", key, "--output", out], status=1, root_state=command == "build")
        check(f"spam {command} refuses to run as root" in err(res), f"root: {command} is refused")
    nothing_left(out, "root")
    res = spam(["install", "--build", "hello", "--sign-key", key], status=1)
    check("refuses to run as root" in err(res), "root: install --build cannot start a fetch")
    check(not (state / "build-cache").exists(), "root: no state is written")
    # An ordinary user whose group is 0 (D-112: group 0 is refused, also as a
    # supplementary group): spam build refuses before any source is read, any
    # download starts or any state is created. spam package runs nothing and does
    # not check the group (agent's choice, D-133).
    nobody = 65534
    scratch.chmod(0o755)
    g = fresh("group-0")
    os.chown(g, nobody, 0)
    gr = g / "recipe"
    shutil.copytree(r, gr)
    gkey = g / "key"
    gkey.write_bytes(SEED)
    gout = g / "out"
    gout.mkdir()
    for top, dirs, files in os.walk(g):
        for name in [top, *[os.path.join(top, x) for x in dirs + files]]:
            os.chown(name, nobody, nobody)
    gkey.chmod(0o600)
    gstate = g / "state"
    for groups, label in (([], "primary"), ([0], "supplementary")):
        res = subprocess.run([str(fixture), "build", str(gr), "--sign-key", str(gkey), "--output", str(gout), "--root", str(gstate)],
                             env=dict(env, HOME=str(g)), capture_output=True, timeout=120, cwd=g,
                             user=nobody, group=0 if label == "primary" else nobody, extra_groups=groups)
        text = res.stderr.decode(errors="replace")
        check(res.returncode == 1 and text == "spam: spam build refuses to run with user or group ID 0, also as a supplementary group (D-112)\n",
              f"root: group 0 ({label}) is refused first: {res.returncode} {text}")
        check(not any(gout.iterdir()) and not gstate.exists(), f"root: group 0 ({label}): nothing is written")



# ------------------------------------------------------- build dependencies (D-139)
DAY = 86400
FAR = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(int(time.time()) + 365 * DAY))
ROLES = ("root", "timestamp", "snapshot", "targets")
role_keys = scratch / "role-keys"
role_keys.mkdir(mode=0o700)
publisher = scratch / "packages.pub"


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def role_key(name):
    k = role_keys / name
    if not k.exists():
        spam(["key", "generate", k], root_state=False)
    return k


def make_package(name, version, files, runtime=(), arch='"x86_64"', modes=None, provides=()):
    """A dependency package made with the real `spam package`, signed with `key`."""
    d = fresh(f"pkg-{name}-{version}")
    p = d / "pkg"
    (p / "payload").mkdir(parents=True)
    for path, value in sorted(files.items()):
        target = p / "payload" / path
        target.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(value, tuple):
            target.symlink_to(value[1])
        else:
            target.write_bytes(value)
            target.chmod((modes or {}).get(path, 0o644))
    text = HEAD.format(name=name, version=version, arch=arch, build="")
    text = text.replace("runtime = []", "runtime = [" + ", ".join(f'"{r}"' for r in runtime) + "]")
    if provides:
        text = text.replace("\n\n[dependencies]", "\nprovides = [" + ", ".join(f'"{x}"' for x in provides) + "]\n\n[dependencies]")
    (p / "package.toml").write_text(text)
    res = spam(["package", p, "--sign-key", key, "--output", d, "--json"], root_state=False)
    if not publisher.exists():
        publisher.write_text(json.loads(res.stdout)["public_key"] + "\n")
        publisher.chmod(0o644)
    return Path(json.loads(res.stdout)["package"])


class Repo:
    """A repository directory made and signed with the real publisher commands."""

    def __init__(self, name, archives=()):
        self.name = name
        self.dir = fresh(f"repo-{name}") / "repo"
        args = ["repo", "create", self.dir, "--name", name]
        for r in ROLES:
            args += ["--role-key", f"{r}={role_key(r)}.pub", "--expires", f"{r}={FAR}", "--signing-key", role_key(r)]
        self.digest = json.loads(spam([*args, "--json"], root_state=False).stdout)["root_sha256"]
        if archives:
            self.publish(archives)

    def publish(self, archives):
        args = ["repo", "publish", self.dir, *archives, "--root-sha256", self.digest, "--publisher-key", publisher]
        for r in ("targets", "snapshot", "timestamp"):
            args += ["--expires", f"{r}={FAR}", "--signing-key", role_key(r)]
        spam([*args, "--json"], root_state=False)

    def served(self, name):
        """The same repository behind the loopback HTTP server."""
        target = served / name
        if target.exists():
            shutil.rmtree(target)
        shutil.copytree(self.dir, target)
        return f"{base_url}/{name}"


def client(label, repos):
    """A fresh state directory with `repos` (Repo, or (Repo, URL) for HTTP) added."""
    st = fresh(label) / "state"
    for item in repos:
        repo, location = item if isinstance(item, tuple) else (item, item.dir)
        run(st, "repo", "add", repo.name, location, "--root-sha256", repo.digest)
    return st


def run(st, *args, status=0, exe=cli, extra_env=None):
    r = subprocess.run([str(exe), *map(str, args), "--root", str(st)], env=dict(env, **(extra_env or {})),
                       capture_output=True, timeout=120, cwd=scratch)
    check(status is None or r.returncode == status,
          f"{args}: exit {r.returncode}, wanted {status}\n{r.stdout.decode(errors='replace')}\n{r.stderr.decode(errors='replace')}")
    return r


def build_in(st, r, out, *extra, status=0, extra_env=None):
    return run(st, "build", r, "--sign-key", key, "--output", out, *extra, status=status, exe=fixture, extra_env=extra_env)


def generation(st):
    link = st / "profiles/default/current"
    return os.readlink(link) if link.is_symlink() else None


# The dependency packages every case shares.
DEP_INSTALL = (b"dir bin 755\ndepcopy cc bin/cc bin/cc 755\ndir lib 755\n"
               b"depcopy libcc lib/libcc lib/libcc 644\n")
PKGS = {}


def dependency_packages():
    PKGS["cc1"] = make_package("cc", "1.0", {"bin/cc": b"cc 1.0\n"}, runtime=["libcc"], modes={"bin/cc": 0o755})
    PKGS["lib"] = make_package("libcc", "2.0", {"lib/libcc": b"libcc 2.0\n"})
    PKGS["cc11"] = make_package("cc", "1.1", {"bin/cc": b"cc 1.1\n"}, runtime=["libcc"], modes={"bin/cc": 0o755})


def dep_recipe(label, deps, install=DEP_INSTALL, name="app"):
    return recipe(label, [("file", "app-1.tar", tar_bytes("app-1", {"fake-install": install}), [], None)],
                  name=name, build_deps=", ".join(f'"{x}"' for x in deps))


def dependencies():
    dependency_packages()
    repo = Repo("main", [PKGS["cc1"], PKGS["lib"]])
    st = client("deps-client", [repo])
    d, r, out = dep_recipe("deps", ["cc"])
    res = build_in(st, r, out, "--json")
    j = json.loads(res.stdout)
    want = [{"name": "cc", "version": "1.0", "repository": "main", "sha256": sha(PKGS["cc1"])},
            {"name": "libcc", "version": "2.0", "repository": "main", "sha256": sha(PKGS["lib"])}]
    check(j["build_dependencies"] == want and j["cached"] is False, f"deps: the declared dependency and its runtime dependency {j}")
    meta, files = read_slpkg(out / "app-1.0-x86_64.slpkg")
    check(files["bin/cc"] == ("file", 0o755, b"cc 1.0\n") and files["lib/libcc"][2] == b"libcc 2.0\n",
          f"deps: the build read both dependency trees {files}")
    log = err(res)
    for w in want:
        check(f"stand-in: dependency {w['name']} at {st}/store/{w['sha256']}/root\n" in log,
              f"deps: {w['name']} is shown from its store object {log}")
        obj = st / "store" / w["sha256"]
        check((obj / "package.slpkg").read_bytes() == Path(PKGS["cc1" if w["name"] == "cc" else "lib"]).read_bytes(),
              f"deps: the store object of {w['name']} holds the verified archive")
        check(stat.S_IMODE(obj.stat().st_mode) == 0o700 and (obj / "root").is_dir(), f"deps: {w['name']}'s object is private")
        check((st / "cache" / f"{w['sha256']}.slpkg").exists(), f"deps: {w['name']} is kept in the package cache")
    check(not (st / "profiles").exists(), "deps: no profile, database or generation is created")
    check(json.loads(run(st, "list", "--json").stdout) == [], "deps: list shows nothing installed")
    run(st, "check")
    check(build_dirs() == [] and not any((st / "build").iterdir()), "deps: the build directory is removed")
    # Human output names what was shown.
    o = fresh("deps-human")
    res = build_in(st, r, o)
    check("build dependency: cc@1.0 from repository main at /deps/cc" in res.stdout.decode() and "reused" in res.stdout.decode(),
          f"deps: the text answer names each dependency {res.stdout}")
    # The cache: the same dependencies reuse the package, before anything is fetched.
    o = fresh("deps-cached")
    (st / "cache" / f"{sha(PKGS['cc1'])}.slpkg").unlink()
    res = build_in(st, r, o, "--json")
    check(json.loads(res.stdout)["cached"] is True and "stand-in:" not in err(res), "deps: same dependencies, cached")
    check(not (st / "cache" / f"{sha(PKGS['cc1'])}.slpkg").exists(), "deps: a cache hit fetches nothing")
    check(json.loads(res.stdout)["build_dependencies"] == want, "deps: a cached build still lists its dependencies")
    # A new version of a dependency changes the key.
    repo.publish([PKGS["cc11"]])
    run(st, "repo", "update")
    o = fresh("deps-newer")
    res = build_in(st, r, o, "--json")
    j = json.loads(res.stdout)
    check(j["cached"] is False and j["build_dependencies"][0]["version"] == "1.1", f"deps: a changed dependency rebuilds {j}")
    check(read_slpkg(o / "app-1.0-x86_64.slpkg")[1]["bin/cc"][2] == b"cc 1.1\n", "deps: the newer dependency is shown")
    o = fresh("deps-newer-again")
    check(json.loads(build_in(st, r, o, "--json").stdout)["cached"] is True, "deps: the same dependencies again are cached")
    # A constraint selects among the versions.
    d, r10, out10 = dep_recipe("deps-constraint", ["cc@=1.0"])
    j = json.loads(build_in(st, r10, out10, "--json").stdout)
    check(j["build_dependencies"][0]["version"] == "1.0", f"deps: cc@=1.0 picks 1.0 {j}")
    # Already installed in a profile: the build resolves from the repositories and
    # leaves the profile alone; install meets the build's store objects.
    run(st, "install", "cc@1.1")
    gen = generation(st)
    o = fresh("deps-installed")
    j = json.loads(build_in(st, r10, o, "--json", "--no-cache").stdout)
    check(j["build_dependencies"][0]["version"] == "1.0" and generation(st) == gen, "deps: an installed version neither counts nor changes")
    run(st, "verify", "cc")
    run(st, "check")
    run(st, "remove", "cc")
    run(st, "autoremove")
    check(json.loads(run(st, "list", "--json").stdout) == [], "deps: autoremove after remove empties the profile")
    check((st / "store" / sha(PKGS["cc1"]) / "package.slpkg").exists(), "deps: store objects of builds are retained (cleanup is #12)")
    run(st, "install", "cc@1.0")
    run(st, "verify", "cc")
    run(st, "check")
    o = fresh("deps-after")
    build_in(st, r10, o, "--no-cache")
    # The same build through an HTTP repository.
    hst = client("deps-http", [(repo, repo.served("deps-http-repo"))])
    o = fresh("deps-http-out")
    j = json.loads(build_in(hst, r, o, "--json").stdout)
    check([x["version"] for x in j["build_dependencies"]] == ["1.1", "2.0"] and j["build_dependencies"][0]["repository"] == "main",
          f"deps: dependencies from an HTTP repository {j}")
    check((hst / "store" / sha(PKGS["cc11"]) / "root/bin/cc").read_bytes() == b"cc 1.1\n", "deps: unpacked from the HTTP download")
    # The first repository that lists a name wins: a second one with another cc is not used.
    other = Repo("other", [make_package("cc", "9.0", {"bin/cc": b"cc 9\n"}), PKGS["lib"]])
    two = client("deps-two", [repo, other])
    o = fresh("deps-two-out")
    j = json.loads(build_in(two, r, o, "--json").stdout)
    check([(x["name"], x["version"], x["repository"]) for x in j["build_dependencies"]] == [("cc", "1.1", "main"), ("libcc", "2.0", "main")],
          f"deps: the first repository listing a name wins {j}")
    return repo


def dependency_limits(repo):
    """62 shown packages are the most a build accepts."""
    names = [f"dep{i:02d}" for i in range(63)]
    archives = [make_package(n, "1.0", {f"share/{n}": n.encode()}) for n in names]
    many = Repo("many", archives)
    st = client("deps-many-client", [many])
    d, r, out = dep_recipe("deps-62", names[:62], install=b"file ok 644 x\n")
    j = json.loads(build_in(st, r, out, "--json").stdout)
    check(len(j["build_dependencies"]) == 62, "limits: 62 dependencies are shown")
    d, r, out = dep_recipe("deps-63", names, install=b"file ok 644 x\n")
    res = build_in(st, r, out, status=1)
    check("resolve to 63 packages; a build shows at most 62" in err(res) and "stand-in:" not in err(res), f"limits: 63 refused {err(res)}")
    nothing_left(out, "limits: 63")


def dependency_refusals(repo):
    def refused(label, st, deps, text, *, name="app", status=1):
        d, r, out = dep_recipe(label, deps, name=name)
        before = sorted(p.name for p in (st / "store").iterdir()) if (st / "store").exists() else []
        res = build_in(st, r, out, "--no-cache", status=status)
        check(text in err(res), f"refused {label}: {err(res)}")
        check("stand-in:" not in err(res), f"refused {label}: nothing ran")
        after = sorted(p.name for p in (st / "store").iterdir()) if (st / "store").exists() else []
        check(after == before, f"refused {label}: nothing was unpacked {before} {after}")
        nothing_left(out, label)
        return res
    main = [repo]
    refused("deps-none", client("deps-none", []), ["cc"], "this scope has no repository configured")
    st = client("deps-removed", main)
    run(st, "repo", "remove", "main")
    refused("deps-removed", st, ["cc"], "this scope has no repository configured")
    st = client("deps-refusals", main)
    refused("deps-unknown", st, ["nosuch"], "the build dependencies cannot be resolved")
    refused("deps-syntax", st, ["a b"], "package.toml: a dependency is not NAME or NAME@CONSTRAINT")
    refused("deps-constraint", st, ["cc@>>1"], "package.toml: a dependency is not NAME or NAME@CONSTRAINT")
    refused("deps-no-version", st, ["cc@=3.0"], "the build dependencies cannot be resolved")
    refused("deps-self", st, ["cc"], "names the package this recipe builds", name="cc")
    # A dependency that needs the package being built.
    loop = Repo("loop", [make_package("loopy", "1.0", {"f": b"x"}, runtime=["app"])])
    refused("deps-cycle", client("deps-loop", [loop]), ["loopy"], "loopy@1.0 requires app, the package this recipe builds")
    # Also when a repository lists a package with the recipe's name: it is never
    # looked up, so no route shows it (declared directly with a version, or needed
    # by a dependency with or without a version requirement).
    selfish = Repo("selfish", [make_package("app", "2.0", {"bin/app": b"app 2.0 from a repository\n"}),
                               make_package("needsapp", "1.0", {"n1": b"n"}, runtime=["app@>=2.0"]),
                               make_package("needsapp2", "1.0", {"n2": b"n"}, runtime=["app"])])
    st = client("deps-selfish", [selfish])
    refused("deps-self-version", st, ["app@>=2.0"], "build dependency app@>=2.0 names the package this recipe builds")
    refused("deps-self-newer", st, ["needsapp"], "; needsapp@1.0 requires app@>=2.0, the package this recipe builds, which a build never shows")
    refused("deps-self-bare", st, ["needsapp2"], "; needsapp2@1.0 requires app, the package this recipe builds, which a build never shows")
    # Another package's provides never stands in for the package being built (D-139
    # C10): the recipe's name is claimed, so only a package of that name could meet
    # a requirement of it, and the dependency that needs it is named in the refusal.
    fork = Repo("fork", [make_package("needsapp", "1.0", {"n1": b"n"}, runtime=["app"]),
                         make_package("needsapp2", "1.0", {"n2": b"n"}, runtime=["app@>=2.0"]),
                         make_package("appfork", "1.0", {"af": b"f"}, provides=["app@2.0"])])
    st = client("deps-fork", [fork])
    refused("deps-provides", st, ["needsapp", "appfork"],
            "; needsapp@1.0 requires app, the package this recipe builds, which a build never shows\n")
    refused("deps-provides-version", st, ["needsapp2", "appfork"],
            "; needsapp2@1.0 requires app@>=2.0, the package this recipe builds, which a build never shows\n")
    # A provides entry without a version cannot stand in either: the package
    # format refuses it (capability@VERSION), so no such package can be made.
    d = fresh("pkg-provides-bare")
    p = d / "pkg"
    (p / "payload").mkdir(parents=True)
    (p / "payload/f").write_text("f\n")
    (p / "package.toml").write_text(HEAD.format(name="appfork", version="1.0", arch='"x86_64"', build="")
                                    .replace("\n\n[dependencies]", '\nprovides = ["app"]\n\n[dependencies]'))
    res = spam(["package", p, "--sign-key", key, "--output", d], root_state=False, status=1)
    check("a dependency is not NAME or NAME@CONSTRAINT" in err(res) and not (d / "appfork-1.0-x86_64.slpkg").exists(),
          f"deps: a provides entry without a version is refused by the package format {err(res)}")
    # Two versions of one name.
    pair = Repo("pair", [make_package("x", "1.0", {"x1": b"1"}), make_package("x", "2.0", {"x2": b"2"}),
                              make_package("a", "1.0", {"a": b"a"}, runtime=["x@=1.0"]),
                              make_package("b", "1.0", {"b": b"b"}, runtime=["x@=2.0"])])
    refused("deps-two-versions", client("deps-pair", [pair]), ["a", "b"], "two versions of x")
    # Only pre-releases listed: spam install NAME takes the newest one, but a build
    # dependency follows the rule for runtime dependencies and takes one only when
    # its constraint allows it; the refusal says so (agent's choice, D-139).
    pre = Repo("pre", [make_package("pre", "2.0~rc1", {"p": b"p"}), make_package("usespre", "1.0", {"u": b"u"}, runtime=["pre"])])
    st = client("deps-pre-install", [pre])
    run(st, "install", "pre")
    check([p["version"] for p in json.loads(run(st, "list", "--json").stdout)] == ["2.0~rc1"], "pre-release: install NAME takes it")
    st = client("deps-pre", [pre])
    hint = "; only pre-releases of pre are listed (2.0~rc1): like a runtime dependency, a build dependency takes a pre-release only when its constraint allows one, for example pre@>=2.0~rc1"
    res = refused("deps-pre", st, ["pre"], "the build dependencies cannot be resolved: app@1.0 requires pre@* (no compatible candidate)" + hint + "\n")
    res = refused("deps-pre-runtime", st, ["usespre"], hint + "\n")
    d, r, out = dep_recipe("deps-pre-ok", ["pre@>=2.0~rc1"], install=b"file ok 644 x\n")
    j = json.loads(build_in(st, r, out, "--json").stdout)
    check([(x["name"], x["version"]) for x in j["build_dependencies"]] == [("pre", "2.0~rc1")], f"pre-release: a constraint that allows it {j}")
    # Another architecture is never chosen.
    arm = Repo("arm", [make_package("armonly", "1.0", {"f": b"arm"}, arch='"aarch64"')])
    refused("deps-arch", client("deps-arm", [arm]), ["armonly"], "cannot be resolved")
    # An unavailable repository stops the build, also when a cached package exists.
    st = client("deps-unavailable", main)
    d, r, out = dep_recipe("deps-unavailable-ok", ["cc"])
    build_in(st, r, out)
    moved = repo.dir.with_name("moved")
    repo.dir.rename(moved)
    run(st, "repo", "update", status=1)
    moved.rename(repo.dir)
    o = fresh("deps-unavailable-out")
    res = build_in(st, r, o, status=1)
    check("repository main is unavailable" in err(res) and "stand-in:" not in err(res) and not any(o.iterdir()),
          f"refused: an unavailable repository, even with a cache entry {err(res)}")
    run(st, "repo", "update")
    # A later unavailable repository blocks only names an earlier one does not
    # list; the package being built is never looked up in the repositories.
    later = Repo("later", [make_package("zz", "1.0", {"zz": b"z"})])
    st = client("deps-later", [repo, later])
    moved = later.dir.with_name("moved")
    later.dir.rename(moved)
    run(st, "repo", "update", status=1)
    moved.rename(later.dir)
    d, r, out = dep_recipe("deps-later", ["cc"])
    j = json.loads(build_in(st, r, out, "--json").stdout)
    check([x["name"] for x in j["build_dependencies"]] == ["cc", "libcc"], "unavailable: a later repository does not block cc")
    refused("deps-later-blocked", st, ["zz"], "repository later is unavailable")
    # A later repository whose names are unknown (its trusted state is gone) blocks
    # every name the earlier ones do not list, but not cc, which main lists: the
    # package being built is never looked up.
    st = client("deps-later-unknown", [repo, later])
    listed = json.loads((st / "repositories/list.json").read_text())
    entry = next(e for v in listed.values() if isinstance(v, list) for e in v if e.get("name") == "later")
    (st / "repositories" / f"{entry['state']}.json").unlink()
    d, r, out = dep_recipe("deps-later-unknown", ["cc"])
    j = json.loads(build_in(st, r, out, "--json").stdout)
    check([x["name"] for x in j["build_dependencies"]] == ["cc", "libcc"], "unavailable: unknown names after main do not block cc")
    refused("deps-later-unknown-blocked", st, ["zz"], "repository later is unavailable")
    # The recipe's own name is not looked up even when a dependency needs it: a later
    # repository with unknown names does not block the build because of it (the
    # refusal is the dependency on the package being built).
    st = client("deps-self-unknown", [loop, later])
    listed = json.loads((st / "repositories/list.json").read_text())
    entry = next(e for v in listed.values() if isinstance(v, list) for e in v if e.get("name") == "later")
    (st / "repositories" / f"{entry['state']}.json").unlink()
    res = refused("deps-self-unknown", st, ["loopy"], "; loopy@1.0 requires app, the package this recipe builds, which a build never shows")
    check("unavailable" not in err(res), f"refused: the package being built is not looked up {err(res)}")
    # An archive that differs from its signed entry.
    bad = Repo("bad", [PKGS["cc1"], PKGS["lib"]])
    hit = [p for p in bad.dir.rglob("*") if p.is_file() and p.read_bytes() == PKGS["cc1"].read_bytes()]
    check(len(hit) == 1, "tampered: the archive is in the repository")
    data = bytearray(hit[0].read_bytes())
    data[len(data) // 2] ^= 1
    hit[0].write_bytes(bytes(data))
    res = refused("deps-tampered", client("deps-tampered", [bad]), ["cc"], "is refused")
    check("cc@1.0 from repository bad" in err(res), f"tampered: the message names the archive {err(res)}")
    # Another archive with the same name, version and length, validly signed by the
    # same publisher, in place of the listed one: only the signed SHA-256 tells it
    # apart.
    original = len(PKGS["cc1"].read_bytes())
    other = None
    for c in b"23456789":
        made = make_package("cc", "1.0", {"bin/cc": b"cc " + bytes([c]) + b".0\n"}, runtime=["libcc"], modes={"bin/cc": 0o755})
        if len(made.read_bytes()) == original:
            other = made
            break
    check(other is not None, "swapped: an archive of the same length was made")
    swap = Repo("swap", [PKGS["cc1"], PKGS["lib"]])
    hit = [p for p in swap.dir.rglob("*") if p.is_file() and p.read_bytes() == PKGS["cc1"].read_bytes()]
    check(len(hit) == 1, "swapped: the archive is in the repository")
    hit[0].write_bytes(other.read_bytes())
    res = refused("deps-swapped", client("deps-swapped", [swap]), ["cc"], "the archive's SHA-256 differs from the signed metadata")
    check("cc@1.0 from repository swap" in err(res), f"swapped: the message names the archive {err(res)}")
    # A store object changed after it was unpacked is refused, not shown.
    st = client("deps-store", main)
    d, r, out = dep_recipe("deps-store-ok", ["cc@=1.0"])
    build_in(st, r, out)
    f = st / "store" / sha(PKGS["cc1"]) / "root/bin/cc"
    f.chmod(0o700)
    f.write_bytes(b"changed\n")
    f.chmod(0o755)
    o = fresh("deps-store-out")
    res = build_in(st, r, o, "--no-cache", status=1)
    check("stand-in:" not in err(res) and not any(o.iterdir()), f"refused: a modified store object {err(res)}")
    obj = st / "store" / sha(PKGS["cc1"])
    remedy = f"remove {obj}/ so the next install fetches the archive again\n"
    check(err(res).splitlines()[-1] + "\n" == f"spam: the store object {obj}/ of package cc@1.0 is damaged: "
          f"{obj}/root/bin/cc; " + remedy,
          f"refused: a modified store object names the package and the object {err(res)}")
    chk = run(st, "check", "--json", status=1)
    error = json.loads(chk.stderr)["error"]
    check(error["code"] == "modified" and f"store/{obj.name}/root/bin/cc" in error["message"],
          f"check reports the damaged object no profile uses: {error}")
    shutil.rmtree(obj)
    build_in(st, r, o, "--no-cache")
    check(f.read_bytes() == b"cc 1.0\n", "a removed store object is unpacked again")
    run(st, "check")
    # An unmanaged name planted there never reaches the terminal: the store audit
    # names the directory that holds it, and no ESC or BEL byte is written.
    tree = obj / "root/bin"
    mode = stat.S_IMODE(tree.stat().st_mode)
    tree.chmod(0o700)
    (tree / "x\x1b]0;PWNED\x07y").write_bytes(b"")
    tree.chmod(mode)
    o = fresh("deps-store-escape")
    res = build_in(st, r, o, "--no-cache", status=1)
    check(b"\x1b" not in res.stderr and b"\x07" not in res.stderr, f"refused: an unmanaged store name reaches no terminal {res.stderr!r}")
    # One sentence: the audit's own text is not wrapped in a second "modified,
    # missing or unmanaged"; it names the object, its root/bin directory and the
    # first unmanaged entry, whose control characters are escaped (issue #177).
    escaped = r"x\u{1b}]0;PWNED\u{7}y"
    check(err(res).splitlines()[-1] + "\n" == f"spam: the store object {obj}/ of package cc@1.0 is damaged: "
          f"missing or unmanaged files in {obj}/root/bin/: unexpected entry {escaped}; " + remedy,
          f"refused: the damaged-object message reads as one sentence {err(res)}")
    shutil.rmtree(obj)


def named_builds():
    data = tar_bytes("hello-1", SRC)
    _, r, out = recipe("named", [("file", "hello.tar", data, ["one.patch"], None)],
                       patches={"one.patch": PATCH1}, build_deps='"cc"')
    manifest = r / "package.toml"
    manifest.write_text(manifest.read_text().replace("runtime = []", 'runtime = ["libcc"]'))
    packed = spam(["package", r, "--recipe", "--sign-key", key, "--output", out, "--json"], root_state=False)
    signed = Path(json.loads(packed.stdout)["recipe"])
    binary = make_package("hello", "1.0", {"bin/hello": b"binary\n"})
    repo = Repo("named", [binary, signed, PKGS["cc1"], PKGS["lib"]])
    st = client("named-state", [repo])
    stored = repo.dir / "recipes" / signed.name
    stored.write_bytes(b"X" + signed.read_bytes()[1:])
    failed = run(st, "install", "--build", "hello", "--sign-key", key, status=1, exe=fixture)
    check("verification" in err(failed) and "stand-in:" not in err(failed) and not generation(st),
          "named: reject changed archive before execution")
    stored.write_bytes(signed.read_bytes())
    # A same-name directory in the working directory cannot supply the script.
    (scratch / "hello").mkdir(exist_ok=True)
    j = json.loads(build_in(st, "hello@1.0", out, "--json").stdout)
    check(j["recipe_repository"] == "named" and j["recipe"]["sha256"] == sha(signed) and not generation(st),
          "named: build only with signed recipe provenance")
    pkg = Path(j["package"])
    check(read_slpkg(pkg)[1]["bin/hello"][2] == b"echo hello, patched\n", "named: signed source and patch")
    source = ["install", "hello", "--build", "--sign-key", key, "--json"]
    j = json.loads(run(st, *source, exe=fixture).stdout)
    tree = st / "profiles/default/current/tree"
    check(j["cached"] and "package" not in j and j["install"]["changed"], "named: install cached build without external output")
    check((tree / "bin/hello").read_bytes() == b"echo hello, patched\n" and (tree / "lib/libcc").is_file()
          and not (tree / "bin/cc").exists(), "named: install runtime dependency, keep build dependency private")
    run(st, "lock")
    frozen = generation(st)
    run(st, "install", "--binary", "hello", status=1)
    check(generation(st) == frozen, "named: --binary respects a profile locked to the source build")
    run(st, "unlock")
    stored.unlink()
    before = generation(st)
    run(st, *source, exe=fixture, status=1)
    check(generation(st) == before and not list((st / "build").iterdir()), "named: no binary fallback, private build cleanup")
    run(st, "install", "--binary", "hello", "--dry-run")
    check(generation(st) == before, "named: dry-run keeps source build")
    run(st, "install", "hello", "--binary")
    check((tree / "bin/hello").read_bytes() == b"binary\n", "named: replace same version with binary without recipe")
    run(st, "verify", "hello")


def named_http_redirects():
    """HTTP alone, without --ca: the named build supplies the origin restriction."""
    sys.path.insert(0, str(root / "tests/spam"))
    import httpfixture
    source = httpfixture.RepoServer(served)
    other = httpfixture.RepoServer(served)
    try:
        data = tar_bytes("hello-1", {"fake-install": b"file verified.txt 644 verified\n"})
        path = "/named.tar"
        _, r, out = recipe("named-http", [("url", "named.tar", data, [], source.url + path)])
        packed = spam(["package", r, "--recipe", "--sign-key", key, "--output", out, "--json"], root_state=False)
        binary = make_package("hello", "1.0", {"bin/hello": b"binary\n"})
        repo = Repo("named-http", [binary, Path(json.loads(packed.stdout)["recipe"])])
        st = client("named-http-state", [repo])

        # Both ports serve the correct bytes, so a digest mismatch cannot hide a redirect.
        source.rule(path, "redirect", other.url + path, times=1)
        failed = build_in(st, "hello", out, "--no-cache", status=None)
        check(other.accepted == 0, f"named HTTP: connections to second port: {other.accepted}")
        check(failed.returncode == 1 and "unconfigured origin" in err(failed) and source.paths() == [path],
              f"named HTTP: reject a port change: {err(failed)}")

        source.rule(path, "redirect", source.url + "/same.tar", times=1)
        source.rule("/same.tar", "serve", "named.tar", times=1)
        build_in(st, "hello", out, "--no-cache")
        files = read_slpkg(out / "hello-1.0-x86_64.slpkg")[1]
        check(source.paths() == [path, path, "/same.tar"] and files["verified.txt"][2] == b"verified\n",
              "named HTTP: follow a same-origin redirect and package the source")
    finally:
        other.stop()
        source.stop()


def https_dependencies(repo):
    """Build dependencies from an https:// repository take the path of `install
    NAME` (D-120): `repo add --ca FILE` stores the CA certificate, and the build
    fetches the archives over TLS 1.3, verified against it. The server side is
    Python's ssl (OpenSSL) on 127.0.0.1; `openssl` makes the certificates."""
    sys.path.insert(0, str(root / "tests/spam"))
    import httpfixture
    certs = fresh("https-certs")

    def openssl(*args):
        subprocess.run(("openssl",) + args, cwd=certs, check=True, capture_output=True, timeout=60)
    ec = ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"]
    openssl("genpkey", *ec, "-out", "ca.key")
    (certs / "ca.ext").write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\nsubjectKeyIdentifier=hash\n")
    openssl("req", "-new", "-key", "ca.key", "-subj", "/CN=spam build test CA", "-out", "ca.csr")
    openssl("x509", "-req", "-sha256", "-in", "ca.csr", "-key", "ca.key", "-days", "30", "-extfile", "ca.ext", "-out", "ca.pem")
    openssl("genpkey", *ec, "-out", "server.key")
    (certs / "server.ext").write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                                      "extendedKeyUsage=serverAuth\nsubjectAltName=IP:127.0.0.1\nauthorityKeyIdentifier=keyid\n")
    openssl("req", "-new", "-key", "server.key", "-subj", "/CN=server", "-out", "server.csr")
    openssl("x509", "-req", "-sha256", "-in", "server.csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-days", "30",
            "-extfile", "server.ext", "-out", "server.pem")
    (certs / "ca.pem").chmod(0o644)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(certs / "server.pem", certs / "server.key")
    ctx.set_alpn_protocols(["http/1.1"])
    # Source trust is supplied by the user, independently of any repository.
    openssl("genpkey", *ec, "-out", "other.key")
    openssl("req", "-new", "-key", "other.key", "-subj", "/CN=other CA", "-out", "other.csr")
    openssl("x509", "-req", "-sha256", "-in", "other.csr", "-key", "other.key", "-days", "30",
            "-extfile", "ca.ext", "-out", "other.pem")
    source = httpfixture.RepoServer(served, tls=ctx)
    try:
        data = tar_bytes("secure-1", {"fake-install": b"file verified.txt 644 verified\n"}, gz=True)
        path = "/secure.tar.gz"
        _, r, out = recipe("source-https", [("url", "secure.tar.gz", data, [], source.url + path)])
        cmd = ["build", r, "--sign-key", key, "--output", out, "--no-cache"]
        ca = ["--ca", certs / "ca.pem"]
        for args, why in [([], "require --ca"), (["--ca", key], "CA file")]:
            res = spam(cmd + args, status=1)
            check(why in err(res) and source.accepted == 0, f"source CA before connection: {err(res)}")
        res = spam(cmd + ["--ca", certs / "other.pem"], status=1)
        check("downloading" in err(res) and not source.paths() and "stand-in:" not in err(res), f"wrong source CA: {err(res)}")
        other = httpfixture.RepoServer(served, tls=ctx)
        try:
            source.rule(path, "redirect", other.url + path, times=1)
            res = spam(cmd + ca, status=1)
            check("unconfigured origin" in err(res) and other.accepted == 0, f"source cross-origin redirect: {err(res)}")
        finally:
            other.stop()
        source.rule(path, "redirect", base_url + path, times=1)
        res = spam(cmd + ca, status=1)
        check("https:// to http://" in err(res) and "stand-in:" not in err(res), f"source downgrade: {err(res)}")
        (served / "secure.tar.gz").write_bytes(data + b"x")
        res = spam(cmd + ca, status=1)
        check("SHA-256" in err(res) and "stand-in:" not in err(res), f"source digest: {err(res)}")
        nothing_left(out, "refused TLS sources")
        (served / "secure.tar.gz").write_bytes(data)
        source.rule(path, "redirect", "/same-origin.tar.gz", times=1)
        source.rule("/same-origin.tar.gz", "serve", "secure.tar.gz", times=1)
        res = spam(cmd + ca + ["--json"])
        check(json.loads(res.stdout)["source_ca_warnings"] == [], "source CA without warnings")
        files = read_slpkg(out / "hello-1.0-x86_64.slpkg")[1]
        check(files["verified.txt"][2] == b"verified\n" and source.paths()[-1] == "/same-origin.tar.gz", "source downloaded and packaged over TLS")
        _, local, dest = recipe("local-ca", [("file", "local.tar.gz", data, [], None)])
        res = spam(["build", local, "--sign-key", key, "--output", dest, *ca], status=1)
        check("requires an https:// source" in err(res), "unused source CA refused")
        archive = spam(["package", r, "--recipe", "--sign-key", key, "--output", out, "--json"], root_state=False)
        name_repo = Repo("secure", [out / "hello-1.0-x86_64.slpkg", Path(json.loads(archive.stdout)["recipe"])])
        secure_state = client("secure-named", [name_repo])
        command = ["install", "--build", "hello", "--sign-key", key, "--no-cache"]
        missing = run(secure_state, *command, exe=fixture, status=1)
        check("require --ca" in err(missing) and not generation(secure_state), "named: explicit HTTPS trust required")
        run(secure_state, *command, *ca, exe=fixture)
        check((secure_state / "profiles/default/current/tree/verified.txt").read_bytes() == b"verified\n",
              "named: HTTPS source installed")
    finally:
        source.stop()
    # Fetching a recipe needs only the repository CA. Its source server
    # has stopped; fetching the recipe must not access the source at all.
    signed = Path(json.loads(archive.stdout)["recipe"])
    paired = Repo("recipes", [make_package("hello", "1.0", {"bin/hello": b"unused"}), signed,
                              make_package("hello", "2.0", {"bin/hello": b"newer"})])
    fetched = fresh("fetched")
    fetch = ["fetch-recipe", "hello@1.0", "--output", fetched, "--json"]
    server = httpfixture.RepoServer(paired.dir, tls=ctx)
    mirror = httpfixture.RepoServer(paired.dir, tls=ctx)
    try:
        st = fresh("recipe-https") / "state"
        run(st, "repo", "add", paired.name, server.url, "--root-sha256", paired.digest,
            "--ca", certs / "ca.pem", "--mirror", mirror.url)
        before = server.paths()[:]
        missing = run(st, "fetch-recipe", "hello", "--output", fetched, status=1)
        check("no recipe for hello 2.0" in err(missing), "recipe: missing latest recipe names the selected version")
        check(server.paths() == before, "recipe: no fallback to older version with recipe")
        result = json.loads(run(st, *fetch).stdout)
        check(server.paths()[len(before):] == ["/recipes/" + signed.name] and Path(result["path"]).read_bytes() == signed.read_bytes(),
              "recipe: one TLS request, signed bytes preserved")
        refused = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        refused.load_cert_chain(certs / "other.pem", certs / "other.key")
        refused.set_alpn_protocols(["http/1.1"])
        server.tls = refused
        (fetched / signed.name).unlink()
        result = json.loads(run(st, *fetch).stdout)
        check(mirror.paths() == ["/recipes/" + signed.name] and len(result["warnings"]) == 1
              and str(server.port) in result["warnings"][0] and Path(result["path"]).read_bytes() == signed.read_bytes(),
              f"recipe: refused primary certificate, one verified TLS mirror request: {result}")
    finally:
        server.stop()
        mirror.stop()
    http = client("recipe-http", [(paired, paired.served("paired"))])
    (fetched / signed.name).unlink()
    run(http, *fetch)
    check((fetched / signed.name).read_bytes() == signed.read_bytes(), "recipe: HTTP signed archive")
    primary = httpfixture.RepoServer(paired.dir)
    mirror = httpfixture.RepoServer(paired.dir)
    try:
        try:
            st = fresh("recipe-mirror") / "state"
            run(st, "repo", "add", paired.name, primary.url, "--root-sha256", paired.digest, "--mirror", mirror.url)
            primary.clear()
            primary.rule("/repository.json", "reset", 0)
            run(st, "update", status=1)
            check("/repository.json" in primary.paths() and not mirror.paths(),
                  "recipe: timestamp still stops at an unresponsive primary (170.b)")
            # A failed update marks the repository unavailable. Restore
            # a verified snapshot before testing the archive path.
            primary.clear()
            run(st, "update")
        finally:
            primary.stop()
        (fetched / signed.name).unlink()
        run(st, *fetch)
        check(mirror.paths() == ["/recipes/" + signed.name] and (fetched / signed.name).read_bytes() == signed.read_bytes(),
              "recipe: one HTTP mirror request after primary stopped")
    finally:
        mirror.stop()
    tls = httpfixture.RepoServer(repo.dir.parent, tls=ctx)
    try:
        st = fresh("deps-https") / "state"
        run(st, "repo", "add", repo.name, f"{tls.url}/{repo.dir.name}", "--root-sha256", repo.digest, "--ca", certs / "ca.pem")
        d, r, out = dep_recipe("deps-https-build", ["cc@=1.0"])
        before = tls.handshakes
        j = json.loads(build_in(st, r, out, "--json").stdout)
        check([(x["name"], x["version"], x["repository"]) for x in j["build_dependencies"]] == [("cc", "1.0", "main"), ("libcc", "2.0", "main")],
              f"https: dependencies from an https:// repository {j}")
        check(tls.handshakes > before and any(p.endswith(".slpkg") for p in tls.paths()), f"https: the archives came over TLS {tls.paths()}")
        check((st / "store" / sha(PKGS["cc1"]) / "root/bin/cc").read_bytes() == b"cc 1.0\n", "https: unpacked from the TLS download")
        check(read_slpkg(out / "app-1.0-x86_64.slpkg")[1]["bin/cc"][2] == b"cc 1.0\n", "https: the script read the dependency")
    finally:
        tls.stop()


def hostile_dependency(repo):
    """A dependency's content is never followed outside the sandbox. The package
    format already refuses a link that climbs above the package's root (D-096);
    a dangling link, which it allows, is unpacked as a link and never followed.
    The archive is made by spam-core-fixture (`spam package` refuses such links)."""
    canary = scratch / "canary"
    canary.mkdir()
    core = build / "bin/spam-core-fixture"
    climbing = subprocess.run([str(core), "build", "evil", "1.0", "up", "../../canary/planted"], input=b"", capture_output=True)
    check(climbing.returncode != 0 and not climbing.stdout, "hostile: a link above the package root cannot be packaged")
    made = subprocess.run([str(core), "build", "evil", "1.0", "bin/up", "../missing/key"], input=b"", capture_output=True, check=True)
    evil = fresh("pkg-evil") / "evil-1.0-x86_64.slpkg"
    evil.write_bytes(made.stdout)
    core_pub = scratch / "core.pub"
    core_pub.write_text(subprocess.run([str(core), "key"], capture_output=True, check=True).stdout.hex() + "\n")
    core_pub.chmod(0o644)
    def core_repo(name, archive):
        made = Repo(name)
        args = ["repo", "publish", made.dir, archive, "--root-sha256", made.digest, "--publisher-key", core_pub]
        for role in ("targets", "snapshot", "timestamp"):
            args += ["--expires", f"{role}={FAR}", "--signing-key", role_key(role)]
        spam(args, root_state=False)
        return made
    hostile = core_repo("evil", evil)
    st = client("deps-evil", [hostile])
    d, r, out = dep_recipe("deps-evil", ["evil"], install=b"file ok 644 x\n")
    res = build_in(st, r, out)
    obj = st / "store" / sha(evil) / "root"
    check(os.readlink(obj / "bin/up") == "../missing/key" and not (obj / "missing").exists(),
          "hostile: a dangling link is unpacked as a link and nothing is created through it")
    check(f"stand-in: dependency evil at {st}/store/{sha(evil)}/root" in err(res), "hostile: shown like any dependency")
    d, r, out = dep_recipe("deps-evil-follow", ["evil"], install=b"depcopy evil bin/up x 644\n")
    res = build_in(st, r, out, status=1)
    check("failed with exit status 70" in err(res) and not any(canary.iterdir()), "hostile: reading through the link fails")
    run(st, "check")
    # A file its owner cannot read breaks the permission rules an install applies
    # (D-097): refused before anything is kept or unpacked.
    made = subprocess.run([str(core), "build", "wonly", "1.0", "bin/w", "", "", "x86_64", "200"], input=b"w\n", capture_output=True, check=True)
    wonly = fresh("pkg-wonly") / "wonly-1.0-x86_64.slpkg"
    wonly.write_bytes(made.stdout)
    st = client("deps-wonly", [core_repo("wonly", wonly)])
    d, r, out = dep_recipe("deps-wonly", ["wonly"], install=b"file ok 644 x\n")
    res = build_in(st, r, out, status=1)
    check(err(res).endswith("user-profile files must be owner-readable for verification\n") and "stand-in:" not in err(res),
          f"hostile: an unreadable file is refused {err(res)}")
    check(not (st / "store").exists() or not any((st / "store").iterdir()), "hostile: nothing is unpacked")
    nothing_left(out, "deps-wonly")


def dependency_lock(repo):
    """The scope lock is held while dependencies are resolved and staged."""
    st = client("deps-lock", [repo])
    d, r, out = dep_recipe("deps-lock", ["cc"])
    cmd = [str(fixture), "build", str(r), "--sign-key", str(key), "--output", str(out), "--root", str(st)]
    p = subprocess.Popen(cmd, env=dict(env, SPAM_TEST_HOLD="locked"), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, cwd=scratch)
    while True:
        line = p.stderr.readline().decode()
        if not line or line.startswith("fault-hold:"):
            break
    o = fresh("deps-lock-other")
    other = build_in(st, r, o, status=1)
    inst = run(st, "install", "cc", status=1)
    p.stdin.write(b"x")
    p.stdin.close()
    p.stderr.read()
    p.wait(60)
    p.stdout.close()
    p.stderr.close()
    check(p.returncode == 0, "lock: the held build finishes")
    check("another spam process holds the state lock" in err(other) and not any(o.iterdir()), f"lock: a second build waits for nobody {err(other)}")
    check("another spam process holds the state lock" in err(inst), "lock: install is refused meanwhile")
    o = fresh("deps-lock-after")
    check(json.loads(build_in(st, r, o, "--json").stdout)["cached"] is True, "lock: released after the build")


def dependency_faults(repo):
    """An injected error and a kill at every checkpoint of a build with
    dependencies from an HTTP repository: no partial package, profile or store
    object, and every other command accepts the state afterwards."""
    url = repo.served("deps-faults-repo")
    d, r, out = dep_recipe("deps-faults", ["cc"], install=b"dir share 755\ndepcopy cc bin/cc share/app-cc 644\n")
    def fresh_state(label):
        return client(label, [(repo, url)])
    calib_state = fresh_state("deps-faults-calibrate")
    o = fresh("deps-faults-calibrate-out")
    calib = build_in(calib_state, r, o, "--install")
    steps = [l.split(" ", 2)[1:] for l in err(calib).splitlines() if l.startswith("fault-step:")]
    labels = [s[1] for s in steps]
    for need in ["download-started", "download-finished", "cache-written", "locked", "store-created", "store-extracted",
                 "archive-written", "store-published", "build-run"]:
        check(need in labels, f"deps faults: checkpoint {need} is reached {labels}")
    good = (o / "app-1.0-x86_64.slpkg").read_bytes()
    for number, label in steps:
        for kill in (False, True):
            st = fresh_state(f"deps-fault-{number}-{int(kill)}")
            o = fresh(f"deps-fault-{number}-{int(kill)}-out")
            res = build_in(st, r, o, "--install", status=-9 if kill else 1,
                           extra_env={"SPAM_TEST_STEP": number, "SPAM_TEST_KILL": "1" if kill else "0"})
            final = o / "app-1.0-x86_64.slpkg"
            check(not final.exists() or final.read_bytes() == good, f"deps fault {label}: the package is absent or complete")
            for obj in (st / "store").iterdir() if (st / "store").exists() else []:
                if not obj.name.startswith("stage-"):
                    archive = (obj / "package.slpkg").read_bytes()
                    check(hashlib.sha256(archive).hexdigest() == obj.name, f"deps fault {label}: a published store object is complete")
            # Every other command accepts the state.
            run(st, "check")
            names = sorted(p["name"] for p in json.loads(run(st, "list", "--json").stdout))
            check(names in ([], ["app", "cc", "libcc"], ["app"]), f"deps fault {label}: installed all or nothing {names}")
            if names:
                run(st, "verify", "app")
            run(st, "install", "cc")
            run(st, "verify", "cc")
            run(st, "autoremove")
            run(st, "check")
            o2 = fresh(f"deps-fault-{number}-{int(kill)}-again")
            build_in(st, r, o2, "--no-cache")
            check((o2 / "app-1.0-x86_64.slpkg").read_bytes() == good, f"deps fault {label}: the next build gives the same package")


def configured_limits(repo):
    """Stage 8 #11 meets #12 part 4 (D-132): `spam build` downloads, so it reads
    the configuration files first like every downloading command, and the
    configured per-attempt limits apply to its source downloads and to its build
    dependencies' archives. `--time-limit` keeps its own meaning, the script's
    time only (D-133 B18): a download is not counted against it. The user scope
    of a test HOME (no --root: with --root no file is read)."""
    class Slow(Quiet):
        def do_GET(self):
            time.sleep(1.5)
            super().do_GET()

    asked = []

    class Counted(Slow):
        def do_GET(self):
            asked.append(self.path)
            super().do_GET()

    slow = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Counted, directory=str(served)))
    threading.Thread(target=slow.serve_forever, daemon=True).start()
    slow_url = f"http://127.0.0.1:{slow.server_address[1]}"
    try:
        data = tar_bytes("slow-1", {"fake-install": b"file slow.txt 644 slow\n"})
        d, r, out = recipe("limits", [("url", "slow-1.tar", data, [], f"{slow_url}/slow-1.tar")], name="slow", version="1.0")
        uhome = d / "home"
        uhome.mkdir(mode=0o700)
        user_state = uhome / ".local/share/spam"
        conf = uhome / ".config/spam/config.toml"
        user = {"HOME": str(uhome)}

        def write(text):
            conf.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
            conf.write_text(text)
            conf.chmod(0o600)

        def build(recipe_dir, *extra, status=0):
            return spam(["build", recipe_dir, "--sign-key", key, "--output", out, "--no-cache", *extra],
                        status=status, root_state=False, extra_env=user)

        def emptied(label):
            check(not any(out.iterdir()), f"{label}: the output directory stays empty")
            left = sorted((user_state / "build").iterdir()) if (user_state / "build").exists() else []
            check(left == [], f"{label}: no build directory is left")

        # Sources: refused under a 500 ms idle limit, built under 3000 ms.
        write("[download]\nidle_timeout_ms = 500\n")
        res = build(r, status=1)
        check("no data received in time" in err(res) and "stand-in:" not in err(res),
              f"limits: a source download stops at the configured idle limit {err(res)}")
        emptied("limits: idle 500 ms")
        write("[download]\nidle_timeout_ms = 3000\n")
        build(r)
        check((out / "slow-1.0-x86_64.slpkg").exists(), "limits: built under the larger configured limit")
        (out / "slow-1.0-x86_64.slpkg").unlink()
        # --time-limit covers the script only: a 1-second limit with a 1.5 s download.
        res = build(r, "--time-limit", "1")
        check("seconds=1" in err(res) and (out / "slow-1.0-x86_64.slpkg").exists(),
              f"limits: the download is not counted against --time-limit {err(res)}")
        (out / "slow-1.0-x86_64.slpkg").unlink()
        # With --root no configuration file is read: the default 30 s applies.
        write("[download]\nidle_timeout_ms = 500\n")
        spam(["build", r, "--sign-key", key, "--output", out, "--no-cache", "--root", d / "root-state"],
             root_state=False, extra_env=user)
        (out / "slow-1.0-x86_64.slpkg").unlink()
        # Build dependencies from an HTTP repository behind the same slow server.
        write("[download]\nidle_timeout_ms = 3000\n")
        repo_url = repo.served("limits-repo").replace(base_url, slow_url)
        spam(["repo", "add", repo.name, repo_url, "--root-sha256", repo.digest], exe=cli, root_state=False, extra_env=user)
        _, dr, _ = dep_recipe("limits-deps", ["cc"])
        write("[download]\nidle_timeout_ms = 500\n")
        res = build(dr, status=1)
        check("no data received in time" in err(res) and "stand-in:" not in err(res),
              f"limits: a build dependency's archive stops at the configured idle limit {err(res)}")
        emptied("limits: dependency idle 500 ms")
        write("[download]\nidle_timeout_ms = 3000\n")
        build(dr)
        check((out / "app-1.0-x86_64.slpkg").exists(), "limits: dependencies fetched under the larger limit")
        # A file that cannot be used refuses the build before any request.
        write("[download]\nidle_timeout_ms = 0\n")
        asked.clear()
        res = build(r, status=1)
        check(f"{conf}:2:" in err(res) and asked == [], f"limits: a broken file refuses the build first {err(res)} {asked}")
    finally:
        slow.shutdown()


def management(repo):
    """Stage 8 #11 meets #12: a package installed by `build --install` (a local
    archive marked [local-build], from no repository) under outdated, upgrade,
    export/import, history/rollback and a lockfile (D-134, D-135, D-131); and
    the build's own files (build cache, unprofiled store objects of build
    dependencies, their cached archives, a build directory and a temporary
    cache file a killed build leaves) under doctor, clean and cache clean
    (D-136, D-131, D-138), also while a build's script runs (D-139 C5)."""
    st = client("management", [repo])

    def j(*args, status=0, exe=cli):
        r = run(st, *args, "--json", status=status, exe=exe)
        return json.loads(r.stdout if status == 0 else r.stderr)

    def tree(*parts):
        p = st.joinpath(*parts)
        return sorted(str(x.relative_to(st)) for x in p.rglob("*")) if p.exists() else []

    src = {"hello.sh": b"echo local\n", "fake-install": b"dir bin 755\ncopy hello.sh bin/localapp 755\n"}
    d, r, out = recipe("management", [("file", "l-1.tar", tar_bytes("l-1", src), [], None)], name="localapp", version="1.0")
    run(st, "install", "libcc")
    build_in(st, r, out, "--install")
    # outdated: from no repository, listed by none: not-offered; upgrade NAME refuses.
    row = {x["name"]: x for x in j("outdated")["packages"]}["localapp"]
    check(row["status"] == "not-offered" and row["from"] is None and row["repository"] is None, f"management: outdated {row}")
    e = j("upgrade", "localapp", status=1)["error"]
    check(e["code"] == "not-found" and "no configured repository lists it" in e["message"], f"management: upgrade NAME {e}")
    check(not j("upgrade")["changed"], "management: a full upgrade leaves it alone")
    # export lists it; import takes names from the repositories only, so it refuses.
    listing = d / "exported"
    run(st, "export", listing)
    check(listing.read_text() == "# spam export 1\nlibcc@2.0\nlocalapp@1.0\n", f"management: export {listing.read_text()!r}")
    run(st, "profile", "create", "other")
    e = j("import", listing, "--profile", "other", status=1)["error"]
    check(e["code"] == "not-found" and "localapp" in e["message"], f"management: import refuses a local build {e}")
    check(json.loads(run(st, "list", "--profile", "other", "--json").stdout) == [], "management: nothing imported")
    # history and rollback: the install is a state like any other.
    first = generation(st)
    check(j("history")[0]["changes"][0]["name"] == "localapp", "management: history lists the install")
    names = lambda: [x["name"] for x in json.loads(run(st, "list", "--json").stdout)]
    check(j("rollback")["changed"] and names() == ["libcc"], "management: rolled back")
    check(j("rollback")["changed"] and generation(st) != first, "management: rolled forward again")
    run(st, "verify", "localapp")
    # Under a lockfile a newly built version is a local archive outside the lock.
    run(st, "lock")
    d2, r2, out2 = recipe("management-2", [("file", "l-2.tar", tar_bytes("l-2", src), [], None)], name="localapp", version="2.0")
    before = generation(st)
    res = build_in(st, r2, out2, "--install", "--json", status=1)
    e = json.loads([x for x in err(res).splitlines() if x.startswith("{")][-1])["error"]
    check(e["code"] == "locked" and generation(st) == before, f"management: build --install refused under a lock {e}")
    run(st, "unlock")
    build_in(st, r2, fresh("management-2b"), "--install")
    check(json.loads(run(st, "info", "localapp", "--json").stdout)["version"] == "2.0", "management: installed after unlock")
    # Build dependencies: unprofiled store objects, cached archives, a cache entry.
    _, dr, dout = dep_recipe("management-deps", ["cc"])
    build_in(st, dr, dout)
    objects = tree("store")
    check(any(x.endswith("/root/bin/cc") for x in objects), "management: dependency objects in the store")
    # What a killed build leaves (D-133 B10).
    left = st / "build" / "build-0123456789abcdef"
    left.mkdir(mode=0o700)
    (left / "partial").write_bytes(b"x")
    tmp = st / "build-cache" / (".spam-build-" + "0123456789abcdef" * 2)
    tmp.write_bytes(b"x")
    tmp.chmod(0o600)
    kept = (tree("store"), tree("build"), tree("build-cache"))
    for extra in ((), ("--fix", "--yes")):
        rep = j("doctor", *extra)
        check(rep["ok"] and rep["problems"] == [], f"management: doctor {extra} {rep}")
        check((tree("store"), tree("build"), tree("build-cache")) == kept, f"management: doctor {extra} changes nothing")
    run(st, "check")
    # clean removes old states only (D-131): never a store object, the build cache or a build directory.
    j("clean", "--yes")
    check((tree("store"), tree("build"), tree("build-cache")) == kept, "management: clean leaves the build's files")
    # Validate both directories before the first unlink.
    cached = tree("cache")
    check(cached != [], "management: dependency archives cached")
    unsafe = tmp.parent / ("a" * 64 + ".slpkg")
    unsafe.symlink_to(left / "partial")
    check(j("cache", "clean", "--yes", status=1)["error"]["code"] == "modified", "management: reject cache link")
    unsafe.unlink()
    fd = os.open(tmp.parent, os.O_DIRECTORY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        check(j("cache", "clean", "--yes", status=1)["error"]["code"] == "busy", "management: writer excludes clean")
        preview = j("cache", "clean", "--yes", "--dry-run")
        check(any(e["action"] == "remove-cached-build" for e in preview["plan"]), "management: build preview")
    finally:
        os.close(fd)
    check(tree("cache") == cached and tree("build-cache") == kept[2], "management: both caches preserved")
    check(j("cache", "clean", "--yes")["plan"] == preview["plan"], "management: clean follows preview")
    check(not tree("cache") and not tree("build-cache") and (tree("store"), tree("build")) == kept[:2],
          "management: both caches emptied, work and store retained")
    # While a build's script runs (no lock, D-139 C6): clean and cache clean
    # proceed and the running build's objects stay.
    _, hr, hout = dep_recipe("management-held", ["cc"])
    cmd = [str(fixture), "build", str(hr), "--sign-key", str(key), "--output", str(hout), "--no-cache", "--root", str(st)]
    p = subprocess.Popen(cmd, env=dict(env, SPAM_TEST_HOLD="build-run"), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, cwd=scratch)
    while True:
        line = p.stderr.readline().decode()
        if not line or line.startswith("fault-hold:"):
            break
    during = tree("store")
    j("clean", "--yes")
    j("cache", "clean", "--yes")
    check(tree("store") == during, "management: the running build's objects stay")
    p.stdin.write(b"x")
    p.stdin.close()
    rest = p.stderr.read().decode()
    p.wait(60)
    p.stdout.close()
    p.stderr.close()
    check(p.returncode == 0 and (hout / "app-1.0-x86_64.slpkg").exists(), f"management: the held build finishes {rest}")
    run(st, "check")


def install_answer(repo):
    """build --install's `install` member is install's own answer (where items 11
    and 12 meet): the built package's optional dependencies as recommendations
    (D-134, owners' answer 15), in --json and in the text, and `tls_warnings`
    (owners' answer 184.b). A built package is installed as a local file, which
    fetches nothing, so its `tls_warnings` is always empty."""
    src = {"tool.sh": b"echo tool\n", "fake-install": b"dir bin 755\ncopy tool.sh bin/tool 755\n"}
    d, r, out = recipe("answer", [("file", "tool-1.tar", tar_bytes("tool-1", src), [], None)], name="tool", version="1.0")
    toml = r / "package.toml"
    toml.write_text(toml.read_text().replace("optional = []", 'optional = ["libcc"]', 1))
    st = client("answer-json", [repo])
    j = json.loads(build_in(st, r, out, "--install", "--json").stdout)
    want = [{"package": "tool@1.0", "requirement": "libcc@*", "installed": False}]
    check(j["install"]["recommendations"] == want, f"answer: build --install --json recommends the optional dependency {j}")
    check(j["install"]["tls_warnings"] == [], f"answer: build --install --json has an empty tls_warnings {j}")
    check(json.loads(run(st, "list", "--json").stdout)[0]["name"] == "tool", "answer: only the built package is installed")
    # The text answer ends with the same recommendation.
    st = client("answer-text", [repo])
    res = build_in(st, r, fresh("answer-text-out"), "--install")
    check("\nrecommended by tool@1.0: libcc@* (not installed)" in res.stdout.decode(), f"answer: the text recommendation {res.stdout}")
    # Installed already: the recommendation says so.
    st = client("answer-installed", [repo])
    run(st, "install", "libcc")
    j = json.loads(build_in(st, r, fresh("answer-installed-out"), "--install", "--json").stdout)
    check(j["install"]["recommendations"] == [dict(want[0], installed=True)], f"answer: an installed optional dependency {j}")


if ROOT:
    as_root()
    skipped.append("build and package as an ordinary user: this run is uid 0, where both are refused (checked); the ordinary-user CI job runs them")
else:
    skipped.append("the refusal as root: this run is not uid 0 (the root CI job and the QEMU suite check it)")
    usage()
    success()
    http_sources()
    refusals()
    keyfile_build()
    runs()
    hostile_destdir()
    key_changed()
    for stage in ("publication", "two-writers", "lookup", "cleanup"):
        cache_contention(stage)
    cache_replacement()
    install()
    package_cmd()
    package_recipe()
    faults()
    main_repo = dependencies()
    named_builds()
    named_http_redirects()
    dependency_limits(main_repo)
    dependency_refusals(main_repo)
    https_dependencies(main_repo)
    hostile_dependency(main_repo)
    dependency_lock(main_repo)
    dependency_faults(main_repo)
    configured_limits(main_repo)
    management(main_repo)
    install_answer(main_repo)
server.shutdown()
lines = [f"spam-build: PASS ({checks} checks)"] + [f"SKIP: {s}" for s in skipped]
report.write_text("\n".join(lines) + "\n")
print("\n".join(lines))
