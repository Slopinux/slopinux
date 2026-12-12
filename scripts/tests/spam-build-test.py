#!/usr/bin/env python3
"""Stage 8 #11 part 3 (D-133): `spam build` and `spam package` on the host.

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
failures and kills at every checkpoint. The sandbox is exercised by the QEMU
suite run-test-spam-build.
"""
import functools
import gzip
import hashlib
import http.server
import io
import json
import os
from pathlib import Path
import shutil
import socket
import stat
import struct
import subprocess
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
        (["package", r], "package needs --sign-key FILE"),
        (["build", r, "--sign-key", key, "--key", key], "--key is only valid for local install"),
        (["list", "--sign-key", key], "--sign-key and --output require build or package"),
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
    res = spam(["build", "recipe", "--sign-key", key, "--no-cache", "--time-limit", "5"], cwd=d)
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
    check("downloading" in err(res) and "404" in err(res), f"http: a missing file is refused {err(res)}")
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
    case("https", "https:// sources are refused", mutate=toml_edit('file = "hello-1.0.tar"', 'url = "https://example.com/hello-1.0.tar"'))
    case("build-deps", "needs repository support that is not in this build", build_deps='"cc"')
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
        ("group-readable", SEED, 0o640, "readable by nobody else"),
        ("large", b"0" * 200, 0o600, "too large"),
    ]:
        p = bad / label
        p.write_bytes(data)
        p.chmod(mode)
        d, r, out = recipe("key-" + label, [("file", "hello-1.0.tar", good, [], None)])
        res = spam(["build", r, "--sign-key", p, "--output", out], status=1)
        check(message in err(res) and "stand-in:" not in err(res), f"key {label}: {err(res)}")
        nothing_left(out, "key " + label)
    link = bad / "link"
    link.symlink_to(key)
    d, r, out = recipe("key-link", [("file", "hello-1.0.tar", good, [], None)])
    res = spam(["build", r, "--sign-key", link, "--output", out], status=1)
    check("stand-in:" not in err(res), "key: a symbolic link is not followed")
    check(err(res) == f"spam: the signing key file {link} is a symbolic link, which spam does not follow\n", f"key: link message {err(res)}")
    nothing_left(out, "key link")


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
        s = socket.socket(socket.AF_UNIX)
        s.bind(str(dd / "s"))
        s.close()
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


if ROOT:
    as_root()
    skipped.append("build and package as an ordinary user: this run is uid 0, where both are refused (checked); the ordinary-user CI job runs them")
else:
    skipped.append("the refusal as root: this run is not uid 0 (the root CI job and the QEMU suite check it)")
    usage()
    success()
    http_sources()
    refusals()
    runs()
    hostile_destdir()
    key_changed()
    install()
    package_cmd()
    faults()
server.shutdown()
lines = [f"spam-build: PASS ({checks} checks)"] + [f"SKIP: {s}" for s in skipped]
report.write_text("\n".join(lines) + "\n")
print("\n".join(lines))
