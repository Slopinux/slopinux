"""Stage 8 #12 part 3 (D-135), invoked by spam-repo-test.py inside the
BUILD-confined spam-core runner, through the real `spam`: `spam lock`,
`spam unlock`, `spam export FILE` and `spam import FILE`. Covers the owners'
answers 8 and 9 and every agent's choice of D-135: the lock holds on every path
that picks a version (install NAME, NAME@SPEC, a local archive, `--with`, a
dependency pulled in, upgrade of one name and of all, import), `unlock`
restores the earlier behaviour exactly, hostile lockfiles and export files,
import's trust path, and errors and self-SIGKILL at every checkpoint of `lock`,
`unlock` and `import`.
"""
import hashlib
import json
import os
import resource
import shutil
import signal
import subprocess


def archive(s, name, version="1.0.0", dependency="", path=None):
    s.counter += 1
    path = path or f"bin/{name}"
    result = subprocess.run([s.c["fixture"], "build", name, version, path, "", dependency,
                             "x86_64", "755", "", "", "", "Lock test"],
                            input=s.payload, capture_output=True, timeout=30)
    assert result.returncode == 0, result.stderr
    dest = s.base / f"lk-{name}-{version}-{s.counter}.slpkg"
    dest.write_bytes(result.stdout)
    return dest


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def entries(*archives):
    return [(a, f"p/{a.name}") for a in archives]


def repository(s, label, packages):
    d = s.base / f"lk-{label}"
    if d.exists():
        shutil.rmtree(d)
    roots = s.publish(d, label, roots=[s.root()], packages=entries(*packages))
    return d, roots["1"]


def release(s, directory, label, packages, version):
    s.publish(directory, label, packages=entries(*packages), version=version)


def add(s, state, label, directory, root):
    s.value(state, "repo", "add", label, directory, "--root-sha256", root)


def human(s, state, *args, status=0):
    r = s.c["invoke"]([*args, "--root", state], add_root=False, status=status)
    return r.stdout.decode(), r.stderr.decode()


def lock_bytes(records):
    """The canonical lockfile of (name, version, archive file) triples."""
    def order(r):
        return (r[0], [int(x) for x in r[1].split(".")])
    packages = [{"archive": digest(a), "name": n, "version": v} for n, v, a in sorted(records, key=order)]
    return (json.dumps({"format": 1, "packages": packages}, separators=(",", ":"), sort_keys=True) + "\n").encode()


def lockfile(state, profile="default"):
    return state / "profiles" / profile / "lock.json"


def file_mode(state):
    """The scope's file mode, as spam gave the active database."""
    return (state / "profiles/default/current/database.json").stat().st_mode & 0o7777


def code(s, state, *args):
    return s.error(state, *args)["code"]


def tmp_leftovers(state):
    return [p.name for p in (state / "profiles/default").iterdir() if p.name.startswith(".tmp-")]


class Fixture:
    """hello 1.0.0 (libgreet >= 1.0.0) and libgreet 1.0.0 in release 1; 1.1.0 of
    both in release 2, published on request."""

    def __init__(self, s, label):
        self.lib1 = archive(s, "libgreet", "1.0.0", path="lib/greet")
        self.hello1 = archive(s, "hello", "1.0.0", dependency="libgreet@>=1.0.0")
        self.lib2 = archive(s, "libgreet", "1.1.0", path="lib/greet")
        self.hello2 = archive(s, "hello", "1.1.0", dependency="libgreet@>=1.1.0")
        self.hello3 = archive(s, "hello", "1.2.0", dependency="libgreet@>=1.1.0")
        self.tool = archive(s, "tool", "1.0.0")
        self.label = label
        self.directory, self.root = repository(s, label, [self.lib1, self.hello1, self.tool])

    def newer(self, s):
        release(s, self.directory, self.label,
                [self.lib1, self.hello1, self.tool, self.lib2, self.hello2, self.hello3], 2)

    def state(self, s, name):
        state = s.state(name)
        add(s, state, self.label, self.directory, self.root)
        return state


def usage(s):
    state = s.state("lk-usage")
    for args in [["lock", "x"], ["unlock", "x"], ["export"], ["import"], ["export", "a", "b"],
                 ["import", "a", "b"], ["export", "f", "--dry-run"], ["lock", "--with", "x.slpkg"],
                 ["unlock", "--key", "k"], ["import", "f", "--with-optional"], ["import", "f", "--forget"],
                 ["export", "f", "--mirror", "http://m/r"], ["lock", "--explicit"]]:
        assert s.error(state, *args, status=2)["code"] == "usage", args
    # Nothing installed: nothing to lock or unlock; nothing is created.
    assert code(s, state, "lock") == "not-found"
    assert code(s, state, "lock", "--dry-run") == "not-found"
    assert code(s, state, "unlock") == "not-found"
    assert not state.exists()
    # An empty profile exports the header alone; importing it changes nothing.
    directory = s.base / "lk-empty-export"
    directory.mkdir(mode=0o700)
    out = directory / "empty.txt"
    header = b"# spam export 1\n"

    # Allow half a header, then terminate the real CLI on the next write.
    def interrupt_export():
        signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        limit = len(header) // 2
        resource.setrlimit(resource.RLIMIT_FSIZE, (limit, limit))

    s.c["invoke"](["export", out, "--root", state], status=-signal.SIGXFSZ,
                  add_root=False, setup=interrupt_export)
    assert not list(directory.iterdir()), list(directory.iterdir())
    value = s.value(state, "export", out)
    assert value["packages"] == [] and out.read_bytes() == header, value
    assert out.stat().st_mode & 0o7777 == 0o600
    original = out.stat()
    assert code(s, state, "export", out) == "exists"
    assert out.stat().st_ino == original.st_ino and out.read_bytes() == header
    value = s.value(state, "import", out)
    assert not value["changed"] and value["imported"] == [] and not state.exists(), value
    assert code(s, state, "import", s.base / "lk-missing.txt") == "not-found"


def lock_paths(s):
    """Answer 8 on every path that picks a version, and unlock."""
    f = Fixture(s, "lkmain")
    state = f.state(s, "lk-paths")
    s.value(state, "install", "hello")
    s.value(state, "install", "tool")
    before = s.snapshot(state)
    dry = s.value(state, "lock", "--dry-run")
    assert dry["dry_run"] and not dry["changed"] and not lockfile(state).exists(), dry
    assert s.snapshot(state) == before
    done = s.value(state, "lock")
    expected = lock_bytes([("hello", "1.0.0", f.hello1), ("libgreet", "1.0.0", f.lib1), ("tool", "1.0.0", f.tool)])
    assert lockfile(state).read_bytes() == expected, lockfile(state).read_bytes()
    assert lockfile(state).stat().st_mode & 0o7777 == file_mode(state)
    assert done["lockfile"] == str(lockfile(state)) and len(done["packages"]) == 3, done
    assert done["plan"][0]["action"] == "lock", done
    # Locking again is refused and changes nothing.
    assert code(s, state, "lock") == "exists"
    assert lockfile(state).read_bytes() == expected
    assert s.value(state, "check")["ok"]

    # A twin that is never locked, then a newer release.
    twin = f.state(s, "lk-twin")
    for args in (["install", "hello"], ["install", "tool"]):
        s.value(twin, *args)
    assert s.names(twin) == s.names(state)
    f.newer(s)
    s.value(state, "update")
    s.value(twin, "update")
    rows = {r["name"]: r for r in s.value(state, "outdated")["packages"]}
    assert rows["hello"]["status"] == "locked" and rows["libgreet"]["status"] == "locked", rows
    assert "not in the lockfile" in rows["hello"]["message"] and "locked: 1.0.0" in rows["hello"]["message"]
    assert rows["tool"]["status"] == "current"
    # Upgrade of all: nothing taken, the locked names held.
    up = s.value(state, "upgrade")
    assert not up["changed"] and up["upgrades"] == [], up
    assert {h["name"]: h["status"] for h in up["held"]} == {"hello": "locked", "libgreet": "locked"}, up
    # Upgrade of one name.
    error = s.error(state, "upgrade", "hello")
    assert error["code"] == "locked" and "hello@1.2.0 is not in the lockfile" in error["message"], error
    # install NAME: the newest locked version (installed already): no change.
    assert not s.value(state, "install", "hello")["changed"]
    # install NAME@SPEC outside the lock.
    for spec in ("hello@1.1.0", "hello@1.1", "libgreet@1.1.0"):
        error = s.error(state, "install", spec)
        assert error["code"] == "locked" and str(lockfile(state)) in error["message"], (spec, error)
    # A name the lock does not have.
    s.value(state, "remove", "tool")
    # install from a local archive and with --with.
    error = s.error(state, "install", f.hello2, "--key", s.c["key"])
    assert error["code"] == "locked", error
    error = s.error(state, "install", "hello", "--with", f.hello2, "--with", f.lib2, "--key", s.c["key"])
    assert error["code"] == "locked", error
    # A locked archive given locally is accepted (tool was removed above).
    assert s.value(state, "install", f.tool, "--key", s.c["key"])["changed"]
    # Another archive of a locked version is refused (the digest is locked too).
    other = archive(s, "tool", "1.0.0", path="bin/tool2")
    s.value(state, "remove", "tool")
    error = s.error(state, "install", other, "--key", s.c["key"])
    assert error["code"] == "locked" and "another archive" in error["message"], error
    # Dry runs are refused the same way.
    assert code(s, state, "install", "hello@1.1.0", "--dry-run") == "locked"
    assert code(s, state, "upgrade", "hello", "--dry-run") == "locked"
    # A dependency pulled in takes the locked version, not the newest.
    s.value(state, "remove", "hello")
    s.value(state, "autoremove")
    assert s.names(state) == set(), s.names(state)
    done = s.value(state, "install", "hello")
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}, s.names(state)
    # remove, autoremove, pin and use are not affected by the lock.
    s.value(state, "pin", "hello")
    s.value(state, "unpin", "hello")
    s.value(state, "install", "tool")
    assert s.names(state) == s.names(twin)
    # A dependency only an unlocked version satisfies: refused with the lock's code.
    hand_state = f.state(s, "lk-hand")
    s.value(hand_state, "install", "tool")
    s.value(hand_state, "lock")
    path = lockfile(hand_state)
    path.write_bytes(lock_bytes([("hello", "1.2.0", f.hello3), ("libgreet", "1.0.0", f.lib1),
                                 ("tool", "1.0.0", f.tool)]))
    os.chmod(path, file_mode(hand_state))
    error = s.error(hand_state, "install", "hello")
    assert error["code"] == "locked" and "outside the lock were not considered" in error["message"], error
    assert s.names(hand_state) == {("tool", "1.0.0")}

    # unlock restores the earlier behaviour exactly: the twin was never locked.
    assert lockfile(state).read_bytes() == expected
    dry = s.value(state, "unlock", "--dry-run")
    assert dry["dry_run"] and lockfile(state).exists(), dry
    done = s.value(state, "unlock")
    assert done["changed"] and not lockfile(state).exists(), done
    assert code(s, state, "unlock") == "not-found"

    def comparable(value):
        drop = {"generation", "path", "lockfile"}
        if isinstance(value, dict):
            return {k: comparable(v) for k, v in value.items() if k not in drop}
        if isinstance(value, list):
            return [comparable(v) for v in value]
        return value

    def ages(value):
        return {k: v for k, v in value.items() if k != "repositories"}

    for args in (["outdated"], ["upgrade", "--dry-run"], ["install", "hello@1.1.0", "--dry-run"],
                 ["upgrade", "hello", "--dry-run"]):
        a, b = s.value(state, *args), s.value(twin, *args)
        assert comparable(ages(a)) == comparable(ages(b)), (args, a, b)
    a, b = s.value(state, "upgrade"), s.value(twin, "upgrade")
    assert comparable(ages(a)) == comparable(ages(b)), (a, b)
    assert s.names(state) == s.names(twin) == {("hello", "1.2.0"), ("libgreet", "1.1.0"), ("tool", "1.0.0")}
    assert s.value(state, "check")["ok"]
    out, _ = human(s, state, "lock")
    assert out.startswith("plan: ") and "lock profile default: 3 package version(s) in" in out, out
    out, _ = human(s, state, "unlock", "--dry-run")
    assert "would unlock profile default" in out, out
    s.value(state, "unlock")
    return f


def hostile(s, f):
    """A lockfile that cannot be used refuses everything that adds a record and
    never blocks removals; unlock removes only a plain file of the scope's owner."""
    state = f.state(s, "lk-hostile")
    s.value(state, "install", "tool")
    s.value(state, "lock")
    path = lockfile(state)
    good = path.read_bytes()
    mode = file_mode(state)

    def refused(why):
        error = s.error(state, "install", "hello")
        assert error["code"] == "invalid" and "cannot be used" in error["message"], (why, error)
        assert s.error(state, "upgrade")["code"] == "invalid", why
        assert s.error(state, "check")["code"] == "invalid", why

    def put(data, file_mode=None):
        if path.is_symlink() or path.is_file():
            path.unlink()
        elif path.is_dir():
            shutil.rmtree(path)
        path.write_bytes(data)
        os.chmod(path, mode if file_mode is None else file_mode)

    for data, why in [(good.replace(b":", b": "), "not canonical"),
                      (good.replace(b'"format":1', b'"format":2'), "another format"),
                      (good[:-1], "no final line feed"),
                      (good.replace(b'"tool"', b'"../tool"'), "not a package name"),
                      (b'{"format":1,"packages":[' + good[24:-3] + b"," + good[24:-3] + b"]}\n", "duplicate"),
                      (b" " * (200 * 1024), "huge"),
                      (b"", "empty")]:
        put(data)
        refused(why)
    put(good, 0o666 if mode == 0o600 else 0o600)
    refused("another mode")
    # A removal adds nothing: a damaged lockfile does not block it.
    s.value(state, "remove", "tool")
    # unlock removes a damaged plain file of the scope's owner.
    s.value(state, "unlock")
    assert not path.exists()
    s.value(state, "install", "tool")
    s.value(state, "lock")
    # A symbolic link (to a valid lockfile), a hard link, a directory: refused and left alone.
    elsewhere = s.base / "lk-elsewhere.json"
    elsewhere.write_bytes(good)
    os.chmod(elsewhere, mode)
    path.unlink()
    os.symlink(elsewhere, path)
    refused("symbolic link")
    error = s.error(state, "unlock")
    assert error["code"] == "invalid" and "left alone" in error["message"], error
    assert path.is_symlink() and code(s, state, "lock") == "exists"
    path.unlink()
    os.link(elsewhere, path)
    refused("hard link")
    assert code(s, state, "unlock") == "invalid" and path.exists()
    path.unlink()
    path.mkdir()
    refused("directory")
    assert code(s, state, "unlock") == "invalid" and path.is_dir()
    path.rmdir()
    if s.c.get("ROOT"):
        put(good)
        os.chown(path, 1, 1)
        refused("another owner")
        assert code(s, state, "unlock") == "invalid"
        path.unlink()
    # An interrupted lockfile write is removed by check.
    put(good)
    stale = state / "profiles/default" / (".tmp-" + "ab" * 16)
    stale.write_bytes(b"partial")
    os.chmod(stale, mode)
    checked = s.value(state, "check")
    assert any(r.endswith(stale.name) for r in checked["removed"]) and not stale.exists(), checked
    assert s.value(state, "check")["removed"] == []



def held(s, state, args, label):
    """Start the fault CLI on `state` and hold it at the first checkpoint
    `label` (SPAM_TEST_HOLD); resume() lets it go on."""
    c = s.c
    command = [str(c["fault"]), *map(str, args), "--json", "--root", str(state)]
    proc = subprocess.Popen(command, cwd=c["scratch"], env=dict(c["env"], SPAM_TEST_HOLD=label),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    seen = []
    while True:
        line = proc.stderr.readline()
        assert line, (command, seen, proc.wait(timeout=30))
        seen.append(line)
        if line.strip() == f"fault-hold: {label}".encode():
            return proc


def resume(proc):
    out, err = proc.communicate(b"x", timeout=60)
    return proc.returncode, out, err


def commit_guards(s, f):
    """Review of D-135, T1 (mutants M2 and M10): the lock rule in
    Store::publish, the last place every change passes. A lockfile that appears
    after the commit step's own check (the process is held at a checkpoint after
    it, while it holds the scope lock) must still refuse the change there, with
    nothing installed."""
    state = f.state(s, "lk-guard")
    s.value(state, "install", "tool")
    mode = file_mode(state)
    only_tool = lock_bytes([("tool", "1.0.0", f.tool)])
    key = s.c["key"]
    for args, label in ((["install", "hello"], "cache-written"),
                        (["install", f.hello1, "--with", f.lib1, "--key", key], "locked")):
        before = s.names(state)
        proc = held(s, state, args, label)
        path = lockfile(state)
        path.write_bytes(only_tool)
        os.chmod(path, mode)
        rc, out, err = resume(proc)
        assert rc == 1, (args, rc, out, err)
        lines = [l for l in err.splitlines() if l.startswith(b"{")]
        error = json.loads(lines[-1])["error"]
        assert error["code"] == "locked" and "hello" in error["message"], (args, error)
        assert s.names(state) == before == {("tool", "1.0.0")}, (args, s.names(state))
        checked = s.value(state, "check")
        assert checked["ok"] and not tmp_leftovers(state), (args, checked)
        s.value(state, "unlock")
    # Without the lockfile the same install goes through.
    s.value(state, "install", "hello")
    assert any(n == "hello" for n, _ in s.names(state))


def hostile_leftovers(s, f):
    """Review of D-135, T2 (mutant M12): `spam check` removes only an
    interrupted lockfile write, a single-link regular file of the scope's owner
    named `.tmp-` and 32 hex digits. A link, a hard link, a directory, a FIFO or
    another owner's file under that name is reported and left alone."""
    state = f.state(s, "lk-leftovers")
    s.value(state, "install", "tool")
    s.value(state, "lock")
    home = state / "profiles/default"
    mode = file_mode(state)
    stale = home / (".tmp-" + "cd" * 16)
    target = s.base / "lk-leftover-target"
    target.write_bytes(b"not spam's")
    os.chmod(target, mode)

    def made(kind):
        if kind == "symbolic link":
            os.symlink(target, stale)
        elif kind == "hard link":
            os.link(target, stale)
        elif kind == "directory":
            stale.mkdir()
        elif kind == "fifo":
            os.mkfifo(stale, mode)
        elif kind == "another owner":
            stale.write_bytes(b"partial")
            os.chmod(stale, mode)
            os.chown(stale, 1, 1)

    kinds = ["symbolic link", "hard link", "directory", "fifo"]
    if s.c.get("ROOT"):
        kinds.append("another owner")
    for kind in kinds:
        made(kind)
        error = s.error(state, "check")
        assert "left alone" in error["message"] and stale.name in error["message"], (kind, error)
        assert os.path.lexists(stale), kind
        if kind == "hard link":
            assert target.read_bytes() == b"not spam's" and target.stat().st_nlink == 2
        if stale.is_dir() and not stale.is_symlink():
            stale.rmdir()
        else:
            stale.unlink()
        assert s.value(state, "check")["ok"], kind
    assert target.read_bytes() == b"not spam's"



def bare_profile(s, f):
    """Review of D-135, P3-3: a lockfile in a profile that has no generation
    yet (`spam profile create`; placed by hand, since `spam lock` refuses a
    profile without packages) is seen by planning as by the commit step: a dry
    run is refused `locked`, `check` validates it and removes interrupted
    writes, and `unlock` removes it under its usual rules."""
    state = f.state(s, "lk-bare")
    s.value(state, "install", "tool")
    mode = file_mode(state)
    key = s.c["key"]
    s.value(state, "profile", "create", "work")
    home = state / "profiles/work"
    assert not os.path.lexists(home / "current")
    path = lockfile(state, "work")
    only_tool = lock_bytes([("tool", "1.0.0", f.tool)])
    path.write_bytes(only_tool)
    os.chmod(path, mode)
    listed = s.base / "lk-bare.txt"
    listed.write_bytes(b"# spam export 1\nhello@1.0.0\n")
    os.chmod(listed, 0o600)
    work = ["--profile", "work"]
    for args in (["install", "hello", "--dry-run"], ["install", "hello"],
                 ["install", f.hello1, "--with", f.lib1, "--key", key, "--dry-run"],
                 ["import", listed, "--dry-run"], ["import", listed]):
        error = s.error(state, *args, *work)
        assert error["code"] == "locked" and str(path) in error["message"], (args, error)
    # What the lock allows is planned as usual.
    assert s.value(state, "install", "tool", "--dry-run", *work)["would_change"]
    assert s.names(state, "work") == set() and not os.path.lexists(home / "current")
    # check validates it and removes an interrupted lockfile write.
    assert s.value(state, "check", *work)["ok"]
    stale = home / (".tmp-" + "ef" * 16)
    stale.write_bytes(b"partial")
    os.chmod(stale, mode)
    checked = s.value(state, "check", *work)
    assert any(r.endswith(stale.name) for r in checked["removed"]) and not stale.exists(), checked
    path.write_bytes(b"damaged")
    assert s.error(state, "check", *work)["code"] == "invalid"
    assert code(s, state, "install", "hello", "--dry-run", *work) == "invalid"
    # unlock: a damaged plain file of the owner is removed; a link is left alone.
    dry = s.value(state, "unlock", "--dry-run", *work)
    assert dry["dry_run"] and path.exists(), dry
    done = s.value(state, "unlock", *work)
    assert done["changed"] and not os.path.lexists(path), done
    assert code(s, state, "unlock", *work) == "not-found"
    elsewhere = s.base / "lk-bare-elsewhere.json"
    elsewhere.write_bytes(only_tool)
    os.chmod(elsewhere, mode)
    os.symlink(elsewhere, path)
    assert code(s, state, "unlock", *work) == "invalid" and path.is_symlink()
    assert code(s, state, "install", "hello", "--dry-run", *work) == "invalid"
    path.unlink()
    # Without a lockfile the install goes through.
    s.value(state, "install", "hello", *work)
    assert any(n == "hello" for n, _ in s.names(state, "work"))
    assert s.value(state, "check", *work)["ok"]



def empty_import(s, f):
    """Review of D-135, P3-4: a header-only export file follows choice (h)
    like every other import: refused `exists` for a profile with packages
    (also with no repository configured), a no-op for one without."""
    listed = s.base / "lk-header-only.txt"
    listed.write_bytes(b"# spam export 1\n")
    os.chmod(listed, 0o600)
    state = f.state(s, "lk-empty-import")
    s.value(state, "install", "tool")
    before = s.snapshot(state)
    for args in (["import", listed], ["import", listed, "--dry-run"]):
        error = s.error(state, *args)
        assert error["code"] == "exists" and "nothing was changed" in error["message"], (args, error)
    s.value(state, "repo", "remove", f.label)
    assert code(s, state, "import", listed) == "exists"
    assert s.names(state) == {("tool", "1.0.0")}
    fresh = s.state("lk-empty-import-fresh")
    value = s.value(fresh, "import", listed)
    assert not value["changed"] and value["imported"] == [] and not fresh.exists(), value



def lock_errors(s, f):
    """Review of D-135, P3-2: `locked` only when the lock is what forbids the
    request. A dependency no repository offers fails with the resolver's own
    error (as without the lock, never pointing at spam unlock), also when the
    lock left out another entry; a dependency only an unlocked version
    satisfies is `locked`. For install, import and upgrade."""
    lib1 = archive(s, "lelib", "1.0.0", path="lib/lelib")
    lib2 = archive(s, "lelib", "2.0.0", path="lib/lelib")
    app = archive(s, "leapp", "1.0.0", dependency="lelib@>=1.0.0;leghost@>=1.0.0")
    app2 = archive(s, "leneed", "1.0.0", dependency="lelib@>=2.0.0")
    up1 = archive(s, "leup", "1.0.0", path="bin/leup")
    up2 = archive(s, "leup", "2.0.0", dependency="lelib@>=1.0.0;leghost@>=1.0.0", path="bin/leup")
    directory, root = repository(s, "lkerr", [lib1, lib2, app, app2, up1, up2])
    locked_set = [("leapp", "1.0.0", app), ("lelib", "1.0.0", lib1), ("leneed", "1.0.0", app2),
                  ("leup", "1.0.0", up1), ("leup", "2.0.0", up2)]
    listed = {}
    for name in ("leapp", "leneed"):
        listed[name] = s.base / f"lk-err-{name}.txt"
        listed[name].write_bytes(f"# spam export 1\n{name}@1.0.0\n".encode())
        os.chmod(listed[name], 0o600)

    def made(label, lock):
        state = s.state(label)
        add(s, state, "lkerr", directory, root)
        s.value(state, "install", "leup@1.0.0")
        s.value(state, "profile", "create", "work")
        if lock:
            mode = file_mode(state)
            for profile in ("default", "work"):
                lockfile(state, profile).write_bytes(lock_bytes(locked_set))
                os.chmod(lockfile(state, profile), mode)
        return state

    locked, plain = made("lk-err-locked", True), made("lk-err-plain", False)
    work = ["--profile", "work"]
    for args in (["install", "leapp"], ["install", "leapp", "--dry-run"], ["import", listed["leapp"], *work],
                 ["upgrade", "leup"], ["upgrade"]):
        mine, theirs = s.error(locked, *args), s.error(plain, *args)
        assert mine["code"] == theirs["code"] == "dependency", (args, mine, theirs)
        assert "leghost" in mine["message"] and "unlock" not in mine["message"], (args, mine)
        assert mine["message"] == theirs["message"], (args, mine, theirs)
    for args in (["install", "leneed"], ["import", listed["leneed"], *work]):
        error = s.error(locked, *args)
        assert error["code"] == "locked" and "spam unlock" in error["message"], (args, error)
        assert s.value(plain, *args)["changed"], args
    assert s.names(locked) == {("leup", "1.0.0")} and s.names(locked, "work") == set()



def largest_export(s, f):
    """Review of D-135, P3-1: import reads the largest file export can write
    (256 lines, each NAME@VERSION of 255 bytes: 65,552 bytes); one byte more is
    refused by its size. The names are offered by no repository, so the import
    then stops at `not-found` with nothing changed."""
    lines = [f"p{i:03}{'x' * 124}@1.0.0+{'b' * 120}" for i in range(256)]
    data = ("# spam export 1\n" + "".join(line + "\n" for line in lines)).encode()
    assert len(data) == 65552
    path = s.base / "lk-largest.txt"
    for content, expected in ((data, "not-found"), (data + b"\n", "invalid")):
        if path.exists():
            path.unlink()
        path.write_bytes(content)
        os.chmod(path, 0o600)
        state = f.state(s, "lk-largest")
        error = s.error(state, "import", path)
        assert error["code"] == expected, (len(content), error)
        assert s.names(state) == set()



def import_limits(s, f):
    """The bounds of import (from the review of D-134, P2-2, applied to
    import). The 512-candidate bound counts what install NAME counts for each
    listed name (that name's entries), and the chosen version's entries towards
    the plan's total: two names with 257 listed versions each are imported
    together, as each alone would be. An import whose packages and dependencies
    together are more than 256 package versions (the limit of a profile) is
    refused with the limit and the numbers, nothing changed."""
    names = ["ia", "ib"]
    many = [archive(s, n, f"1.{k}.0", path=f"bin/{n}") for n in names for k in range(257)]
    directory, root = repository(s, "lkimany", many)
    listed = s.base / "lk-import-many.txt"
    listed.write_bytes(b"# spam export 1\nia@1.256.0\nib@1.256.0\n")
    os.chmod(listed, 0o600)
    state = s.state("lk-import-many")
    add(s, state, "lkimany", directory, root)
    done = s.value(state, "import", listed)
    assert done["changed"] and s.names(state) == {("ia", "1.256.0"), ("ib", "1.256.0")}, done

    count = 129
    deps = [archive(s, f"id{k:03d}", "1.0.0", path=f"lib/id{k:03d}") for k in range(count)]
    tops = [archive(s, f"it{k:03d}", "1.0.0", path=f"bin/it{k:03d}", dependency=f"id{k:03d}@>=1.0.0")
            for k in range(count)]
    directory, root = repository(s, "lkilimit", deps + tops)
    listed = s.base / "lk-import-limit.txt"
    listed.write_bytes(("# spam export 1\n" + "".join(f"it{k:03d}@1.0.0\n" for k in range(count))).encode())
    os.chmod(listed, 0o600)
    state = s.state("lk-import-limit")
    add(s, state, "lkilimit", directory, root)
    before = s.snapshot(state)
    for args in (["import", listed, "--dry-run"], ["import", listed]):
        error = s.error(state, *args)
        message = error["message"]
        assert error["code"] == "invalid", (args, error)
        assert "256" in message and "129 listed" in message and "nothing was changed" in message, message
    assert s.snapshot(state) == before and s.names(state) == set()


def export_import(s):
    """Answer 9: export lists the explicitly installed records; import installs
    them from the repositories, all or nothing, through install's trust path."""
    f = Fixture(s, "lkexport")
    state = f.state(s, "lk-export")
    s.value(state, "install", "hello")
    s.value(state, "install", "tool")
    exports = s.base / "lk-exports"
    if exports.exists():
        shutil.rmtree(exports)
    exports.mkdir(mode=0o700)
    listed = exports / "list.txt"
    before = s.snapshot(state)
    value = s.value(state, "export", listed)
    assert value["packages"] == ["hello@1.0.0", "tool@1.0.0"], value
    assert listed.read_bytes() == b"# spam export 1\nhello@1.0.0\ntool@1.0.0\n"
    assert listed.stat().st_mode & 0o7777 == 0o600
    assert s.snapshot(state) == before
    # Never replaced, never through a link, only under protected directories.
    assert code(s, state, "export", listed) == "exists"
    os.symlink(exports / "nowhere", exports / "link.txt")
    assert s.error(state, "export", exports / "link.txt")["code"] in ("exists", "invalid")
    assert not (exports / "nowhere").exists()
    shared = s.base / "lk-shared"
    if shared.exists():
        shutil.rmtree(shared)
    shared.mkdir()
    os.chmod(shared, 0o777)
    error = s.error(state, "export", shared / "x.txt")
    assert error["code"] == "invalid" and "writable by group or others" in error["message"], error
    assert code(s, state, "export", exports / "missing" / "x.txt") == "invalid"
    assert code(s, state, "export", str(exports) + "/../x.txt") == "invalid"
    assert code(s, state, "export", str(exports) + "/") == "invalid"

    # Import into an empty profile.
    fresh = f.state(s, "lk-import")
    dry = s.value(fresh, "import", listed, "--dry-run")
    assert dry["would_change"] and not dry["changed"], dry
    assert {(p["action"], p["name"]) for p in dry["plan"]} >= {("install", "hello"), ("install", "tool"),
                                                              ("install", "libgreet")}, dry
    assert not (fresh / "profiles").exists() or s.names(fresh) == set()
    done = s.value(fresh, "import", listed)
    assert done["changed"] and done["imported"] == ["hello@1.0.0", "tool@1.0.0"], done
    assert s.names(fresh) == s.names(state), s.names(fresh)
    assert s.value(fresh, "info", "libgreet")["reason"] == "dependency"
    assert s.value(fresh, "info", "hello")["reason"] == "explicit"
    assert s.value(fresh, "info", "hello")["repository"] == f.label
    again = exports / "again.txt"
    s.value(fresh, "export", again)
    assert again.read_bytes() == listed.read_bytes()
    assert s.value(fresh, "check")["ok"]
    out, _ = human(s, fresh, "export", exports / "human.txt")
    assert "exported 2 explicitly installed package version(s)" in out, out
    # A profile with packages is refused.
    error = s.error(fresh, "import", listed)
    assert error["code"] == "exists" and "nothing was changed" in error["message"], error

    # All or nothing: one name missing everywhere, or an exact version not offered.
    for text, missing in [(b"# spam export 1\nhello@1.0.0\nnowhere@1.0.0\n", "nowhere@1.0.0"),
                          (b"# spam export 1\nhello@9.9.9\ntool@1.0.0\n", "hello@9.9.9"),
                          (b"# spam export 1\nhello@1.0\n", "hello@1.0")]:
        target = s.state("lk-partial")
        add(s, target, f.label, f.directory, f.root)
        listing = exports / "partial.txt"
        listing.write_bytes(text)
        os.chmod(listing, 0o600)
        before = s.snapshot(target)
        error = s.error(target, "import", listing)
        assert error["code"] == "not-found" and missing in error["message"], (text, error)
        assert s.snapshot(target) == before
        listing.unlink()
    # No repository configured.
    bare = s.state("lk-bare")
    assert code(s, bare, "import", listed) == "not-found" and not bare.exists()

    # The trust path of install NAME: the first repository that lists a name
    # decides it, also when a later one has the exact version.
    first = archive(s, "hello", "0.9.0", dependency="")
    d1, r1 = repository(s, "lkfirst", [first])
    ordered = s.state("lk-order")
    add(s, ordered, "lkfirst", d1, r1)
    add(s, ordered, f.label, f.directory, f.root)
    error = s.error(ordered, "import", listed)
    assert error["code"] == "not-found" and "hello@1.0.0" in error["message"], error
    assert s.names(ordered) == set()

    # A hostile export file.
    def hostile_file(data, chmod=0o600, why=""):
        p = exports / "hostile.txt"
        if p.exists() or p.is_symlink():
            p.unlink()
        p.write_bytes(data)
        os.chmod(p, chmod)
        error = s.error(fresh_two, "import", p)
        assert error["code"] == "invalid", (why, error)
        return error

    fresh_two = f.state(s, "lk-hostile-import")
    hostile_file(listed.read_bytes(), 0o620, "group-writable")
    hostile_file(listed.read_bytes(), 0o602, "other-writable")
    hostile_file(b"# spam export 1\nhello@1.0.0\nhello@1.0.0\n", why="duplicate")
    hostile_file(b"# spam export 1\ntool@1.0.0\nhello@1.0.0\n", why="unsorted")
    hostile_file(b"# spam export 1\n../etc@1.0.0\n", why="not a package name")
    hostile_file(b"# spam export 1\nhello@1.0.0", why="no final line feed")
    hostile_file(b"hello@1.0.0\n", why="no header")
    hostile_file(b"# spam export 1\n" + b"a@1.0.0\n" * 9000, why="huge")
    link = exports / "link-import.txt"
    os.symlink(listed, link)
    error = s.error(fresh_two, "import", link)
    assert error["code"] == "invalid" and "symbolic link" in error["message"], error
    hard = exports / "hard.txt"
    os.link(listed, hard)
    assert code(s, fresh_two, "import", hard) == "invalid"
    hard.unlink()
    fifo = exports / "fifo"
    os.mkfifo(fifo, 0o600)
    assert code(s, fresh_two, "import", fifo) == "invalid"
    os.chmod(shared, 0o755)
    (shared / "list.txt").write_bytes(listed.read_bytes())
    os.chmod(shared, 0o777)
    error = s.error(fresh_two, "import", shared / "list.txt")
    assert error["code"] == "invalid" and "writable by group or others" in error["message"], error
    assert s.names(fresh_two) == set()

    # Import into a locked profile without packages: only locked entries.
    locked = f.state(s, "lk-import-locked")
    s.value(locked, "install", "hello")
    s.value(locked, "lock")
    s.value(locked, "remove", "hello")
    s.value(locked, "autoremove")
    error = s.error(locked, "import", listed)
    assert error["code"] == "locked" and "tool is not in the lockfile" in error["message"], error
    assert s.names(locked) == set()
    only = exports / "only-hello.txt"
    only.write_bytes(b"# spam export 1\nhello@1.0.0\n")
    os.chmod(only, 0o600)
    s.value(locked, "import", only)
    assert s.names(locked) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    return f, listed


def rollback_locked(s):
    """Stage 8 #12 part 1 meets part 3: a rollback is a change like any other,
    so the lock rule (D-135) holds for it. The agent's choice (D-131/D-135,
    awaiting the owners): a rollback that only removes records or brings back
    locked ones is allowed; one that would bring back a version outside the
    lockfile is refused (`locked`), also as --dry-run, and changes nothing;
    after unlock it is allowed."""
    f = Fixture(s, "lkroll")
    state = f.state(s, "lk-rollback")
    s.value(state, "install", "hello")
    first = s.value(state, "history")[0]["generation"]
    f.newer(s)
    s.value(state, "update")
    s.value(state, "upgrade")
    s.value(state, "install", "tool")
    upgraded = {("hello", "1.2.0"), ("libgreet", "1.1.0")}
    assert s.names(state) == upgraded | {("tool", "1.0.0")}
    s.value(state, "lock")
    # Back one step: tool is removed, nothing is added.
    assert s.value(state, "rollback")["changed"] and s.names(state) == upgraded
    # Forward again: tool 1.0.0 is in the lockfile.
    assert s.value(state, "rollback")["changed"] and s.names(state) == upgraded | {("tool", "1.0.0")}
    # To the first state: hello 1.0.0 and libgreet 1.0.0 are not in the lockfile.
    before = s.snapshot(state)
    for extra in ([], ["--dry-run"]):
        error = s.error(state, "rollback", first, *extra)
        assert error["code"] == "locked" and "not in the lockfile" in error["message"], (extra, error)
        assert s.snapshot(state) == before, extra
    s.value(state, "unlock")
    assert s.value(state, "rollback", first)["changed"]
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    assert s.value(state, "check")["ok"]


def matrices(s, f, listed):
    """Errors and self-SIGKILL at every checkpoint of lock, unlock and import:
    afterwards check passes, the state is the old or the new one, and a retry
    ends in the new one."""
    c = s.c
    results = []
    work = f.state(s, "lk-matrix-work")
    s.value(work, "install", "hello")
    backup = s.base / "lk-matrix-backup"

    def save():
        if backup.exists():
            shutil.rmtree(backup)
        shutil.copytree(work, backup, symlinks=True)

    def reset():
        shutil.rmtree(work)
        shutil.copytree(backup, work, symlinks=True)

    def steps(*args):
        reset()
        calibration = s.spam(work, *args, executable=c["fault"])
        found = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
        assert found, args
        return found

    def run(args, number, killed):
        reset()
        injected = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
        s.spam(work, *args, executable=c["fault"], status=-9 if killed else 1, environment=injected)
        checked = s.value(work, "check")
        assert checked["ok"] and not tmp_leftovers(work), (args, number, killed, checked)

    # lock
    save()
    expected = None
    found = steps("lock")
    expected = lockfile(work).read_bytes()
    assert [l.split()[-1] for l in found] == ["lock-written", "before-commit", "committed", "commit-synced"], found
    for number in range(1, len(found) + 1):
        for killed in (False, True):
            run(["lock"], number, killed)
            path = lockfile(work)
            assert not path.exists() or path.read_bytes() == expected, (number, killed)
            if path.exists():
                assert code(s, work, "lock") == "exists"
            else:
                s.value(work, "lock")
            assert path.read_bytes() == expected
    results.append(f"lock: {len(found)} checkpoints, error and SIGKILL at each")

    # unlock (from the locked state)
    reset()
    s.value(work, "lock")
    save()
    found = steps("unlock")
    assert [l.split()[-1] for l in found] == ["before-commit", "committed", "commit-synced"], found
    for number in range(1, len(found) + 1):
        for killed in (False, True):
            run(["unlock"], number, killed)
            path = lockfile(work)
            assert not path.exists() or path.read_bytes() == expected, (number, killed)
            if path.exists():
                s.value(work, "unlock")
            else:
                assert code(s, work, "unlock") == "not-found"
            assert not path.exists()
    results.append(f"unlock: {len(found)} checkpoints, error and SIGKILL at each")

    # import (into a fresh state with the repository added)
    shutil.rmtree(work)
    add(s, work, f.label, f.directory, f.root)
    save()
    new = {("hello", "1.0.0"), ("libgreet", "1.0.0"), ("tool", "1.0.0")}
    found = steps("import", listed)
    assert s.names(work) == new
    for number in range(1, len(found) + 1):
        for killed in (False, True):
            run(["import", listed], number, killed)
            assert s.names(work) in (set(), new), (number, killed, s.names(work))
            if s.names(work) == set():
                s.value(work, "import", listed)
            else:
                assert code(s, work, "import", listed) == "exists"
            assert s.names(work) == new and s.value(work, "check")["ok"], (number, killed)
            leftovers = [p for p in (work / "cache").iterdir() if p.name.startswith(".tmp-")]
            assert not leftovers, (number, killed, leftovers)
    results.append(f"import: {len(found)} checkpoints, error and SIGKILL at each")
    return results


def test(s):
    usage(s)
    f = lock_paths(s)
    hostile(s, f)
    commit_guards(s, f)
    hostile_leftovers(s, f)
    bare_profile(s, f)
    empty_import(s, f)
    lock_errors(s, f)
    largest_export(s, f)
    import_limits(s, f)
    g, listed = export_import(s)
    rollback_locked(s)
    s.c["matrix"].extend(matrices(s, g, listed))
