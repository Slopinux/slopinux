"""Stage 8 #9 part 3 integration (D-116), invoked only by the BUILD-confined
spam-core runner. The publisher commands through the real `spam`: key generate,
repo create, publish, sign and rotate-key, with success, usage and failure cases;
key file safety; thresholds met by holders who sign separately; acceptance
criterion 9 built with the real commands only and checked with the real client
commands (repo add/update, install); criterion 7's local half (install from a
repository the commands made); error and self-SIGKILL at every checkpoint of
create, publish, sign and rotate-key, after which a client sees the complete old
or new release and `repo sign` finishes or refuses cleanly; a release that expires
after its publication started; the repository lock;
and no private key byte in any output. Packages are made by spam-core-fixture
(its test seed is the package publisher key). Every path is under
BUILD/test/spam-core.
"""
import errno
import hashlib
import json
import os
import resource
import shutil
import signal
import struct
import subprocess
import time
from runpy import run_path

DAY = 86400
outputs = []          # every publisher command's stdout and stderr
counted = [0]


def date(seconds):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(seconds))


class Pub:
    def __init__(self, c):
        self.c = c
        self.base = c["scratch"] / "publish"
        if self.base.exists():
            shutil.rmtree(self.base)
        self.base.mkdir(mode=0o700)
        self.keys = self.base / "keys"
        self.keys.mkdir(mode=0o700)
        self.far = date(int(time.time()) + 365 * DAY)
        self.counter = 0
        # The package publisher key (spam-core-fixture's seed) as a public key file.
        self.publisher = self.keys / "packages.pub"
        self.publisher.write_text(c["key"].read_bytes().hex() + "\n")
        self.publisher.chmod(0o644)

    # ------------------------------------------------------------------ helpers
    def spam(self, *args, status=0, executable=None, environment=None, cwd=None):
        """A publisher command (no --root: these commands touch no state)."""
        command = [str(executable or self.c["cli"]), *map(str, args)]
        result = subprocess.run(command, cwd=cwd or self.base, env=environment or self.c["env"],
                                capture_output=True, timeout=120)
        counted[0] += 1
        outputs.append(result.stdout + result.stderr)
        assert status is None or result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
        return result

    def value(self, *args, **kw):
        return json.loads(self.spam(*args, "--json", **kw).stdout)

    def error(self, *args, status=1, **kw):
        return json.loads(self.spam(*args, "--json", status=status, **kw).stderr)["error"]

    def key(self, name):
        if not (self.keys / name).exists():
            self.value("key", "generate", self.keys / name)
        return self.keys / name

    def pub(self, name):
        self.key(name)
        return self.keys / f"{name}.pub"

    def archive(self, name, version="1.0.0", dependency="", path=None, architecture="x86_64"):
        self.counter += 1
        result = subprocess.run([self.c["fixture"], "build", name, version, path or f"bin/{name}", "", dependency,
                                 architecture, "755", "", "", "", f"{name} for publishing tests"],
                                input=self.c["payload"], capture_output=True, timeout=30)
        assert result.returncode == 0, result.stderr
        dest = self.base / f"{name}-{version}-{self.counter}.slpkg"
        dest.write_bytes(result.stdout)
        return dest

    def create(self, directory, name="main", prefix="", extra=(), signers=None):
        roles = {r: self.pub(f"{prefix}{r}") for r in ("root", "timestamp", "snapshot", "targets")}
        args = ["repo", "create", directory, "--name", name]
        for r, p in roles.items():
            args += ["--role-key", f"{r}={p}"]
        for r in ("root", "targets", "snapshot", "timestamp"):
            args += ["--expires", f"{r}={self.far}"]
        for r in signers or ("root", "timestamp", "snapshot", "targets"):
            args += ["--signing-key", self.key(f"{prefix}{r}")]
        made = self.value(*args, *extra)
        return made["root_sha256"]

    def publish(self, directory, digest, archives, prefix="", targets=None, extra=(), **kw):
        args = ["repo", "publish", directory, *archives, "--root-sha256", digest, "--publisher-key", self.publisher]
        for r in ("targets", "snapshot", "timestamp"):
            args += ["--expires", f"{r}={self.far}"]
        args += ["--signing-key", self.key(targets or f"{prefix}targets"), "--signing-key", self.key(f"{prefix}snapshot"),
                 "--signing-key", self.key(f"{prefix}timestamp")]
        return self.value(*args, *extra, **kw)

    # A client state (the real client commands, with --root).
    def client(self, label):
        path = self.base / f"client-{label}"
        if path.exists():
            shutil.rmtree(path)
        return path

    def cli(self, state, *args, status=0):
        return self.c["invoke"]([*args, "--json", "--root", state], status=status, add_root=False)

    def cval(self, state, *args, **kw):
        return json.loads(self.cli(state, *args, **kw).stdout)

    def cerr(self, state, *args, status=1):
        return json.loads(self.cli(state, *args, status=status).stderr)["error"]

    def names(self, state):
        return sorted(r["name"] + " " + r["version"] for r in self.cval(state, "search", "a")["results"]
                      + self.cval(state, "search", "e")["results"])


def flip(path, needle=None):
    data = bytearray(path.read_bytes())
    at = data.find(needle) if needle else len(data) // 2
    data[at] ^= 1
    path.write_bytes(bytes(data))


# ---------------------------------------------------------------------- cases
def masked_acl(path, default=False):
    """Linux POSIX ACL v2: a named user entry masked off by mode 0600/0700."""
    data = struct.pack("<I", 2)
    for tag, perm, who in [(1, 7 if path.is_dir() else 6, -1), (2, 4, 65534),
                           (4, 0, -1), (16, 0, -1), (32, 0, -1)]:
        data += struct.pack("<HHi", tag, perm, who)
    try:
        os.setxattr(path, "system.posix_acl_default" if default else "system.posix_acl_access", data)
    except OSError as e:
        if e.errno != errno.EOPNOTSUPP:
            raise
        print("spam-publish: SKIP ACL fixture: filesystem does not support POSIX ACLs")
        return False
    return True


def state_acl_retry(p, existing):
    """A rejected first write must leave neither a new root nor a poisoned lock."""
    parent = p.client("acl-lock" if existing else "acl-root")
    parent.mkdir(mode=0o700)
    state = parent if existing else parent / "state"
    if not masked_acl(parent, default=True):
        return
    command = ("profile", "create", "work", "--user")
    assert "ACL" in p.cerr(state, *command)["message"]
    os.removexattr(parent, "system.posix_acl_default")
    assert not list(parent.iterdir())
    p.cval(state, *command)
    assert (state / "profiles/work").is_dir()
    if existing:
        lock = state / ".lock"
        original = lock.stat()
        assert masked_acl(state, default=True)
        p.cval(state, "profile", "create", "second", "--user")
        assert os.path.samestat(original, lock.stat())
        os.removexattr(state, "system.posix_acl_default")


def private_state(p):
    """A default ACL may leave the current state safe but poison its successor."""
    state = p.client("acl")
    key = p.c["key"]
    assert p.cval(state, "install", p.archive("alpha"), "--key", key, "--user")["changed"]
    profile = state / "profiles/default"
    current = profile / "current"
    selected = os.readlink(current)
    before = p.cval(state, "list", "--user")
    for parent, command in [
        (profile / "generations", ("mark-dependency", "alpha")),
        (state / "profiles", ("profile", "create", "work")),
        (state / "store", ("install", p.archive("beta"), "--key", key)),
    ]:
        if not masked_acl(parent, default=True):
            return
        entries = set(parent.iterdir())
        assert p.cval(state, "list", "--user") == before
        assert "ACL" in p.cerr(state, *command, "--user")["message"]
        assert os.readlink(current) == selected
        assert p.cval(state, "list", "--user") == before
        assert set(parent.iterdir()) == entries
        os.removexattr(parent, "system.posix_acl_default")
    assert p.cval(state, "mark-dependency", "alpha", "--user")["changed"]
    alias = current / "aliases/alpha@1.0.0"
    if masked_acl(alias):
        assert "aliases/alpha@1.0.0" in p.cerr(state, "check", "--user")["message"]


def keys(p):
    """key generate: modes, refusal to replace, unsafe places, usage."""
    made = p.value("key", "generate", p.keys / "k1")
    assert made["public_key_file"] == str(p.keys / "k1") + ".pub" and len(made["public_key"]) == 64, made
    assert (p.keys / "k1").stat().st_mode & 0o777 == 0o600 and (p.keys / "k1.pub").stat().st_mode & 0o777 == 0o644
    assert (p.keys / "k1.pub").read_text() == made["public_key"] + "\n"
    private = (p.keys / "k1").read_bytes()
    assert len(private) == 97 and private.startswith(b"slopinux-ed25519-private-key-v1\n")
    assert p.error("key", "generate", p.keys / "k1")["code"] == "exists"
    assert (p.keys / "k1").read_bytes() == private
    inherited = p.base / "inherited"
    inherited.mkdir(mode=0o700)
    if masked_acl(inherited, default=True):
        assert "ACL" in p.error("key", "generate", inherited / "key")["message"]
        assert not list(inherited.iterdir())
    unsafe = p.base / "unsafe-root"
    unsafe.mkdir(mode=0o700)
    unsafe.chmod(0o1700)
    # --root changes the path only. uid 0 defaults to the shared system scope.
    assert "private" in p.cerr(unsafe, "list", "--user")["message"]
    unsafe.chmod(0o700)
    if masked_acl(unsafe):
        assert "ACL" in p.cerr(unsafe, "list", "--user")["message"]
    assert not list(unsafe.iterdir())
    # A FILE without FILE.pub is never overwritten either (exclusive creation).
    (p.keys / "plain").write_bytes(b"user data")
    assert p.error("key", "generate", p.keys / "plain")["code"] == "exists"
    assert (p.keys / "plain").read_bytes() == b"user data" and not (p.keys / "plain.pub").exists()
    # relative paths are taken from the working directory
    rel = p.value("key", "generate", "keys/k2")
    assert (p.keys / "k2").exists() and rel["private_key"] == "keys/k2"
    human = p.spam("key", "generate", p.keys / "k3").stdout.decode()
    assert "mode 0600" in human and (p.keys / "k3.pub").read_text().strip() in human, human
    # A failed write (no space, here a zero file-size limit) leaves no file behind,
    # so the retry works (review round 2, R2).
    def no_file_writes():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (0, 0))
    failed = subprocess.run([str(p.c["cli"]), "key", "generate", str(p.keys / "full"), "--json"], cwd=p.base,
                            env=p.c["env"], capture_output=True, timeout=60, preexec_fn=no_file_writes)
    outputs.append(failed.stdout + failed.stderr)
    assert failed.returncode == 1, failed
    assert not (p.keys / "full").exists() and not (p.keys / "full.pub").exists(), sorted(os.listdir(p.keys))
    p.value("key", "generate", p.keys / "full")
    interrupted_keys(p)
    for args in [["key"], ["key", "generate"], ["key", "generate", "a", "b"], ["key", "generate", "k", "--root", "/x"],
                 ["key", "list"], ["key", "generate", "k", "--signing-key", "x"]]:
        assert p.error(*args, status=2)["code"] == "usage", args
    # Not inside a repository or a SPAM state directory; not where others can write.
    fake = p.base / "fake-repo"
    fake.mkdir(mode=0o700)
    (fake / "repository.json").write_text("{}")
    assert p.error("key", "generate", fake / "k")["code"] == "invalid" and not (fake / "k").exists()
    state = p.base / "fake-state"
    (state / "profiles").mkdir(parents=True, mode=0o700)
    (state / ".lock").write_text("")
    assert "SPAM state" in p.error("key", "generate", state / "k")["message"]
    shared = p.base / "shared"
    shared.mkdir()
    shared.chmod(0o777)
    assert p.error("key", "generate", shared / "k")["code"] == "invalid" and not (shared / "k").exists()
    link = p.base / "keylink"
    link.symlink_to(p.keys)
    assert p.error("key", "generate", link / "k")["code"] == "invalid" and not (p.keys / "k").exists()


def interrupted_keys(p):
    """#464 (D-233): no interruption leaves a partial file or a private key
    without its public key, and the retry works or says what to remove."""
    directory = p.base / "interrupted"
    directory.mkdir(mode=0o700)
    key, public = directory / "k", directory / "k.pub"

    # Allow half the private file, then terminate the real CLI in its write.
    def stop_in_write():
        signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        resource.setrlimit(resource.RLIMIT_FSIZE, (48, 48))
    killed = subprocess.run([str(p.c["cli"]), "key", "generate", str(key)], cwd=p.base, env=p.c["env"],
                            capture_output=True, timeout=60, preexec_fn=stop_in_write)
    outputs.append(killed.stdout + killed.stderr)
    assert killed.returncode == -signal.SIGXFSZ, killed
    assert not list(directory.iterdir()), sorted(os.listdir(directory))
    # An error or a kill at every checkpoint.
    run = p.spam("key", "generate", key, executable=p.c["fault"])
    steps = [line.split()[2] for line in run.stderr.decode().splitlines() if line.startswith("fault-step: ")]
    assert steps == ["key-written", "key-public-named"], steps
    for number, label in enumerate(steps, 1):
        for stop in (False, True):
            key.unlink(missing_ok=True)
            public.unlink(missing_ok=True)
            env = dict(p.c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if stop else "0")
            p.spam("key", "generate", key, executable=p.c["fault"], status=-9 if stop else 1, environment=env)
            left = sorted(os.listdir(directory))
            if stop and label == "key-public-named":
                assert left == ["k.pub"] and len(public.read_text()) == 65, left
                before = public.read_bytes()
                error = p.error("key", "generate", key)
                assert error["code"] == "exists" and "k.pub already exists without k;" in error["message"], error
                assert "remove it and run the command again" in error["message"], error
                assert public.read_bytes() == before and not key.exists()
                public.unlink()
            else:
                assert not left, (label, stop, left)
            made = p.value("key", "generate", key)
            assert public.read_text() == made["public_key"] + "\n" and key.stat().st_size == 97
            assert (key.stat().st_mode & 0o7777, public.stat().st_mode & 0o7777) == (0o600, 0o644)
    # A name taken after the early check: nothing is replaced, nothing is left.
    for taken, other in ((key, public), (public, key)):
        key.unlink()
        public.unlink()
        env = dict(p.c["env"], SPAM_TEST_HOLD="key-written")
        held = subprocess.Popen([str(p.c["fault"]), "key", "generate", str(key), "--json"], cwd=p.base, env=env,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        while b"fault-hold: " not in (line := held.stderr.readline()):
            assert line, "no hold"
        taken.write_bytes(b"user data")
        out, err = held.communicate(b"x", timeout=60)
        outputs.append(out + err)
        assert held.returncode == 1 and b'"exists"' in err, err
        assert taken.read_bytes() == b"user data" and not other.exists()
        other.write_bytes(b"")


def usage(p, directory, digest):
    d, h = p.far, digest
    k = p.key("root")
    for args in [
        ["repo", "create", directory],
        ["repo", "create", "relative/dir", "--name", "x"],
        ["repo", "publish", directory, "--root-sha256", h],
        ["repo", "publish", directory, "a.slpkg", "--publisher-key", p.publisher, "--expires", f"targets={d}", "--signing-key", k],
        ["repo", "publish", directory, "a.slpkg", "--root-sha256", h, "--publisher-key", p.publisher, "--signing-key", k],
        ["repo", "sign", directory],
        ["repo", "sign", directory, "--root-sha256", h.upper()],
        ["repo", "sign", directory, "--root-sha256", h, "--expires", "timestamp=2030-01-01"],
        ["repo", "sign", directory, "--root-sha256", h, "--expires", "timestamp=2030-01-01T00:00:00+01:00"],
        ["repo", "sign", directory, "--root-sha256", h, "--user"],
        ["repo", "sign", directory, "--root-sha256", h, "--root", "/tmp/x"],
        ["repo", "sign", directory, "--root-sha256", h, "--profile", "p"],
        ["repo", "sign", directory, "--root-sha256", h, "--dry-run"],
        ["repo", "sign", "http://example.org/r", "--root-sha256", h],
        ["repo", "rotate-key", directory, "--root-sha256", h, "--old", k, "--new", k, "--expires", f"root={d}", "--signing-key", k],
        ["repo", "rotate-key", directory, "--root-sha256", h, "--role", "root", "--old", k, "--new", k, "--expires", f"root={d}"],
        ["repo", "rotate-key", directory, "--root-sha256", h, "--role", "targets", "--old", k, "--new", k, "--expires", f"root={d}", "--signing-key", k],
    ]:
        assert p.error(*args, status=2)["code"] == "usage", args
    # Operational refusals (exit 1) before anything is written.
    before = snapshot(directory)
    assert p.error("repo", "sign", directory, "--root-sha256", h)["code"] == "usage"   # nothing pending, no date
    assert p.error("repo", "sign", directory, "--root-sha256", "0" * 64, "--expires", f"timestamp={d}",
                   "--signing-key", p.key("timestamp"))["code"] == "repository"
    past = date(int(time.time()) - 10)
    assert "not in the future" in p.error("repo", "sign", directory, "--root-sha256", h, "--expires", f"timestamp={past}",
                                          "--signing-key", p.key("timestamp"))["message"]
    assert p.error("repo", "sign", directory, "--root-sha256", h, "--expires", f"timestamp={d}",
                   "--signing-key", p.key("root"))["code"] == "usage"   # a key that signs nothing
    assert p.error("repo", "sign", directory, "--root-sha256", h, "--expires", f"timestamp={d}",
                   "--signing-key", p.pub("timestamp"))["code"] == "invalid"   # a public key as a private key
    assert p.error("repo", "sign", p.base / "missing", "--root-sha256", h)["code"] in ("io", "repository")
    assert snapshot(directory) == before


def snapshot(path):
    out = []
    for f in sorted(path.rglob("*")):
        rel = str(f.relative_to(path))
        if f.is_symlink():
            out.append((rel, "link", os.readlink(f)))
        elif f.is_file():
            out.append((rel, f.stat().st_mode & 0o777, hashlib.sha256(f.read_bytes()).hexdigest()))
        else:
            out.append((rel, f.stat().st_mode & 0o777))
    return out


def paired_recipe(p, version):
    source = p.base / f"recipe-{version}"
    source.mkdir()
    (source / "package.toml").write_text(f"""[package]
name = "paired"
version = "{version}"
description = "paired"
license = "MIT"
maintainer = "m"
architecture = ["x86_64"]
[dependencies]
runtime = []
build = []
optional = []
[source]
url = "http://127.0.0.1:1/source.tar"
sha256 = "{'ab' * 32}"
[build]
script = "./build.sh"
""")
    (source / "build.sh").write_text("exit 99\n")
    made = p.value("package", source, "--recipe", "--output", source, "--sign-key", p.key("author"))
    return made, source / (made["sha256"] + ".slrecipe")


def paired_recipes(p):
    """A signed recipe and binary share one targets release; cosigners recheck both."""
    if os.getuid() == 0:
        return  # spam package refuses root.
    directory = p.base / "paired"
    digest = p.create(directory)
    made, archive = paired_recipe(p, "1.0.0")
    binary = p.archive("paired")
    old = (directory / "repository.json").read_bytes()
    flags = ["--root-sha256", digest, "--publisher-key", p.publisher,
             "--expires", f"targets={p.far}", "--signing-key", p.key("targets")]
    assert p.error("repo", "publish", directory, archive, binary, *flags)["code"] == "untrusted"
    flags += ["--publisher-key", p.pub("author")]
    assert p.error("repo", "publish", directory, archive, *flags)["code"] == "invalid"
    for other in (p.archive("paired", "2.0.0"), p.archive("paired", architecture="aarch64")):
        assert p.error("repo", "publish", directory, other, archive, *flags)["code"] == "invalid"
    broken = archive.with_name("broken.slrecipe")
    broken.write_bytes(archive.read_bytes()[:-1])
    assert p.error("repo", "publish", directory, binary, broken, *flags)["code"] == "untrusted"
    assert p.error("repo", "publish", directory, archive, binary, archive, *flags)["code"] == "exists"
    assert not (directory / "recipes").exists()
    # Interrupt after either archive write. Retrying must reuse identical
    # files without making a partial release visible.
    for step in (1, 2):
        env = dict(p.c["env"], SPAM_TEST_STEP=str(step), SPAM_TEST_KILL="1")
        killed = p.spam("repo", "publish", directory, archive, binary, *flags,
                        environment=env, executable=p.c["fault"], status=-9)
        assert f"fault-step: {step} archive-written" in killed.stderr.decode()
        assert (directory / "repository.json").read_bytes() == old and not (directory / "pending").exists()
    pending = p.value("repo", "publish", directory, archive, binary, *flags, status=1)
    ref, = pending["recipes"]
    assert ref["keys"] == [made["public_key"]] and ref["url"] == f"recipes/{archive.name}"
    stored = directory / ref["url"]
    assert stored.read_bytes() == archive.read_bytes()
    sign = ["repo", "sign", directory, "--root-sha256", digest]
    for role in ("snapshot", "timestamp"):
        sign += ["--expires", f"{role}={p.far}", "--signing-key", p.key(role)]
    stored.write_bytes(b"X" + archive.read_bytes()[1:])
    assert p.error(*sign)["code"] == "untrusted"
    assert (directory / "repository.json").read_bytes() == old
    stored.write_bytes(archive.read_bytes())
    done = p.value(*sign)
    assert done["committed"] and done["recipes"] == [ref]
    assert p.error("repo", "publish", directory, archive, *flags)["code"] == "exists"
    state = p.client("paired")
    p.cval(state, "repo", "add", "main", directory, "--root-sha256", digest)
    assert p.cval(state, "info", "paired")["recipe"] == ref
    out = p.base / "fetched"
    out.mkdir()
    fetch = ["fetch-recipe", "paired@1", "--output", out]
    saved = out / archive.name
    stored.write_bytes(b"X" + archive.read_bytes()[1:])
    assert p.cerr(state, *fetch)["code"] == "untrusted" and not list(out.iterdir())
    stored.unlink()
    stored.symlink_to(archive)
    assert p.cerr(state, *fetch)["code"] == "unavailable" and not list(out.iterdir())
    stored.unlink()
    stored.write_bytes(archive.read_bytes())
    saved.symlink_to(binary)
    assert p.cerr(state, *fetch)["code"] == "exists" and saved.is_symlink()
    saved.unlink()
    # Kernel checkpoint: allow exactly half the archive, then kill the
    # real client on its next write. No timing dependence or test hook.
    def interrupt_save():
        signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        limit = archive.stat().st_size // 2
        resource.setrlimit(resource.RLIMIT_FSIZE, (limit, limit))
    p.c["invoke"]([*fetch, "--root", state], status=-signal.SIGXFSZ, add_root=False, setup=interrupt_save)
    assert not list(out.iterdir())
    result = p.cval(state, *fetch)
    assert result["recipe"] == ref and result["repository"] == "main" and result["path"] == str(saved)
    assert saved.read_bytes() == archive.read_bytes() and saved.stat().st_mode & 0o777 == 0o600
    assert p.cerr(state, *fetch)["code"] == "exists"
    saved.unlink()
    p.cval(state, "install", "paired")
    p.cval(state, "verify", "paired")
    clean = ["repo", "clean", directory, "--root-sha256", digest]
    assert not p.value(*clean)["deleted"] and stored.exists()
    p.value("repo", "unpublish", directory, "paired@1.0.0", "--reason", "withdrawn",
            "--root-sha256", digest, "--expires", f"targets={p.far}", "--signing-key", p.key("targets"), status=1)
    assert p.error(*clean)["code"] == "pending" and stored.exists()
    assert p.value(*sign)["committed"]
    assert made["sha256"] not in (directory / "metadata/targets/3.json").read_text()
    assert stored.read_bytes() == archive.read_bytes()
    p.cval(state, "update")
    assert p.cerr(state, *fetch) and not list(out.iterdir())
    history = directory / "metadata/targets/2.json"
    original = history.read_bytes()
    history.write_bytes(original[:-4])
    unrelated = stored.with_name("a" * 64 + ".slrecipe")
    unrelated.write_bytes(b"untracked")
    # Current signed metadata independently authorizes binary cleanup.
    old_package = f"packages/{hashlib.sha256(binary.read_bytes()).hexdigest()}.slpkg"
    assert p.value(*clean)["deleted"] == [old_package] and stored.read_bytes() == archive.read_bytes()

    # Keep the signed text intact and change just one hex digit of the signature.
    envelope = json.loads(original)
    signature, = envelope["signatures"]
    sig = signature["sig"].encode()
    assert original.count(sig) == 1
    invalid = original.replace(sig, (b"1" if sig.startswith(b"0") else b"0") + sig[1:])
    # Sign the same pair as targets v2 in another "main" repository where
    # this repository's snapshot key is authorized to sign targets.
    other = p.base / "other-policy"
    other_root = p.create(other, prefix="other-", extra=[
        "--role-key", f"targets={p.pub('snapshot')}", "--threshold", "targets=1"])
    author = ["--publisher-key", p.pub("author")]
    assert p.publish(other, other_root, [binary, archive], prefix="other-", targets="snapshot",
                     extra=author)["committed"]
    wrong_role = (other / "metadata/targets/2.json").read_bytes()
    alternate = json.loads(wrong_role)
    signer, = alternate["signatures"]
    assert signer["key"] == p.pub("snapshot").read_text().strip()
    # Only the issuance second can differ between the two targets documents.
    expected, actual = json.loads(envelope["signed"]), json.loads(alternate["signed"])
    actual["issued"] = expected["issued"]
    assert actual == expected
    for rejected in (invalid, wrong_role):
        history.write_bytes(rejected)
        before = snapshot(directory)
        assert not p.value(*clean)["deleted"] and snapshot(directory) == before
    history.write_bytes(original)
    stored.unlink()
    stored.symlink_to(archive)
    assert ref["url"] in p.value(*clean)["left"] and stored.is_symlink()
    stored.unlink()
    stored.write_bytes(b"damaged")
    assert ref["url"] in p.value(*clean)["left"] and stored.read_bytes() == b"damaged"
    stored.write_bytes(archive.read_bytes())
    assert p.value(*clean)["deleted"] == [ref["url"]] and not stored.exists()
    assert not p.value(*clean)["deleted"] and unrelated.read_bytes() == b"untracked"
    later = p.base / "later"
    root = p.create(later)
    p.publish(later, root, [binary])
    result = p.publish(later, root, [archive], extra=["--publisher-key", p.pub("author")])
    assert result["added"] == [] and result["recipes"] == [ref] and result["committed"]

    # The last historical release contains both pairs. Only v1 is withdrawn.
    _, recipe2 = paired_recipe(p, "2.0.0")
    binary2 = p.archive("paired", "2.0.0")
    assert p.publish(later, root, [binary2, recipe2], extra=author)["committed"]
    unpublish = run_path(str(p.c["root"] / "scripts/tests/spam-unpublish-test.py"))["unpublish_args"]
    assert p.value(*unpublish(p, later, root, "paired@1.0.0"))["committed"]
    deleted = p.value("repo", "clean", later, "--root-sha256", root)["deleted"]
    assert sorted(deleted) == [old_package, ref["url"]], deleted
    assert all(not (later / path).exists() for path in deleted)
    live_package = f"packages/{hashlib.sha256(binary2.read_bytes()).hexdigest()}.slpkg"
    assert (later / live_package).read_bytes() == binary2.read_bytes()
    assert (later / "recipes" / recipe2.name).read_bytes() == recipe2.read_bytes()


def basics(p):
    """create, publish, a client installs (criterion 7's local half with no fixture
    program writing metadata), sign, rotate-key, unsafe signing keys."""
    directory = p.base / "repo"
    digest = p.create(directory)
    assert digest == hashlib.sha256((directory / "metadata/root/1.json").read_bytes()).hexdigest()
    assert sorted(str(f.relative_to(directory)) for f in directory.rglob("*") if f.is_file()) == [
        "metadata/root/1.json", "metadata/snapshot/1.json", "metadata/targets/1.json", "repository.json"]
    assert all(f.stat().st_mode & 0o777 == (0o755 if f.is_dir() else 0o644) for f in [directory, *directory.rglob("*")])
    assert p.error("repo", "create", directory, "--name", "main", *sum((["--role-key", f"{r}={p.pub(r)}"] for r in
                   ("root", "timestamp", "snapshot", "targets")), []), "--expires", f"root={p.far}", "--expires",
                   f"targets={p.far}", "--signing-key", p.key("root"))["code"] == "exists"
    usage(p, directory, digest)
    lib = p.archive("libgreet", path="lib/greet")
    h1 = p.archive("hello", dependency="libgreet@>=1.0.0")
    out = p.publish(directory, digest, [h1, lib])
    assert out["committed"] and [a["name"] for a in out["added"]] == ["hello", "libgreet"], out
    assert out["add_command"] == f"spam repo add main {directory} --root-sha256 {digest}"
    sha = hashlib.sha256(h1.read_bytes()).hexdigest()
    assert (directory / f"packages/{sha}.slpkg").read_bytes() == h1.read_bytes()
    human = p.spam("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                   "--signing-key", p.key("timestamp")).stdout.decode()
    assert "the release is in place" in human and f"--root-sha256 {digest}" in human, human
    # The client: add by fingerprint, install by name, run.
    state = p.client("basic")
    added = p.cval(state, "repo", "add", "main", directory, "--root-sha256", digest)
    assert added["repository"]["status"] == "ok" and added["repository"]["packages"] == 2, added
    assert p.cval(state, "install", "hello")["changed"]
    tree = state / "profiles/default/current/tree"
    if not p.c.get("no_payload_run"):  # set only by a developer's driver under Rosetta
        ran = subprocess.run([tree / "bin/hello"], capture_output=True, timeout=10)
        assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    # The same name and version again is refused (exists); nothing changes.
    before = snapshot(directory)
    assert p.error("repo", "publish", directory, h1, "--root-sha256", digest, "--publisher-key", p.publisher,
                   "--expires", f"targets={p.far}", "--expires", f"snapshot={p.far}", "--expires", f"timestamp={p.far}",
                   "--signing-key", p.key("targets"), "--signing-key", p.key("snapshot"),
                   "--signing-key", p.key("timestamp"))["code"] == "exists"
    # An archive signed by a key the command was not given.
    other = p.pub("not-the-publisher")
    assert p.error("repo", "publish", directory, p.archive("x"), "--root-sha256", digest, "--publisher-key", other,
                   "--expires", f"targets={p.far}", "--signing-key", p.key("targets"))["code"] == "untrusted"
    # Unsafe signing key files are refused before anything is read.
    loose = p.keys / "loose"
    loose.write_bytes((p.keys / "targets").read_bytes())
    sign = ("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}", "--signing-key", loose)
    for mode in (0o700, 0o4600, 0o2600, 0o1600):
        loose.chmod(mode)
        assert "chmod 600" in p.error(*sign)["message"]
    loose.chmod(0o600)
    if masked_acl(loose):
        assert loose.stat().st_mode & 0o7777 == 0o600
        assert "ACL" in p.error(*sign)["message"]
    loose.chmod(0o640)
    assert "chmod 600" in p.error("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                                  "--signing-key", loose)["message"]
    inside = directory / "k"
    inside.write_bytes((p.keys / "timestamp").read_bytes())
    inside.chmod(0o600)
    assert "inside" in p.error("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                               "--signing-key", inside)["message"]
    inside.unlink()
    assert snapshot(directory) == before
    # Upgrade: a new version, the client updates and installs it.
    h2 = p.archive("hello", "2.0.0", dependency="libgreet@>=1.0.0")
    p.publish(directory, digest, [h2])
    p.cval(state, "update")
    assert p.cval(state, "install", "hello@2")["changed"]
    variants(p, directory, digest, state)
    return directory, digest, state


def variants(p, directory, digest, state):
    """The targets architecture rule (PR #109): disjoint architecture variants of one
    version publish in one run and in two and the x86_64 one installs; overlaps
    (the same architecture, a build-metadata twin, any) are refused with a clear
    message before anything is signed."""
    x86 = p.archive("hello", "3.0.0", dependency="libgreet@>=1.0.0")
    arm = p.archive("hello", "3.0.0", dependency="libgreet@>=1.0.0", architecture="aarch64")
    out = p.publish(directory, digest, [x86, arm])
    assert out["committed"] and [a["architecture"] for a in out["added"]] == [["x86_64"], ["aarch64"]], out
    riscv = p.archive("hello", "3.0.0", dependency="libgreet@>=1.0.0", architecture="riscv64")
    assert p.publish(directory, digest, [riscv])["committed"]
    p.cval(state, "update")
    assert p.cval(state, "install", "hello@3")["changed"]
    installed = p.cval(state, "info", "hello@3")
    assert installed["installed"] and installed["version"] == "3.0.0", installed
    x86_sha = hashlib.sha256(x86.read_bytes()).hexdigest()
    assert (state / f"cache/{x86_sha}.slpkg").exists(), "the x86_64 variant was the one fetched"
    if not p.c.get("no_payload_run"):
        ran = subprocess.run([state / "profiles/default/current/tree/bin/hello"], capture_output=True, timeout=10)
        assert ran.returncode == 0, ran
    before = snapshot(directory)
    for archive, what in [(p.archive("hello", "3.0.0", dependency="libgreet@>=1.0.0"), "the same architecture again"),
                          (p.archive("hello", "3.0.0+rebuild.1", dependency="libgreet@>=1.0.0"), "a build-metadata twin"),
                          (p.archive("hello", "3.0.0", dependency="libgreet@>=1.0.0", architecture="any"), "any")]:
        error = p.error("repo", "publish", directory, archive, "--root-sha256", digest, "--publisher-key", p.publisher,
                        "--expires", f"targets={p.far}", "--expires", f"snapshot={p.far}", "--expires", f"timestamp={p.far}",
                        "--signing-key", p.key("targets"), "--signing-key", p.key("snapshot"), "--signing-key", p.key("timestamp"))
        assert error["code"] == "exists" and "once per architecture" in error["message"], (what, error)
    two = [p.archive("hello", "4.0.0", architecture="sparc"), p.archive("hello", "4.0.0+b", architecture="sparc")]
    error = p.error("repo", "publish", directory, *two, "--root-sha256", digest, "--publisher-key", p.publisher,
                    "--expires", f"targets={p.far}", "--signing-key", p.key("targets"))
    assert error["code"] == "exists" and "another archive of this command" in error["message"], error
    assert snapshot(directory) == before


def thresholds(p):
    """Holders who sign separately; the release stays pending and invisible."""
    directory = p.base / "repo-threshold"
    for name in ("ta", "tb", "tc"):
        p.pub(name)
    args = ["repo", "create", directory, "--name", "multi", "--role-key", f"root={p.pub('m-root')}",
            "--role-key", f"timestamp={p.pub('m-timestamp')}", "--role-key", f"snapshot={p.pub('m-snapshot')}",
            "--role-key", f"targets={p.pub('ta')}", "--role-key", f"targets={p.pub('tb')}", "--role-key",
            f"targets={p.pub('tc')}", "--threshold", "targets=2"]
    for r in ("root", "targets", "snapshot", "timestamp"):
        args += ["--expires", f"{r}={p.far}"]
    made = p.value(*args, "--signing-key", p.key("m-root"), "--signing-key", p.key("ta"), "--signing-key", p.key("tb"),
                   "--signing-key", p.key("m-snapshot"), "--signing-key", p.key("m-timestamp"))
    digest = made["root_sha256"]
    state = p.client("threshold")
    p.cval(state, "repo", "add", "multi", directory, "--root-sha256", digest)
    archive = p.archive("tool")
    result = p.spam("repo", "publish", directory, archive, "--root-sha256", digest, "--publisher-key", p.publisher,
                    "--expires", f"targets={p.far}", "--signing-key", p.key("ta"), "--json", status=1)
    report, error = json.loads(result.stdout), json.loads(result.stderr)["error"]
    assert error["code"] == "incomplete" and "targets has 1 of 2 signatures" in error["message"], error
    assert not report["committed"] and report["roles"][0]["thresholds"][0]["signatures"] == 1
    assert (directory / "pending/targets.json").exists()
    assert p.cval(state, "update")[0]["last_update"] == "ok" and p.cval(state, "search", "tool")["results"] == []
    assert p.error("repo", "publish", directory, p.archive("other"), "--root-sha256", digest, "--publisher-key", p.publisher,
                   "--expires", f"targets={p.far}", "--signing-key", p.key("ta"))["code"] == "pending"
    human = p.spam("repo", "sign", directory, "--root-sha256", digest, status=1).stdout.decode()
    assert "NEEDS SIGNATURES" in human and "1 of 2" in human and "still to be created" in human, human
    second = p.spam("repo", "sign", directory, "--root-sha256", digest, "--signing-key", p.key("tc"), "--json", status=1)
    assert json.loads(second.stdout)["roles"][0]["complete"], second
    done = p.value("repo", "sign", directory, "--root-sha256", digest, "--expires", f"snapshot={p.far}", "--expires",
                   f"timestamp={p.far}", "--signing-key", p.key("m-snapshot"), "--signing-key", p.key("m-timestamp"))
    assert done["committed"] and not (directory / "pending").exists(), done
    p.cval(state, "update")
    assert [r["name"] for r in p.cval(state, "search", "tool")["results"]] == ["tool"]


def recipe_preservation(p):
    """Reject unpaired additions and changes to existing recipes during renewal."""
    suite = run_path(str(p.c["root"] / "scripts/tests/spam-repo-test.py"))["Suite"]
    # Suite resets scratch/repo; basics() keeps p.base/repo for later clients.
    scratch = p.base / "recipe-preservation"
    scratch.mkdir(mode=0o700)
    s = suite(dict(p.c, scratch=scratch))
    directory = s.base / "recipes"
    archive = s.archive("paired")
    packages = [(archive, f"packages/{hashlib.sha256(archive.read_bytes()).hexdigest()}.slpkg")]
    recipe = s.recipe("paired")
    root = s.publish(directory, "main", roots=[s.root()], packages=packages, recipes=[recipe])["1"]
    # Test-only role keys from repo-fixture.rs and spam-repo-test.py's ROLES.
    for i, role in enumerate(("timestamp", "snapshot", "targets"), 3):
        key = p.keys / f"recipe-{role}"
        key.touch(mode=0o600)
        key.write_text(f"slopinux-ed25519-private-key-v1\na7{i:02x}{'5c' * 30}\n")

    sign = ["repo", "sign", directory, "--root-sha256", root]
    assert p.error(*sign, "--expires", f"targets={p.far}", "--signing-key", p.key("recipe-targets"))["code"] == "incomplete"
    finish = [*sign, "--expires", f"snapshot={p.far}", "--expires", f"timestamp={p.far}",
              "--signing-key", p.key("recipe-snapshot"), "--signing-key", p.key("recipe-timestamp")]
    pending = directory / "pending/targets.json"
    original = pending.read_bytes()

    def check_release(version):
        state = p.client("recipe")
        p.cval(state, "repo", "add", "main", directory, "--root-sha256", root)
        assert p.cval(state, "repo", "list")[0]["versions"]["targets"] == version
        assert p.cval(state, "info", "paired")["recipe"] == recipe
        assert p.cval(state, "install", "paired")["changed"]

    # Re-sign each variant so signature validation cannot mask the policy check.
    for label, entries in (("add", [recipe, dict(recipe, name="extra")]),
                           ("replace", [dict(recipe, length=124)]), ("remove", [])):
        variant = s.base / label
        s.publish(variant, "main", packages=packages, recipes=entries, version=2)
        pending.write_bytes((variant / "metadata/targets/2.json").read_bytes())
        before = snapshot(directory)
        error = p.error(*finish)
        reason = "a new recipe lacks a matching binary" if label == "add" else "changes existing recipe entries"
        assert error["code"] == "repository" and reason in error["message"], (label, error)
        assert snapshot(directory) == before, label
        check_release(1)

    pending.write_bytes(original)
    assert p.value(*finish)["committed"]
    check_release(2)


def criterion9(p):
    """Every case of acceptance criterion 9 with repositories made by the commands."""
    directory = p.base / "repo-c9"
    digest = p.create(directory, name="c9", prefix="c9-")
    ok = p.archive("okpkg")
    p.publish(directory, digest, [ok], prefix="c9-")
    state = p.client("c9")
    p.cval(state, "repo", "add", "c9", directory, "--root-sha256", digest)
    fork = p.base / "repo-c9-fork"
    shutil.copytree(directory, fork)
    # Tampered package: the archive's bytes changed after publishing.
    victim = p.archive("victim")
    p.publish(directory, digest, [victim], prefix="c9-")
    p.cval(state, "update")
    stored = directory / f"packages/{hashlib.sha256(victim.read_bytes()).hexdigest()}.slpkg"
    original = stored.read_bytes()
    flip(stored)
    assert p.cerr(state, "install", "victim")["code"] == "untrusted"
    stored.write_bytes(original)
    # Tampered metadata: a client refuses it, and so does every publisher command.
    targets = sorted((directory / "metadata/targets").iterdir(), key=lambda f: int(f.stem))[-1]
    keep = targets.read_bytes()
    flip(targets, b"victim")
    fresh = p.client("c9-fresh")
    assert p.cerr(fresh, "repo", "add", "c9", directory, "--root-sha256", digest)["code"] == "repository"
    assert p.error("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                   "--signing-key", p.key("c9-timestamp"))["code"] == "repository"
    targets.write_bytes(keep)
    # Expired metadata: a timestamp signed to expire in 3 s, refused once expired,
    # repaired by re-signing.
    soon = date(int(time.time()) + 3)
    p.value("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={soon}",
            "--signing-key", p.key("c9-timestamp"))
    p.cval(state, "update")
    time.sleep(4)
    failed = p.cerr(state, "update")
    assert failed["code"] == "repository" and "expired" in failed["message"], failed
    assert p.cerr(state, "install", "okpkg")["code"] == "unavailable"
    p.value("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
            "--signing-key", p.key("c9-timestamp"))
    p.cval(state, "update")
    # An older release (rollback): yesterday's repository.json put back.
    old = (fork / "repository.json").read_bytes()
    current = (directory / "repository.json").read_bytes()
    (directory / "repository.json").write_bytes(old)
    failed = p.cerr(state, "update")
    assert failed["code"] == "repository" and "rollback" in failed["message"], failed
    (directory / "repository.json").write_bytes(current)
    p.cval(state, "update")
    # An unknown key: another repository of the same name made with other keys.
    stranger = p.base / "repo-c9-stranger"
    p.create(stranger, name="c9", prefix="x9-")
    (directory / "repository.json").write_bytes((stranger / "repository.json").read_bytes())
    failed = p.cerr(state, "update")
    assert failed["code"] == "repository" and "signature" in failed["message"], failed
    (directory / "repository.json").write_bytes(current)
    p.cval(state, "update")
    # Key rotation and revocation of the targets key: root 2, old clients follow,
    # and targets signed by the removed key (made in the fork, which still trusts
    # it) are refused once copied in.
    rotated = p.value("repo", "rotate-key", directory, "--root-sha256", digest, "--role", "targets", "--old",
                      p.pub("c9-targets"), "--new", p.pub("c9-targets2"), *sum((["--expires", f"{r}={p.far}"] for r in
                      ("root", "targets", "snapshot", "timestamp")), []), "--signing-key", p.key("c9-root"),
                      "--signing-key", p.key("c9-targets"), "--signing-key", p.key("c9-targets2"),
                      "--signing-key", p.key("c9-snapshot"), "--signing-key", p.key("c9-timestamp"))
    assert rotated["committed"] and rotated["root_version"] == 2, rotated
    assert p.cval(state, "update")[0]["last_update"] == "ok"
    assert p.cval(state, "repo", "list")[0]["versions"]["root"] == 2
    assert p.error("repo", "publish", directory, p.archive("late"), "--root-sha256", digest, "--publisher-key", p.publisher,
                   "--expires", f"targets={p.far}", "--signing-key", p.key("c9-targets"))["code"] == "usage"
    evil = p.archive("evil")
    fork_digest = hashlib.sha256((fork / "metadata/root/1.json").read_bytes()).hexdigest()
    assert fork_digest == digest
    # The fork has none of the newer files; advance it past the real versions first.
    for _ in range(4):
        p.value("repo", "sign", fork, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                "--expires", f"snapshot={p.far}", "--expires", f"targets={p.far}", "--signing-key", p.key("c9-targets"),
                "--signing-key", p.key("c9-snapshot"), "--signing-key", p.key("c9-timestamp"))
    p.publish(fork, digest, [evil], prefix="c9-")
    before_files = {f for f in directory.rglob("*") if f.is_file()}
    entry_point = (directory / "repository.json").read_bytes()
    for sub in ("metadata/targets", "metadata/snapshot", "packages"):
        for f in (fork / sub).iterdir():
            if not (directory / sub / f.name).exists():
                shutil.copy(f, directory / sub / f.name)
    # A client of its own: it keeps the floors of the attacker's timestamp and
    # snapshot files (signed by keys that are still valid), as TUF requires.
    victim_client = p.client("c9-revoked")
    p.cval(victim_client, "repo", "add", "c9", directory, "--root-sha256", digest)
    (directory / "repository.json").write_bytes((fork / "repository.json").read_bytes())
    failed = p.cerr(victim_client, "update")
    assert failed["code"] == "repository" and "targets metadata lacks" in failed["message"], failed
    assert p.cerr(victim_client, "install", "evil")["code"] in ("unavailable", "not-found")
    for f in {f for f in directory.rglob("*") if f.is_file()} - before_files:
        f.unlink()
    (directory / "repository.json").write_bytes(entry_point)
    assert p.cval(state, "update")[0]["last_update"] == "ok"
    # Root rotation: root 3 needs the old and the new root key; signed by the new
    # key alone it stays pending, and that file put in place is refused by clients.
    half = p.spam("repo", "rotate-key", directory, "--root-sha256", digest, "--role", "root", "--old",
                  p.pub("c9-root"), "--new", p.pub("c9-root2"), "--expires", f"root={p.far}", "--signing-key",
                  p.key("c9-root2"), "--json", status=1)
    assert json.loads(half.stderr)["error"]["code"] == "incomplete"
    shutil.copy(directory / "pending/root.json", directory / "metadata/root/3.json")
    failed = p.cerr(state, "update")
    assert failed["code"] == "repository" and "root" in failed["message"], failed
    (directory / "metadata/root/3.json").unlink()
    done = p.value("repo", "sign", directory, "--root-sha256", digest, "--signing-key", p.key("c9-root"))
    assert done["committed"] and done["root_version"] == 3
    assert p.cval(state, "update")[0]["last_update"] == "ok" and p.cval(state, "repo", "list")[0]["versions"]["root"] == 3
    # A client added with the first fingerprint follows the whole chain.
    late = p.client("c9-late")
    assert p.cval(late, "repo", "add", "c9", directory, "--root-sha256", digest)["repository"]["versions"]["root"] == 3
    assert p.cval(late, "install", "okpkg")["changed"]


def matrices(p, directory, digest):
    """Error and self-SIGKILL at every checkpoint of each publisher command."""
    c = p.c
    lines = []
    work = p.base / "matrix-repo"
    client = p.base / "matrix-client"
    base_client = p.client("matrix-base")
    p.cval(base_client, "repo", "add", "main", directory, "--root-sha256", digest)
    baseline = p.base / "matrix-baseline"
    if baseline.exists():
        shutil.rmtree(baseline)
    shutil.copytree(directory, baseline)
    shutil.copytree(base_client, p.base / "matrix-client-baseline")
    new_pkg = p.archive("matrixpkg")
    far = p.far

    def reset():
        for path in (work, client):
            if path.exists():
                shutil.rmtree(path)
        shutil.copytree(baseline, work)
        shutil.copytree(p.base / "matrix-client-baseline", client)
        # The client's list names the baseline directory; point it at the copy.
        listing = client / "repositories/list.json"
        data = json.loads(listing.read_text())
        data["repositories"][0]["url"] = str(work)
        listing.write_text(json.dumps(data, separators=(",", ":")))
        listing.chmod(0o600 if not c["ROOT"] else 0o644)

    def k(name):
        return ["--signing-key", p.key(name)]

    every = sum((["--expires", f"{r}={far}"] for r in ("targets", "snapshot", "timestamp")), [])
    cases = [
        ("publish", ["repo", "publish", work, new_pkg, "--root-sha256", digest, "--publisher-key", p.publisher, *every,
                     *k("targets"), *k("snapshot"), *k("timestamp")], 7,
         lambda names: "matrixpkg 1.0.0" in names),
        ("sign", ["repo", "sign", work, "--root-sha256", digest, *every, *k("targets"), *k("snapshot"), *k("timestamp")], 6,
         lambda names: True),
        ("rotate-key", ["repo", "rotate-key", work, "--root-sha256", digest, "--role", "snapshot", "--old", p.pub("snapshot"),
                        "--new", p.pub("snapshot2"), "--expires", f"root={far}", "--expires", f"snapshot={far}", "--expires",
                        f"timestamp={far}", *k("root"), *k("snapshot"), *k("snapshot2"), *k("timestamp")], 6,
         lambda names: True),
    ]
    for label, args, expected, new_seen in cases:
        reset()
        calibration = p.spam(*args, executable=c["fault"])
        steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
        assert len(steps) == expected, (label, steps)
        assert steps[-1].endswith(" pending-removed") and any(s.endswith(" pending-written") for s in steps), steps
        for number in range(1, len(steps) + 1):
            for killed in (False, True):
                reset()
                env = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                p.spam(*args, executable=c["fault"], status=-9 if killed else 1, environment=env)
                # The client sees the complete old or the complete new release.
                assert p.cval(client, "repo", "update")[0]["last_update"] == "ok", (label, number, killed)
                # Finishing: repo sign commits a pending release or has nothing to do.
                finish = p.spam("repo", "sign", work, "--root-sha256", digest, "--json", status=None)
                if finish.returncode != 0:
                    assert json.loads(finish.stderr)["error"]["code"] == "usage", (label, number, killed, finish.stderr)
                assert not (work / "pending").exists(), (label, number, killed)
                assert p.cval(client, "repo", "update")[0]["last_update"] == "ok", (label, number, killed)
                leftovers = [f.name for f in work.iterdir() if f.name.startswith((".tmp-", ".old-"))]
                if label == "publish" and not new_seen(p.names(client)):
                    # Interrupted before the commit point: publishing again works.
                    p.spam(*args)
                    p.cval(client, "repo", "update")
                if label == "publish":
                    assert new_seen(p.names(client)), (label, number, killed)
                # The next command removes any leftover and works.
                p.value("repo", "sign", work, "--root-sha256", digest, "--expires", f"timestamp={far}", *k("timestamp"))
                assert not [f.name for f in work.iterdir() if f.name.startswith((".tmp-", ".old-"))]
                del leftovers
        lines.append(f"{label}: {len(steps)} checkpoints, error and SIGKILL at each")
    # create: before the commit nothing can be added; afterwards everything.
    target = p.base / "matrix-create"

    def create_args():
        args = ["repo", "create", target, "--name", "made"]
        for r in ("root", "timestamp", "snapshot", "targets"):
            args += ["--role-key", f"{r}={p.pub('mc-' + r)}"]
        for r in ("root", "targets", "snapshot", "timestamp"):
            args += ["--expires", f"{r}={far}"]
        for r in ("root", "timestamp", "snapshot", "targets"):
            args += k("mc-" + r)
        return args
    if target.exists():
        shutil.rmtree(target)
    calibration = p.spam(*create_args(), executable=c["fault"])
    steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert len(steps) == 7, steps
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            shutil.rmtree(target)
            env = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            p.spam(*create_args(), executable=c["fault"], status=-9 if killed else 1, environment=env)
            fresh = p.client("matrix-create")
            pending, root1 = target / "pending/root.json", target / "metadata/root/1.json"
            # The fingerprint of an interrupted create is that of the root file it
            # signed: pending/root.json until the commit, metadata/root/1.json after.
            made = hashlib.sha256((pending if pending.exists() else root1).read_bytes()).hexdigest()
            added = p.cli(fresh, "repo", "add", "made", target, "--root-sha256", made, status=None)
            if added.returncode != 0:
                assert not root1.exists() and json.loads(added.stderr)["error"]["code"] == "repository", (number, killed)
            finish = p.spam("repo", "sign", target, "--root-sha256", made, "--json", status=None)
            assert finish.returncode == 0 or json.loads(finish.stderr)["error"]["code"] == "usage", finish.stderr
            assert not (target / "pending").exists(), (number, killed)
            fresh = p.client("matrix-create")
            p.cval(fresh, "repo", "add", "made", target, "--root-sha256", made)
    lines.append(f"create: {len(steps)} checkpoints, error and SIGKILL at each")
    return lines


def concurrency(p, directory, digest):
    """Two publisher commands on one directory: the second is busy; a client
    reads the old release meanwhile."""
    helpers = run_path(str(p.c["root"] / "scripts/tests/spam-profiles-test.py"))
    held, release = helpers["held"], helpers["release"]
    state = p.client("concurrent")
    p.cval(state, "repo", "add", "main", directory, "--root-sha256", digest)
    args = ["repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}", "--signing-key",
            p.key("timestamp"), "--json"]
    c = dict(p.c, scratch=p.base)
    for mode in (0o775, 0o757):
        directory.chmod(mode)
        try:
            assert p.error(*args[:-1])["code"] == "repository"
        finally:
            directory.chmod(0o755)
    legacy = directory / ".lock"
    legacy.touch()
    for label in ("pending-written", "timestamp-written"):
        proc = held(c, args, label)
        try:
            # Replacing a legacy lock file must not admit a second writer.
            legacy.unlink()
            legacy.write_text("legacy")
            assert p.error(*args[:-1])["code"] == "busy"
            assert p.cval(state, "update")[0]["last_update"] == "ok"
        finally:
            status, _, err = release(proc)
        assert status == 0, err
    assert legacy.read_text() == "legacy"
    legacy.unlink()
    assert p.cval(state, "update")[0]["last_update"] == "ok"


def lost_key(p):
    """Owner answer (2026-12-07): a lost targets key is replaced under the root key
    alone. Through the real commands: an existing client updates and installs, a
    fresh client adds the repository, targets signed with the lost key later are
    refused, and an attempt without the root key changes nothing."""
    directory = p.base / "repo-lost"
    digest = p.create(directory, name="lost", prefix="lk-")
    p.publish(directory, digest, [p.archive("lostpkg")], prefix="lk-")
    state = p.client("lost")
    p.cval(state, "repo", "add", "lost", directory, "--root-sha256", digest)
    fork = p.base / "repo-lost-fork"
    if fork.exists():
        shutil.rmtree(fork)
    shutil.copytree(directory, fork)
    every = sum((["--expires", f"{r}={p.far}"] for r in ("root", "targets", "snapshot", "timestamp")), [])
    rotate = ["repo", "rotate-key", directory, "--root-sha256", digest, "--role", "targets", "--old", p.pub("lk-targets"),
              "--new", p.pub("lk-targets2"), *every]
    before = snapshot(directory)
    assert p.error(*rotate, "--signing-key", p.key("lk-targets2"), "--signing-key", p.key("lk-snapshot"),
                   "--signing-key", p.key("lk-timestamp"))["code"] == "usage"
    assert snapshot(directory) == before, "a rotation without the root key changed the directory"
    done = p.value(*rotate, "--signing-key", p.key("lk-root"), "--signing-key", p.key("lk-targets2"),
                   "--signing-key", p.key("lk-snapshot"), "--signing-key", p.key("lk-timestamp"))
    assert done["committed"] and done["root_version"] == 2, done
    assert p.cval(state, "update")[0]["last_update"] == "ok"
    assert p.cval(state, "install", "lostpkg")["changed"]
    fresh = p.client("lost-fresh")
    assert p.cval(fresh, "repo", "add", "lost", directory, "--root-sha256", digest)["repository"]["versions"]["root"] == 2
    # Whoever holds the lost key signs a newer release in the copy that still trusts it.
    for _ in range(3):
        p.value("repo", "sign", fork, "--root-sha256", digest, *sum((["--expires", f"{r}={p.far}"] for r in ("targets", "snapshot", "timestamp")), []),
                "--signing-key", p.key("lk-targets"), "--signing-key", p.key("lk-snapshot"), "--signing-key", p.key("lk-timestamp"))
    p.publish(fork, digest, [p.archive("thief")], prefix="lk-")
    victim = p.client("lost-victim")
    p.cval(victim, "repo", "add", "lost", directory, "--root-sha256", digest)
    for sub in ("metadata/targets", "metadata/snapshot", "packages"):
        for f in (fork / sub).iterdir():
            if not (directory / sub / f.name).exists():
                shutil.copy(f, directory / sub / f.name)
    shutil.copy(fork / "repository.json", directory / "repository.json")
    failed = p.cerr(victim, "update")
    assert failed["code"] == "repository" and "targets metadata lacks" in failed["message"], failed
    assert p.cerr(p.client("lost-late"), "repo", "add", "lost", directory, "--root-sha256", digest)["code"] == "repository"


def retained(p):
    """Review round 3, interaction (b): a client removes the repository and adds
    it again, resuming its retained trusted state, across a publisher release, a
    key rotation and a lost-key rotation, and once while a lost-key rotation is
    held between repository.json and its root file. Each time the retained state
    leads to an accepted update; in the held moment the update and the re-add are
    refused cleanly and the retained state still resumes once the rotation is
    finished. The resumed state keeps its rollback protection."""
    helpers = run_path(str(p.c["root"] / "scripts/tests/spam-profiles-test.py"))
    held, release = helpers["held"], helpers["release"]
    directory = p.base / "repo-retained"
    digest = p.create(directory, name="kept", prefix="rt-")
    signer = {r: f"rt-{r}" for r in ("root", "targets", "snapshot", "timestamp")}

    def k(*names):
        return sum((["--signing-key", p.key(n)] for n in names), [])

    def expires(*roles):
        return sum((["--expires", f"{r}={p.far}"] for r in roles), [])

    def publish(name):
        p.value("repo", "publish", directory, p.archive(name), "--root-sha256", digest, "--publisher-key", p.publisher,
                *expires("targets", "snapshot", "timestamp"), *k(signer["targets"], signer["snapshot"], signer["timestamp"]))

    def rotate(role, new, lost):
        closure = {"targets": ("targets", "snapshot", "timestamp"), "snapshot": ("snapshot", "timestamp"),
                   "timestamp": ("timestamp",)}[role]
        signers = [signer["root"], new] + [signer[r] for r in closure if r != role]
        if not lost:
            signers.append(signer[role])
        args = ["repo", "rotate-key", directory, "--root-sha256", digest, "--role", role, "--old", p.pub(signer[role]),
                "--new", p.pub(new), *expires("root", *closure), *k(*signers)]
        signer[role] = new
        return args

    def removed():
        out = p.cval(state, "repo", "remove", "kept")
        assert out["retained"] and out["dropped"] is None, out

    def resumed(expected, root):
        added = p.cval(state, "repo", "add", "kept", directory, "--root-sha256", digest)
        assert added["resumed"] and added["warning"] is None, added
        assert added["repository"]["versions"]["root"] == root, added
        assert p.cval(state, "update")[0]["last_update"] == "ok"
        assert expected in p.names(state), (expected, p.names(state))

    publish("keepone")
    state = p.client("retained")
    p.cval(state, "repo", "add", "kept", directory, "--root-sha256", digest)
    older = (directory / "repository.json").read_bytes()
    # A release while the repository is removed.
    removed()
    publish("keeptwo")
    resumed("keeptwo 1.0.0", 1)
    # The resumed state kept its rollback protection: the older repository.json is refused.
    newest = (directory / "repository.json").read_bytes()
    (directory / "repository.json").write_bytes(older)
    failed = p.cerr(state, "update")
    assert failed["code"] == "repository" and "rollback refused" in failed["message"], failed
    (directory / "repository.json").write_bytes(newest)
    # A key rotation (the old key signs too), then a release with the new key.
    removed()
    p.value(*rotate("targets", "rt-targets2", lost=False))
    publish("keepthree")
    resumed("keepthree 1.0.0", 2)
    # A lost-key rotation of the timestamp key (the client resets its floors; spam-unit pins that).
    removed()
    p.value(*rotate("timestamp", "rt-timestamp2", lost=True))
    publish("keepfour")
    resumed("keepfour 1.0.0", 3)
    # A lost-key rotation of the snapshot key held between repository.json and root 4.
    proc = held(dict(p.c, scratch=p.base), [*rotate("snapshot", "rt-snapshot2", lost=True), "--json"], "timestamp-written")
    try:
        refused = p.cerr(state, "update")
        assert refused["code"] == "repository" and "snapshot metadata lacks" in refused["message"], refused
        removed()
        early = p.cerr(state, "repo", "add", "kept", directory, "--root-sha256", digest)
        assert early["code"] == "repository" and "retained trusted state" in early["message"], early
    finally:
        status, out, err = release(proc)
        outputs.append(out + err)
        counted[0] += 1
    assert status == 0 and json.loads(out)["root_version"] == 4, (status, out, err)
    resumed("keepfour 1.0.0", 4)


def expired_resume(p):
    """Review round 4 (the maintainer's P2) through the real binary: a lost-key
    rotation of the snapshot key stopped at `timestamp-written`, once by an error
    and once by SIGKILL, its documents dated to expire 30 s after that variant
    starts (keys made beforehand, so only the rotation and one client update must
    fit in the window; one wait covers both variants). Before expiry a
    client is refused with a signature error (the live repository.json needs the
    new root). Once expired, resuming with `repo sign` puts the signed release in
    place (pending/ is gone, root 2 is the signed root) and fails `expired`, asking
    for a renewal instead of the removal of pending/; the client then sees an
    expired repository; the renewal commits root 3 and the client and a fresh one
    are accepted."""
    c = p.c
    runs = []
    for killed in (False, True):
        directory = p.base / f"repo-expired-{int(killed)}"
        prefix = f"ex{int(killed)}-"
        digest = p.create(directory, name="exp", prefix=prefix)
        p.publish(directory, digest, [p.archive("exppkg")], prefix=prefix)
        state = p.client(f"expired-{int(killed)}")
        p.cval(state, "repo", "add", "exp", directory, "--root-sha256", digest)
        keys = ["--old", p.pub(f"{prefix}snapshot"), "--new", p.pub(f"{prefix}snapshot2"),
                "--signing-key", p.key(f"{prefix}root"), "--signing-key", p.key(f"{prefix}snapshot2"),
                "--signing-key", p.key(f"{prefix}timestamp")]
        runs.append((killed, directory, prefix, digest, state, keys))
    deadline = 0
    for killed, directory, prefix, digest, state, keys in runs:
        until = int(time.time()) + 30
        deadline = max(deadline, until)
        args = ["repo", "rotate-key", directory, "--root-sha256", digest, "--role", "snapshot", *keys,
                *sum((["--expires", f"{r}={date(until)}"] for r in ("root", "snapshot", "timestamp")), [])]
        env = dict(c["env"], SPAM_TEST_STEP="3", SPAM_TEST_KILL="1" if killed else "0")
        stopped = p.spam(*args, executable=c["fault"], status=-9 if killed else 1, environment=env)
        steps = [line for line in stopped.stderr.decode().splitlines() if line.startswith("fault-step:")]
        assert steps[-1] == "fault-step: 3 timestamp-written", (killed, steps)
        refused = p.cerr(state, "update")
        assert time.time() < until, "a rotation and one client update took longer than the 30 s validity"
        assert refused["code"] == "repository" and "snapshot metadata lacks" in refused["message"], (killed, refused)
    time.sleep(max(0.0, deadline - time.time()) + 2)
    for killed, directory, prefix, digest, state, _ in runs:
        signed_root = (directory / "pending/root.json").read_bytes()
        resumed = p.error("repo", "sign", directory, "--root-sha256", digest)
        assert resumed["code"] == "expired" and "remove" not in resumed["message"], (killed, resumed)
        assert not (directory / "pending").exists(), killed
        assert (directory / "metadata/root/2.json").read_bytes() == signed_root, killed
        failed = p.cerr(state, "update")
        assert failed["code"] == "repository" and "expired" in failed["message"], (killed, failed)
        renewed = p.value("repo", "sign", directory, "--root-sha256", digest,
                          *sum((["--expires", f"{r}={p.far}"] for r in ("root", "snapshot", "timestamp")), []),
                          "--signing-key", p.key(f"{prefix}root"), "--signing-key", p.key(f"{prefix}snapshot2"),
                          "--signing-key", p.key(f"{prefix}timestamp"))
        assert renewed["committed"] and renewed["root_version"] == 3, (killed, renewed)
        assert p.cval(state, "update")[0]["last_update"] == "ok" and "exppkg 1.0.0" in p.names(state), killed
        fresh = p.client(f"expired-fresh-{int(killed)}")
        added = p.cval(fresh, "repo", "add", "exp", directory, "--root-sha256", digest)
        assert added["repository"]["versions"]["root"] == 3, (killed, added)


def answers(p):
    """Owner answers kept as built: private keys only from files."""
    directory = p.base / "repo"
    digest = hashlib.sha256((directory / "metadata/root/1.json").read_bytes()).hexdigest()
    for source in ("/dev/stdin", "-"):
        error = p.error("repo", "sign", directory, "--root-sha256", digest, "--expires", f"timestamp={p.far}",
                        "--signing-key", source)
        assert error["code"] in ("invalid", "io", "repository"), (source, error)


def secrets(p):
    """No private key byte in any output of the suite."""
    for f in p.keys.iterdir():
        data = f.read_bytes()
        if f.suffix == ".pub" or not data.startswith(b"slopinux-ed25519-private-key-v1\n"):
            continue
        hexed = data[32:96]
        raw = bytes.fromhex(hexed.decode())
        for out in outputs:
            assert hexed not in out and raw not in out, f"private key {f.name} appears in output"
    return len(outputs)


def test(c):
    p = Pub(c)
    state_acl_retry(p, existing=False)
    state_acl_retry(p, existing=True)
    private_state(p)
    keys(p)
    directory, digest, _ = basics(p)
    paired_recipes(p)
    thresholds(p)
    before = snapshot(directory)
    recipe_preservation(p)
    assert snapshot(directory) == before, "recipe fixtures changed the publisher repository"
    criterion9(p)
    concurrency(p, directory, digest)
    lost_key(p)
    retained(p)
    expired_resume(p)
    answers(p)
    lines = matrices(p, directory, digest)
    n = secrets(p)
    c["matrix"].extend(lines)
    c["matrix"].append(f"publishing: {counted[0]} publisher commands, no private key in {n} outputs")
