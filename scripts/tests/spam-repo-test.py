"""Stage 8 #9 part 2 integration (D-114), invoked only by the BUILD-confined
spam-core runner. Repository commands through the real `spam`: repo add/list/
remove/update, update, search, info and install by name from signed local
repositories (dependencies from repositories, the cache), every case of
acceptance criterion 9 with nothing installed or changed when it must fail,
selection across several repositories, scopes and profiles, usage and failure
cases, fault and self-SIGKILL matrices of the new steps and the scope lock.
Repositories are written by the test-only spam-repo-fixture (test seeds).
Every path is under BUILD/test/spam-core; HOME points there.
"""
import fcntl
import hashlib
import json
import os
import shutil
import subprocess
import time

ROLES = {"root": {"keys": [0, 1, 2], "threshold": 2}, "timestamp": {"keys": [3], "threshold": 1},
         "snapshot": {"keys": [4], "threshold": 1}, "targets": {"keys": [5], "threshold": 1}}
DAY = 86400


class Suite:
    def __init__(self, c):
        self.c = c
        self.base = c["scratch"] / "repo"
        if self.base.exists():
            shutil.rmtree(self.base)
        self.base.mkdir(mode=0o700)
        self.counter = 0
        self.fixture = c["build"] / "bin/spam-repo-fixture"
        result = subprocess.run([self.fixture, "keys"], capture_output=True, timeout=30, check=True)
        self.seeds = result.stdout.decode().split()
        self.publisher = c["key"].read_bytes().hex()
        self.payload = (c["build"] / "bin/slophello").read_bytes()

    # ------------------------------------------------------------- helpers
    def now(self):
        return int(time.time())

    def archive(self, name, version="1.0.0", path=None, dependency="", architecture="x86_64",
                description="Core test", provides="", conflicts="", mode="755"):
        """A signed archive (fixture seed; the publisher key is the core test key)."""
        self.counter += 1
        path = path or f"bin/{name}"
        result = subprocess.run([self.c["fixture"], "build", name, version, path, "", dependency,
                                 architecture, mode, "", provides, conflicts, description],
                                input=self.payload, capture_output=True, timeout=30)
        assert result.returncode == 0, result.stderr
        dest = self.base / f"pkg-{name}-{version}-{self.counter}.slpkg"
        dest.write_bytes(result.stdout)
        return dest

    def recipe(self, name):
        digest = "ab" * 32
        return {"kind": "recipe", "recipe_format": 1, "name": name, "version": "1.0.0",
                "architecture": ["x86_64"], "url": f"recipes/{digest}.slrecipe",
                "length": 123, "sha256": digest, "keys": [self.publisher]}

    def root(self, version=1, roles=None, signers=(0, 1), issued=None, expires=None):
        now = self.now()
        return {"version": version, "issued": issued if issued is not None else now - 100,
                "expires": expires if expires is not None else now + 365 * DAY,
                "signers": list(signers), "roles": roles or ROLES}

    def publish(self, directory, name, roots=(), packages=(), version=1, issued=None, expires=None,
                signers=([3], [4], [5]), versions=None, recipes=(), roles=None, synthetic=None):
        """Write a repository version; returns {root version: SHA-256 hex}.
        packages: (archive, url) or (archive, url, [publisher keys the entry names instead])."""
        now = self.now()
        release = None
        if version is not None:
            release = {"timestamp": version, "snapshot": version, "targets": version,
                       "issued": issued if issued is not None else now - 100,
                       "expires": expires or [now + DAY, now + 7 * DAY, now + 30 * DAY],
                       "signers": [list(s) for s in signers],
                       "packages": [self.entry(p) for p in packages],
                       "recipes": list(recipes)}
            if versions:
                release.update(versions)
            if roles:
                release["roles"] = roles
            if synthetic:
                release["synthetic"] = synthetic
        spec = {"dir": str(directory), "name": name, "roots": list(roots), "release": release}
        result = subprocess.run([self.fixture, "write"], input=json.dumps(spec).encode(),
                                capture_output=True, timeout=60)
        assert result.returncode == 0, result.stderr
        return json.loads(result.stdout)["roots"]

    def entry(self, p):
        """(archive, url), (archive, url, [listed keys]) or (archive, url, {fixture fields})."""
        out = {"file": str(p[0]), "url": p[1], "keys": [self.publisher]}
        if len(p) > 2:
            out.update(p[2] if isinstance(p[2], dict) else {"listed": p[2]})
        return out

    def state(self, label):
        path = self.base / f"state-{label}"
        if path.exists():
            shutil.rmtree(path)
        return path

    def spam(self, state, *args, status=0, executable=None, environment=None):
        return self.c["invoke"]([*args, "--json", "--root", state], status=status, add_root=False,
                                executable=executable or self.c["cli"],
                                environment=environment or self.c["env"])

    def value(self, state, *args, **kwargs):
        out = self.spam(state, *args, **kwargs).stdout
        return json.loads(out)

    def error(self, state, *args, status=1, **kwargs):
        result = self.spam(state, *args, status=status, **kwargs)
        return json.loads(result.stderr)["error"]

    def names(self, state, profile=None):
        extra = ["--profile", profile] if profile else []
        return {(p["name"], p["version"]) for p in self.value(state, "list", *extra)}

    def snapshot(self, path):
        return self.c["snapshot"](path)


def standard(s, label="main", extra=()):
    """A repository with hello 1.0.0 and 2.0.0 (both need libgreet) and libgreet."""
    directory = s.base / f"repo-{label}"
    if directory.exists():
        shutil.rmtree(directory)
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    h1 = s.archive("hello", "1.0.0", dependency="libgreet@>=1.0.0", description="Says Hello")
    h2 = s.archive("hello", "2.0.0", dependency="libgreet@>=1.0.0", description="Says Hello")
    packages = [(lib, "packages/libgreet-1.0.0.slpkg"), (h1, "packages/hello-1.0.0.slpkg"),
                (h2, "packages/hello-2.0.0.slpkg"), *extra]
    roots = s.publish(directory, label, roots=[s.root()], packages=packages)
    return directory, roots["1"], packages


def add(s, state, name, directory, digest, status=0):
    return s.spam(state, "repo", "add", name, directory, "--root-sha256", digest, status=status)


def usage(s, state):
    """Usage errors exit 2 with code usage and change nothing."""
    digest = "ab" * 32
    for args in [["repo"], ["repo", "bogus"], ["repo", "add"], ["repo", "add", "main"],
                 ["repo", "add", "main", "/srv/r"], ["repo", "add", "main", "/srv/r", "--root-sha256", digest.upper()],
                 ["repo", "add", "main", "/srv/r", "--root-sha256", digest[1:]],
                 ["repo", "add", "main", "relative/dir", "--root-sha256", digest],
                 ["repo", "add", "main", "/srv/../r", "--root-sha256", digest],
                 ["repo", "add", "-bad", "/srv/r", "--root-sha256", digest],
                 ["repo", "add", "main", "/srv/r", "extra", "--root-sha256", digest],
                 ["repo", "add", "main", "/srv/r", "--root-sha256", digest, "--profile", "work"],
                 ["repo", "add", "main", "/srv/r", "--root-sha256", digest, "--dry-run"],
                 ["repo", "list", "extra"], ["repo", "remove"], ["repo", "remove", "a", "b"],
                 ["repo", "update", "a", "b"], ["update", "a", "b"], ["search"], ["search", ""],
                 ["search", "a", "b"], ["list", "--root-sha256", digest], ["install", "hello", "--root-sha256", digest],
                 ["search", "x", "--profile", "work"], ["update", "--dry-run"]]:
        error = s.error(state, *args, status=2)
        assert error["code"] == "usage", (args, error)
    # http:// is accepted since Stage 8 #10 part 2 (D-118; its refusals and its
    # use are in scripts/tests/spam-http-repo-test.py); https:// without --ca is
    # refused (D-120: no CA certificates are shipped; spam-https-repo-test.py).
    for url, what in [("https://example.org/r", "needs --ca FILE")]:
        error = s.error(state, "repo", "add", "main", url, "--root-sha256", digest, status=2)
        assert error["code"] == "usage" and what in error["message"], error
    assert not state.exists()


def basics(s):
    c = s.c
    state = s.state("basic")
    usage(s, state)
    # Read-only commands on a missing state create nothing.
    assert s.value(state, "repo", "list") == [] and not state.exists()
    assert s.value(state, "search", "hello") == {"results": [], "skipped": [], "removed": []} and not state.exists()
    assert s.value(state, "update") == [] and not state.exists()
    assert s.error(state, "info", "hello")["code"] == "not-found"
    assert s.error(state, "repo", "remove", "main")["code"] == "not-found"
    assert s.error(state, "repo", "update", "main")["code"] == "not-found"
    assert not state.exists()
    directory, digest, packages = standard(s)
    # Failures of repo add add nothing.
    error = s.error(state, "repo", "add", "main", s.base / "missing", "--root-sha256", digest)
    assert error["code"] == "repository" and "reading root metadata failed" in error["message"], error
    assert s.error(state, "repo", "add", "main", directory, "--root-sha256", "1" * 64)["code"] == "repository"
    error = s.error(state, "repo", "add", "other", directory, "--root-sha256", digest)
    assert error["code"] == "repository" and "names another repository" in error["message"], error
    assert s.value(state, "repo", "list") == []
    link = s.base / "repo-link"
    if not link.exists():
        link.symlink_to(directory)
    assert s.error(state, "repo", "add", "main", link, "--root-sha256", digest)["code"] == "repository"
    added = s.value(state, "repo", "add", "main", directory, "--root-sha256", digest)
    assert added["changed"] and added["repository"]["status"] == "ok", added
    assert added["repository"]["packages"] == 3 and added["repository"]["versions"]["targets"] == 1
    assert s.error(state, "repo", "add", "main", directory, "--root-sha256", digest)["code"] == "exists"
    rows = s.value(state, "repo", "list")
    assert [r["name"] for r in rows] == ["main"] and rows[0]["url"] == str(directory), rows
    assert rows[0]["root_sha256"] == digest and rows[0]["last_update"] == "ok"
    # Modes: the scope's (private: 0700/0600; as root with --root: system, 0755/0644).
    repos = state / "repositories"
    dmode, fmode = (0o755, 0o644) if c["ROOT"] else (0o700, 0o600)
    assert repos.stat().st_mode & 0o777 == dmode
    assert all(p.stat().st_mode & 0o777 == fmode for p in repos.iterdir())
    # search: names and descriptions, any case.
    found = s.value(state, "search", "HeLLo")["results"]
    assert [(r["name"], r["version"], r["repository"]) for r in found] == [("hello", "2.0.0", "main")], found
    assert found[0]["versions"] == ["2.0.0", "1.0.0"] and found[0]["description"] == "Says Hello"
    assert [r["name"] for r in s.value(state, "search", "greeting")["results"]] == ["libgreet"]
    assert s.value(state, "search", "nothing-matches")["results"] == []
    human = s.c["invoke"](["search", "hello", "--root", state], add_root=False).stdout.decode()
    assert "hello 2.0.0 (main): Says Hello" in human, human
    # info of packages that are not installed.
    info = s.value(state, "info", "hello")
    assert info["installed"] is False and info["version"] == "2.0.0" and info["repository"] == "main", info
    assert info["runtime"] == ["libgreet@>=1.0.0"] and info["versions"] == ["2.0.0", "1.0.0"]
    assert s.value(state, "info", "hello@1")["version"] == "1.0.0"
    assert s.error(state, "info", "hello@3")["code"] == "not-found"
    assert s.error(state, "info", "absent")["code"] == "not-found"
    # Install by name: newest version, its dependency from the repository.
    before = s.snapshot(state)
    dry = s.value(state, "install", "hello", "--dry-run")
    assert dry["dry_run"] and not dry["changed"] and s.snapshot(state) == before
    assert not (state / "cache").exists()
    result = s.value(state, "install", "hello@1")
    assert result["changed"], result
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    info = s.value(state, "info", "hello")
    assert info["installed"] and info["repository"] == "main" and info["reason"] == "explicit", info
    assert s.value(state, "info", "libgreet")["reason"] == "dependency"
    cache = sorted(p.name for p in (state / "cache").iterdir())
    assert cache == sorted(f"{hashlib.sha256(p[0].read_bytes()).hexdigest()}.slpkg" for p in packages[:2]), cache
    tree = state / "profiles/default/current/tree"
    ran = subprocess.run([tree / "bin/hello"], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    # A second version side by side; the default moves to the explicit install.
    s.value(state, "install", "hello")
    assert s.names(state) == {("hello", "1.0.0"), ("hello", "2.0.0"), ("libgreet", "1.0.0")}
    assert s.value(state, "current", "hello")["version"] == "2.0.0"
    s.value(state, "use", "hello@1.0.0")
    assert s.value(state, "current", "hello")["version"] == "1.0.0"
    aliased = state / "profiles/default/current/aliases/hello@2.0.0/bin/hello"
    ran = subprocess.run([aliased], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    # An explicit install of an installed version makes it the default (D-090);
    # installing the installed default again is no change (open question 3).
    moved = s.value(state, "install", "hello@2")
    assert moved["plan"] == [{"action": "default", "from": "1.0.0", "name": "hello", "to": "2.0.0"}], moved
    unchanged = s.value(state, "install", "hello@2")
    assert not unchanged["changed"] and unchanged["plan"] == [], unchanged
    # The cache is used: the repository's archive may disappear.
    (directory / "packages/hello-2.0.0.slpkg").rename(directory / "hidden.slpkg")
    s.value(state, "remove", "hello@2.0.0")
    s.value(state, "install", "hello@2")
    assert ("hello", "2.0.0") in s.names(state)
    s.value(state, "remove", "hello@2.0.0")
    error = s.error(state, "install", "absent")
    assert error["code"] == "not-found", error
    # A cached archive that no longer matches: check reports it; an install
    # deletes it and fetches the archive again (owners' answer of 2026-12-07).
    # Here the repository's copy is gone, so the fetch fails and nothing is
    # installed.
    cached = state / "cache" / f"{hashlib.sha256((directory / 'hidden.slpkg').read_bytes()).hexdigest()}.slpkg"
    good = cached.read_bytes()
    cached.write_bytes(good[:-1] + bytes([good[-1] ^ 1]))
    error = s.error(state, "check")
    assert error["code"] == "modified" and "cache" in error["message"], error
    before = s.snapshot(state / "profiles")
    error = s.error(state, "install", "hello@2")
    assert error["code"] == "fetch" and "hello@2.0.0" in error["message"], error
    assert s.snapshot(state / "profiles") == before and not cached.exists()
    (directory / "hidden.slpkg").rename(directory / "packages/hello-2.0.0.slpkg")
    s.value(state, "install", "hello@2")
    assert cached.read_bytes() == good and s.value(state, "check")["ok"]
    # spam update is repo update; an update without changes keeps the state file.
    files = sorted(p.name for p in repos.iterdir())
    assert [r["last_update"] for r in s.value(state, "update")] == ["ok"]
    assert [r["name"] for r in s.value(state, "repo", "update", "main")] == ["main"]
    assert sorted(p.name for p in repos.iterdir()) == files
    # repo remove keeps installed packages; they are still checked and verified.
    removed = s.value(state, "repo", "remove", "main")
    assert removed["changed"] and s.value(state, "repo", "list") == []
    assert ("hello", "1.0.0") in s.names(state) and s.value(state, "verify", "hello@1.0.0")["ok"]
    assert s.value(state, "check")["ok"]
    assert s.error(state, "install", "libgreet@2")["code"] == "not-found"
    assert s.error(state, "info", "absent")["code"] == "not-found"
    # Ordinary users cannot change the system scope's repositories (D-093 decision 7).
    if os.geteuid() != 0:
        for args in [["repo", "add", "main", directory, "--root-sha256", digest], ["repo", "remove", "main"],
                     ["repo", "update"], ["update"]]:
            r = c["invoke"]([*args, "--system", "--json"], status=1, add_root=False)
            assert json.loads(r.stderr)["error"]["code"] == "permission", r.stderr
    return directory, digest


def user_scope(s, directory, digest):
    """The default user state under HOME: install links ~/.local/bin (root: --user)."""
    c = s.c
    home = s.base / "home"
    if home.exists():
        shutil.rmtree(home)
    home.mkdir(mode=0o700)
    env = dict(c["env"], HOME=str(home))
    flags = ["--user"] if c["ROOT"] else []

    def run(*args, status=0):
        r = c["invoke"]([*args, *flags, "--json"], status=status, add_root=False, environment=env)
        return json.loads(r.stdout) if status == 0 else json.loads(r.stderr)["error"]
    run("repo", "add", "main", directory, "--root-sha256", digest)
    run("install", "hello@1")
    link = home / ".local/bin/hello"
    assert link.is_symlink(), list((home / ".local/bin").iterdir())
    ran = subprocess.run([link], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    assert not (home / ".local/bin/libgreet").exists()
    # A named profile uses the scope's repositories; its packages are its own.
    run("profile", "create", "work")
    r = c["invoke"](["install", "hello@2", "--profile", "work", *flags, "--json"], add_root=False, environment=env)
    assert json.loads(r.stdout)["changed"]
    state = home / ".local/share/spam"
    assert (state / "profiles/work/current/tree/bin/hello").exists()
    link.unlink()
    temp = state / "repositories" / (".tmp-" + "a" * 32)
    temp.touch(mode=0o600)
    cache = state / "cache"
    cache.mkdir(mode=0o700, exist_ok=True)
    for i in range(32769):
        (cache / f"extra-{i}").touch()
    error = run("check", status=1)
    assert link.is_symlink() and not temp.exists()
    assert str(cache) in error["message"] and "nothing was changed" not in error["message"], error
    # Reuse the oversized directory to exercise profile discovery before update.
    profiles = state / "profiles"
    profiles.rename(state / "saved-profiles")
    profiles.symlink_to("saved-profiles")
    try:
        error = run("repo", "update", status=1)
        assert str(profiles) in error["message"], error
    finally:
        profiles.unlink()
    cache.rename(profiles)
    try:
        error = run("repo", "update", status=1)
        assert str(profiles) in error["message"] and "32,768" in error["message"], error
    finally:
        profiles.rename(cache)
        (state / "saved-profiles").rename(profiles)
    for entry in cache.glob("extra-*"):
        entry.unlink()
    listed = lambda *extra: {(p["name"], p["version"]) for p in run("list", *extra)}
    assert listed("--profile", "work") == {("hello", "2.0.0"), ("libgreet", "1.0.0")}
    assert listed() == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    assert run("check")["ok"]
    repos = state / "repositories"
    state_files = sorted(p for p in repos.iterdir() if p.name.startswith("s-") and p.name.endswith(".json"))
    assert state_files, list(repos.iterdir())
    for i in range(32769):
        (repos / f"extra-{i}").touch()
    error = run("repo", "remove", "main", "--forget", status=1)
    assert error["code"] == "cleanup" and str(repos) in error["message"] and "32,768" in error["message"], error
    assert "the next successful update deletes them" in error["message"], error
    assert "nothing was changed" not in error["message"], error
    assert all(p.exists() for p in state_files), state_files
    for entry in repos.glob("extra-*"):
        entry.unlink()
    run("repo", "update")
    assert not any(p.name.startswith("s-") for p in repos.iterdir()), list(repos.iterdir())


def criterion9(s):
    """Acceptance criterion 9 through the commands: each case's defined result,
    and nothing installed or changed when it must fail."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    pk = [(lib, "packages/libgreet.slpkg"), (hello, "packages/hello.slpkg")]

    def fresh(label, **publish):
        directory = s.base / f"c9-{label}"
        if directory.exists():
            shutil.rmtree(directory)
        roots = s.publish(directory, "c9", roots=[s.root()], packages=publish.pop("packages", pk), **publish)
        state = s.state(f"c9-{label}")
        return directory, roots["1"], state

    def refused(state, args, code, text):
        before = s.snapshot(state)
        error = s.error(state, *args)
        assert error["code"] == code and text in error["message"], (args, error)
        assert s.snapshot(state) == before, args
        return error

    def nothing_installed(state):
        assert s.value(state, "list") == []

    # Tampered package: same length, one byte changed in the repository.
    directory, digest, state = fresh("package")
    add(s, state, "c9", directory, digest)
    archive = directory / "packages/hello.slpkg"
    data = archive.read_bytes()
    archive.write_bytes(data[:100] + bytes([data[100] ^ 1]) + data[101:])
    refused(state, ["install", "hello"], "untrusted", "SHA-256 differs")
    nothing_installed(state)
    assert not (state / "cache").exists() or not any((state / "cache").iterdir())
    archive.write_bytes(data + b"x")
    refused(state, ["install", "hello"], "untrusted", "length differs")
    archive.write_bytes(data)
    # A package signed by a key the metadata does not name (unknown publisher key).
    directory, digest, state = fresh("publisher", packages=[(lib, "packages/libgreet.slpkg", [s.seeds[9]]),
                                                            (hello, "packages/hello.slpkg")])
    add(s, state, "c9", directory, digest)
    refused(state, ["install", "hello"], "untrusted", "publisher key")
    nothing_installed(state)
    # Tampered metadata: one byte of the targets file.
    directory, digest, state = fresh("metadata")
    add(s, state, "c9", directory, digest)
    s.publish(directory, "c9", packages=pk, version=2)
    targets = directory / "metadata/targets/2.json"
    t = bytearray(targets.read_bytes())
    t[len(t) // 2] ^= 1
    targets.write_bytes(bytes(t))
    error = s.error(state, "update")
    assert error["code"] == "repository" and "targets metadata" in error["message"], error
    row = s.value(state, "repo", "list")[0]
    # The accepted timestamp and snapshot were persisted (D-091 "Persisting").
    assert row["last_update"] == "binding:targets" and row["versions"]["timestamp"] == 2, row
    assert row["versions"]["targets"] == 1 and row["status"] == "unavailable", row
    refused(state, ["install", "hello"], "unavailable", "repository c9 is unavailable")
    nothing_installed(state)
    # A replay of release 1 after the failed update is still a rollback.
    s.publish(directory, "c9", packages=pk, version=1)
    error = s.error(state, "update")
    assert "rollback" in error["message"] and s.value(state, "repo", "list")[0]["last_update"] == "rollback:timestamp", error
    # Expired metadata: refused at add, at update, and at install without update.
    now = s.now()
    directory, digest, state = fresh("expired", expires=[now - 10, now + DAY, now + DAY], issued=now - 100)
    refused(state, ["repo", "add", "c9", directory, "--root-sha256", digest], "repository", "timestamp metadata has expired")
    assert not (state / "repositories/list.json").exists()
    directory, digest, state = fresh("expiring", expires=[now + 3, now + DAY, now + DAY])
    add(s, state, "c9", directory, digest)
    time.sleep(max(0, now + 4 - s.now()))
    error = refused(state, ["install", "hello"], "unavailable", "timestamp metadata has expired")
    assert s.value(state, "repo", "list")[0]["reason"] == "expired:timestamp"
    assert s.value(state, "search", "hello")["skipped"][0]["reason"] == "expired:timestamp"
    assert s.error(state, "info", "hello")["code"] == "unavailable"
    nothing_installed(state)
    # A wrong clock: metadata issued well in the future.
    directory = s.base / "c9-clock"
    if directory.exists():
        shutil.rmtree(directory)
    future = s.now() + 3600
    roots = s.publish(directory, "c9", roots=[s.root(issued=future - 10, expires=future + DAY)], packages=pk,
                      issued=future, expires=[future + DAY, future + DAY, future + DAY])
    state = s.state("c9-clock")
    refused(state, ["repo", "add", "c9", directory, "--root-sha256", roots["1"]], "repository", "clock")
    # An older snapshot: timestamp 3 listing snapshot and targets 1 (rollback).
    directory, digest, state = fresh("rollback")
    add(s, state, "c9", directory, digest)
    s.publish(directory, "c9", packages=pk, version=2)
    s.value(state, "update")
    s.publish(directory, "c9", packages=pk, version=1, versions={"timestamp": 3})
    error = s.error(state, "update")
    assert error["code"] == "repository" and "older than the trusted version" in error["message"], error
    assert s.value(state, "repo", "list")[0]["last_update"] == "rollback:snapshot"
    nothing_installed(state)
    # Unknown key: targets signed by a key no root lists.
    directory, digest, state = fresh("unknown")
    add(s, state, "c9", directory, digest)
    s.publish(directory, "c9", packages=pk, version=2, signers=([3], [4], [9]))
    error = s.error(state, "update")
    assert s.value(state, "repo", "list")[0]["last_update"] == "signature:targets", error
    refused(state, ["install", "hello"], "unavailable", "lacks its threshold")
    # Key rotation: root 2 replaces timestamp key 3 by 8; 8's timestamp is accepted.
    directory, digest, state = fresh("rotation")
    add(s, state, "c9", directory, digest)
    rotated = dict(ROLES, timestamp={"keys": [8], "threshold": 1})
    s.publish(directory, "c9", roots=[s.root(2, rotated)], packages=pk, version=2, signers=([8], [4], [5]))
    rows = s.value(state, "update")
    assert rows[0]["last_update"] == "ok" and rows[0]["versions"]["root"] == 2, rows
    s.value(state, "install", "hello")
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    # Revoked key: after the rotation, a timestamp signed by the old key 3.
    s.publish(directory, "c9", packages=pk, version=3, signers=([3], [4], [5]))
    before = s.snapshot(state / "profiles")
    error = s.error(state, "update")
    assert s.value(state, "repo", "list")[0]["last_update"] == "signature:timestamp", error
    assert s.snapshot(state / "profiles") == before
    # A root rotation lacking the old root threshold is refused.
    directory, digest, state = fresh("rootrotation")
    add(s, state, "c9", directory, digest)
    s.publish(directory, "c9", roots=[s.root(2, dict(ROLES, root={"keys": [9, 10], "threshold": 2}), signers=(9, 10))],
              version=None)
    s.error(state, "update")
    assert s.value(state, "repo", "list")[0]["last_update"] == "root-rotation"


def selection(s):
    """D-091 decisions 7, 11 and 14 through install, info and search."""
    def repo(label, packages, **kw):
        directory = s.base / f"sel-{label}"
        if directory.exists():
            shutil.rmtree(directory)
        roots = s.publish(directory, label, roots=[s.root()], packages=packages, **kw)
        return directory, roots["1"]
    one = repo("one", [(s.archive("tool", "1.0.0", description="Tool one"), "p/tool.slpkg"),
                       (s.archive("armtool", "1.0.0", architecture="aarch64"), "p/armtool.slpkg"),
                       (s.archive("anytool", "1.0.0", architecture="any"), "p/anytool.slpkg")])
    two = repo("two", [(s.archive("tool", "2.0.0", description="Tool two"), "p/tool.slpkg"),
                       (s.archive("armtool", "2.0.0"), "p/armtool.slpkg"),
                       (s.archive("anytool", "2.0.0"), "p/anytool.slpkg"),
                       (s.archive("onlytwo", "1.0.0"), "p/onlytwo.slpkg")])
    state = s.state("selection")
    add(s, state, "one", *one)
    add(s, state, "two", *two)
    assert [r["name"] for r in s.value(state, "repo", "list")] == ["one", "two"]
    # The first repository that has the name wins entirely, even with an older version.
    assert s.value(state, "info", "tool")["repository"] == "one"
    s.value(state, "install", "tool")
    assert s.names(state) == {("tool", "1.0.0")}
    assert s.error(state, "install", "tool@2")["code"] == "not-found"
    # The name only for another architecture: the next repository wins.
    s.value(state, "install", "armtool")
    assert ("armtool", "2.0.0") in s.names(state)
    # `any` counts as this architecture.
    s.value(state, "install", "anytool")
    assert ("anytool", "1.0.0") in s.names(state)
    found = {(r["name"], r["repository"]) for r in s.value(state, "search", "tool")["results"]}
    assert ("tool", "one") in found and ("tool", "two") in found and ("armtool", "two") in found, found
    # An unavailable first repository (its last update failed: a timestamp signed
    # by an unknown key) blocks the names it listed...
    rotated = dict(ROLES, timestamp={"keys": [8], "threshold": 1})
    s.publish(one[0], "one", packages=[], version=2, signers=([9], [4], [5]))
    s.error(state, "update")
    error = s.error(state, "install", "tool@1")
    assert error["code"] == "unavailable" and "repository one is unavailable" in error["message"], error
    # ...names it did not list fall through.
    s.value(state, "install", "onlytwo")
    assert ("onlytwo", "1.0.0") in s.names(state)
    skipped = s.value(state, "search", "tool")["skipped"]
    assert [x["repository"] for x in skipped] == ["one"], skipped
    # Names unknown (no trusted targets after a key removal and a failed update)
    # block every name (D-091 decision 14, confirmed by the owner).
    s.publish(one[0], "one", roots=[s.root(2, rotated)], version=3, signers=([3], [4], [5]))
    s.error(state, "update", "one")
    row = s.value(state, "repo", "list")[0]
    assert row["versions"]["targets"] == 0 and row["packages"] == 0, row
    error = s.error(state, "install", "onlytwo@1", status=1)
    assert error["code"] == "unavailable", error
    # Removing the blocking repository lets the next one answer.
    s.value(state, "repo", "remove", "one")
    assert s.value(state, "info", "tool")["repository"] == "one"  # installed from it
    assert s.value(state, "info", "tool@2")["repository"] == "two"
    s.value(state, "install", "tool@2")
    assert {v for n, v in s.names(state) if n == "tool"} == {"1.0.0", "2.0.0"}
    assert s.value(state, "check")["ok"]
    # A name listed only as a build recipe is unsupported.
    rec = repo("recipes", [], recipes=["cooked"])
    rstate = s.state("recipes")
    add(s, rstate, "recipes", *rec)
    assert s.error(rstate, "install", "cooked")["code"] == "unsupported"
    # Recipe data is signed alongside binaries. No recipe file exists:
    # discovery and ordinary installation must never try to fetch it.
    recipe = s.recipe("paired")
    paired = repo("paired", [(s.archive("paired", "1.0.0"), "p/paired.slpkg"),
                             (s.archive("paired", "2.0.0"), "p/paired2.slpkg")],
                  recipes=[recipe, dict(recipe, name="sourceonly"), dict(recipe, name="future", recipe_format=2)])
    st = s.state("paired")
    add(s, st, "paired", *paired)
    assert s.value(st, "info", "paired@1")["recipe"] == recipe
    assert "recipe" not in s.value(st, "info", "paired@2")
    error = s.error(st, "install", "future")
    assert error["code"] == "unsupported" and "kind this version does not read" in error["message"], error
    # Building by name needs the paired binary too, so no command may suggest it.
    for command in (["install"], ["info"], ["fetch-recipe"], ["build", "--sign-key", s.c["key"]],
                    ["install", "--build", "--sign-key", s.c["key"]]):
        error = s.error(st, *command, "sourceonly")
        if os.geteuid() == 0 and "--sign-key" in command:  # D-112: root never builds
            assert error["code"] == "permission" and "refuses to run as root" in error["message"], error
            continue
        assert error["code"] == "unsupported" and "no matching binary" in error["message"], error
        assert "a recipe is used only with its binary" in error["message"], error
    s.value(st, "install", "paired@1")
    assert s.names(st) == {("paired", "1.0.0")}


def data_has_repositories(state):
    return bool(json.loads((state / "repositories/list.json").read_text())["repositories"])


def matrices(s, directory, digest):
    """Errors and self-SIGKILL at every checkpoint of repo add, repo remove,
    repo update and install from a repository; the repository list, the trusted
    state, the cache and the profile stay consistent (spam check) and a retry
    succeeds. Returns the matrix descriptions."""
    c = s.c
    lines = []
    mine = s.base / "matrix-repo"
    if mine.exists():
        shutil.rmtree(mine)
    shutil.copytree(directory, mine, symlinks=True)
    directory = mine
    base = s.state("matrix-base")
    add(s, base, "main", directory, digest)
    baseline = s.base / "matrix-baseline"
    if baseline.exists():
        shutil.rmtree(baseline)
    shutil.copytree(base, baseline, symlinks=True)
    # The baseline with the repository removed: its state is retained.
    removed = s.base / "matrix-removed"
    if removed.exists():
        shutil.rmtree(removed)
    shutil.copytree(baseline, removed, symlinks=True)
    s.value(removed, "repo", "remove", "main")
    # A newer release for the update matrix (the baseline trusts release 1).
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    s.publish(directory, "main", packages=[(lib, "packages/libgreet-1.0.0.slpkg")], version=5)
    work = s.base / "matrix-work"

    def reset(source):
        if work.exists():
            shutil.rmtree(work)
        if source is None:
            return
        shutil.copytree(source, work, symlinks=True)

    def listed():
        return [r["name"] for r in s.value(work, "repo", "list")]

    def retained(state):
        return [r["name"] for r in json.loads((state / "repositories/list.json").read_text())["retained"]]

    cases = [
        ("repo add", None, ["repo", "add", "main", directory, "--root-sha256", digest], 6,
         lambda: listed() in ([], ["main"]), lambda: listed() == ["main"] or add(s, work, "main", directory, digest)),
        ("repo remove", baseline, ["repo", "remove", "main"], 5,
         lambda: listed() in ([], ["main"]), lambda: listed() == [] or s.value(work, "repo", "remove", "main")),
        ("repo update", baseline, ["repo", "update"], 7,
         lambda: s.value(work, "repo", "list")[0]["versions"]["targets"] in (1, 5),
         lambda: s.value(work, "repo", "update")),
        ("repo add of a removed repository", removed, ["repo", "add", "main", directory, "--root-sha256", digest], 7,
         lambda: listed() in ([], ["main"]), lambda: listed() == ["main"] or add(s, work, "main", directory, digest)),
        # Owners' answer 166.b (2026-12-11): forget a remembered repository.
        ("repo remove --forget of a removed repository", removed, ["repo", "remove", "--forget", "main"], 6,
         lambda: retained(work) in ([], ["main"]),
         lambda: retained(work) == [] or s.value(work, "repo", "remove", "--forget", "main")),
        ("install from a repository", baseline, ["install", "hello@1"], 24,
         lambda: s.names(work) in (set(), {("hello", "1.0.0"), ("libgreet", "1.0.0")}),
         lambda: s.value(work, "install", "hello@1")),
    ]
    for label, source, args, expected, allowed, retry in cases:
        reset(source)
        calibration = s.spam(work, *args, executable=c["fault"])
        steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
        assert len(steps) == expected, (label, steps)
        if label == "install from a repository":
            assert sum(l.endswith(" cache-written") for l in steps) == 2, steps
            assert sum(l.endswith(" store-published") for l in steps) == 2, steps
            assert sum(l.endswith(" alias-tree-written") for l in steps) == 2, steps
        elif expected == 7 or "--forget" in args:
            # Owners' answer (2026-12-07): the superseded state is deleted after
            # the commit.
            assert steps[0].endswith(" locked") and steps[-1].endswith(" repo-state-removed"), steps
        else:
            assert steps[0].endswith(" locked") and steps[-1].endswith(" commit-synced"), steps
        for number in range(1, len(steps) + 1):
            for killed in [False, True]:
                reset(source)
                injected = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                s.spam(work, *args, executable=c["fault"], status=-9 if killed else 1, environment=injected)
                if work.exists():
                    checked = s.value(work, "check")
                    assert checked["ok"], (label, number, killed)
                    assert allowed(), (label, number, killed)
                    retry()
                    assert s.value(work, "check")["ok"]
                    leftovers = [p for d in ("repositories", "cache") if (work / d).exists()
                                 for p in (work / d).iterdir() if p.name.startswith(".tmp-")]
                    assert not leftovers, (label, number, killed, leftovers)
                    def states():
                        data = json.loads((work / "repositories/list.json").read_text())
                        named = {r["state"] + ".json" for r in data["repositories"] + data.get("retained", [])}
                        present = {p.name for p in (work / "repositories").iterdir() if p.name.startswith("s-")}
                        return named, present
                    if (work / "repositories/list.json").exists():
                        named, present = states()
                        assert named <= present, (label, number, killed, named, present)
                        # Files a kill or an error left unnamed go with the next
                        # successful update (owners' answer of 2026-12-07).
                        if data_has_repositories(work):
                            s.value(work, "repo", "update")
                            named, present = states()
                            assert present == named, (label, number, killed, named, present)
        lines.append(f"{label}: {len(steps)} checkpoints, error and SIGKILL at each")
    return lines


def concurrency(s, directory, digest):
    """Two spam processes on one scope: the scope lock decides, deterministically
    held at a checkpoint, in both orders of each pair."""
    c = s.c
    from runpy import run_path
    helpers = run_path(str(c["root"] / "scripts/tests/spam-profiles-test.py"))
    held, release = helpers["held"], helpers["release"]
    state = s.state("concurrent")
    add(s, state, "main", directory, digest)

    def busy(*args):
        assert s.error(state, *args)["code"] == "busy", args
    # install holds the lock (between fetching into the cache and staging).
    proc = held(c, ["install", "hello@1", "--json", "--root", state], "cache-written")
    try:
        busy("repo", "update")
        busy("repo", "remove", "main")
        busy("install", "libgreet")
    finally:
        status, _, err = release(proc)
    assert status == 0, err
    # repo update holds the lock; install, a second update and remove are busy.
    proc = held(c, ["repo", "update", "--json", "--root", state], "locked")
    try:
        busy("install", "hello@2")
        busy("update")
        busy("repo", "remove", "main")
    finally:
        status, _, err = release(proc)
    assert status == 0, err
    # repo remove holds the lock; install is busy.
    proc = held(c, ["repo", "remove", "main", "--json", "--root", state], "repo-list-written")
    try:
        busy("install", "hello@2")
    finally:
        status, _, err = release(proc)
    assert status == 0, err
    assert s.value(state, "repo", "list") == [] and ("hello", "1.0.0") in s.names(state)
    # repo list and search never take the lock: they answer while a change is
    # held. info first reads the installed packages, which (like every query of
    # installed packages by the scope's owner, D-093) takes the lock.
    add(s, state, "main", directory, digest)
    proc = held(c, ["repo", "update", "--json", "--root", state], "repo-list-written")
    try:
        assert [r["name"] for r in s.value(state, "repo", "list")] == ["main"]
        assert s.value(state, "search", "hello")["results"]
        busy("info", "hello@2")
    finally:
        status, _, err = release(proc)
    assert status == 0, err


def test(c):
    s = Suite(c)
    directory, digest = basics(s)
    user_scope(s, directory, digest)
    criterion9(s)
    selection(s)
    concurrency(s, directory, digest)
    c["matrix"].extend(matrices(s, directory, digest))
    from runpy import run_path
    run_path(str(c["root"] / "scripts/tests/spam-repo-rules-test.py"))["test"](s)
    # Stage 8 #12 part 2 (D-134): outdated, upgrade and recommendations.
    run_path(str(c["root"] / "scripts/tests/spam-upgrade-test.py"))["test"](s)
    # Stage 8 #12 part 3 (D-135): lock, unlock, export and import.
    run_path(str(c["root"] / "scripts/tests/spam-lock-test.py"))["test"](s)
    # Stage 8 #12 part 7 (D-138): spam cache clean.
    for line in run_path(str(c["root"] / "scripts/tests/spam-cache-clean-test.py"))["test"](s, standard, add):
        print(line)
