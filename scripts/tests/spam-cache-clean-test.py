"""Stage 8 #12 part 7 integration (D-138), run by spam-repo-test.py inside the
BUILD-confined spam-core runner. `spam cache clean` through the real `spam`:
usage, an absent state, the confirmation rule, dry runs, what is removed and
that nothing else in the scope changes, a cache refilled by the next install,
the user scope and profiles, hostile cache trees (every one refused with
nothing removed and nothing outside followed), the scope lock in both orders,
and error and self-SIGKILL at every checkpoint. Every path is under
BUILD/test/spam-core.
"""
import hashlib
import json
import os
import shutil
import stat

SHA = "0123456789abcdef" * 4


def listing(path):
    """Every entry under `path` (type, mode, owner, links, link target, size and
    SHA-256 of a regular file). FIFOs and devices are never opened. Inode
    numbers are left out: a host directory bind-mounted into a container may
    report new ones for unchanged files."""
    out = {}
    for current, dirs, files in os.walk(path, followlinks=False):
        for name in sorted(dirs + files):
            p = os.path.join(current, name)
            st = os.lstat(p)
            item = (stat.S_IFMT(st.st_mode), stat.S_IMODE(st.st_mode), st.st_uid, st.st_nlink)
            if stat.S_ISLNK(st.st_mode):
                item += (os.readlink(p),)
            elif stat.S_ISREG(st.st_mode):
                item += (st.st_size, hashlib.sha256(open(p, "rb").read()).hexdigest())
            out[os.path.relpath(p, path)] = item
    return out


def outside_cache(path):
    return {k: v for k, v in listing(path).items() if k != "cache" and not k.startswith("cache/")}


def test(s, standard, add):
    c = s.c
    lines = []
    directory, digest, packages = standard(s, "cache")

    def run(state, *args, status=0, executable=None, environment=None):
        return s.spam(state, *args, status=status, executable=executable, environment=environment)

    def clean(state, *extra, status=0, **kwargs):
        r = run(state, "cache", "clean", *extra, status=status, **kwargs)
        return json.loads(r.stdout) if status == 0 else json.loads(r.stderr)["error"]

    def cached(state):
        cache = state / "cache"
        return sorted(p.name for p in cache.iterdir()) if cache.exists() else []

    def archive_names():
        return sorted(hashlib.sha256(p[0].read_bytes()).hexdigest() + ".slpkg" for p in packages)

    # ---------------------------------------------------------------- usage
    state = s.state("cache-usage")
    for args in [["cache"], ["cache", "bogus"], ["cache", "clean", "extra"],
                 ["cache", "clean", "--profile", "work"], ["cache", "clean", "--forget"],
                 ["cache", "clean", "--root-sha256", SHA], ["cache", "clean", "--mirror", "http://h/r"],
                 ["cache", "clean", "--with", "x.slpkg"], ["cache", "clean", "--key", "k"],
                 ["cache", "clean", "--explicit"], ["cache", "list"]]:
        error = s.error(state, *args, status=2)
        assert error["code"] == "usage", (args, error)
    assert not state.exists()

    # ---------------------------------------------------------- no state yet
    for extra in [[], ["--yes"], ["--dry-run"], ["--dry-run", "--yes"]]:
        r = clean(state, *extra)
        assert r["ok"] and not r["changed"] and not r["would_change"] and r["plan"] == [], r
        assert r["files"] == 0 and r["bytes"] == 0 and r["path"] == f"{state}/cache", r
        assert r["dry_run"] == ("--dry-run" in extra), r
        assert not state.exists(), extra
    lines.append("cache clean: usage refused, an absent state is an empty cache and is not created")

    # ---------------------------------------------------- the ordinary case
    state = s.state("cache-main")
    add(s, state, "cache", directory, digest)
    # A state without a cache directory (no install yet) is an empty cache.
    assert not (state / "cache").exists()
    r = clean(state, "--yes")
    assert not r["changed"] and r["files"] == 0 and not (state / "cache").exists(), r
    s.value(state, "install", "hello@1")
    assert len(cached(state)) == 2 and set(cached(state)) <= set(archive_names()), cached(state)
    # An interrupted write of an archive (spam check would remove it too).
    leftover = state / "cache" / (".tmp-" + "ab" * 16)
    leftover.write_bytes(b"partial")
    leftover.chmod(0o600)
    before = listing(state)
    sizes = {p.name: p.stat().st_size for p in (state / "cache").iterdir()}
    # Without --yes: refused (also the dry run), nothing changes.
    for extra in [[], ["--dry-run"]]:
        error = clean(state, *extra, status=1)
        assert error["code"] == "confirm" and "3 file(s)" in error["message"] and "--yes" in error["message"], error
        assert listing(state) == before, extra
    # The dry run lists every file and removes nothing.
    r = clean(state, "--dry-run", "--yes")
    assert r["dry_run"] and not r["changed"] and r["would_change"] and r["files"] == 3, r
    assert r["bytes"] == sum(sizes.values()), r
    expected = sorted([{"action": "remove-interrupted-write", "path": "cache/" + leftover.name,
                        "size": len(b"partial")}] +
                      [{"action": "remove-cached-archive", "path": "cache/" + n, "size": sizes[n]}
                       for n in sizes if n.endswith(".slpkg")], key=lambda p: p["path"])
    assert r["plan"] == expected, (r["plan"], expected)
    assert listing(state) == before
    # The real run removes exactly those files; everything else is unchanged.
    r = clean(state, "--yes")
    assert r["changed"] and r["files"] == 3 and r["plan"] == expected, r
    assert cached(state) == [] and (state / "cache").is_dir()
    assert outside_cache(state) == {k: v for k, v in before.items() if not k.startswith("cache")}
    assert s.value(state, "check")["ok"]
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    r = clean(state, "--yes")
    assert not r["changed"] and not r["would_change"] and r["files"] == 0, r
    # The next install fetches the archives again and verifies them as always.
    s.value(state, "install", "hello@2")
    assert set(cached(state)) <= set(archive_names()) and len(cached(state)) == 1, cached(state)
    s.value(state, "remove", "hello@1")
    s.value(state, "install", "hello@1")
    assert len(cached(state)) == 2
    assert s.value(state, "check")["ok"]
    # Human output: the plan, then one summary line.
    human = c["invoke"](["cache", "clean", "--yes", "--root", state], add_root=False).stdout.decode()
    first, second = human.splitlines()
    assert first.startswith("plan: [") and "remove-cached-archive" in first, human
    assert second.startswith("cache clean complete: removed 2 file(s) (") and f"from {state}/cache" in second, human
    human = c["invoke"](["cache", "clean", "--dry-run", "--yes", "--root", state], add_root=False).stdout.decode()
    assert human.splitlines() == ["plan: []", f"no change: {state}/cache holds nothing to remove"], human
    lines.append("cache clean: confirmation, dry run, removal of archives and interrupted writes only, refill")

    # ------------------------------------------------ user scope and profiles
    home = s.base / "cache-home"
    if home.exists():
        shutil.rmtree(home)
    home.mkdir(mode=0o700)
    env = dict(c["env"], HOME=str(home))
    flags = ["--user"] if c["ROOT"] else []

    def user(*args, status=0):
        r = c["invoke"]([*args, *flags, "--json"], status=status, add_root=False, environment=env)
        return json.loads(r.stdout) if status == 0 else json.loads(r.stderr)["error"]
    user("repo", "add", "cache", directory, "--root-sha256", digest)
    user("install", "hello@1")
    user("profile", "create", "work")
    user("install", "hello@2", "--profile", "work")
    scope_state = home / ".local/share/spam"
    assert len(cached(scope_state)) == 3
    r = user("cache", "clean", "--yes")
    assert r["files"] == 3 and r["scope"] == "user" and r["path"] == f"{scope_state}/cache", r
    assert cached(scope_state) == []
    # The cache is the scope's: both profiles keep their packages.
    listed = lambda *extra: {(p["name"], p["version"]) for p in user("list", *extra)}
    assert listed() == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    assert listed("--profile", "work") == {("hello", "2.0.0"), ("libgreet", "1.0.0")}
    assert user("check")["ok"]
    if not c["ROOT"]:
        error = user("cache", "clean", "--system", "--yes", status=1)
        assert error["code"] == "permission", error
    lines.append("cache clean: the user scope's cache is shared by its profiles; --system needs root")

    # ------------------------------------------------------- hostile trees
    lines.append(hostile(s, add, directory, digest, listing))
    lines.append(concurrency(s, add, directory, digest, cached))
    lines.append(oversized(s, add, directory, digest, cached))
    c["matrix"].append(matrix(s, add, directory, digest, cached))
    return lines


def hostile(s, add, directory, digest, listing):
    """Anything in the cache that spam does not write refuses the whole command:
    nothing is removed, nothing outside the cache is followed or touched."""
    c = s.c
    # As root, --root DIR is the system scope's policy (root, 0755 and 0644).
    dmode, fmode = (0o755, 0o644) if c["ROOT"] else (0o700, 0o600)
    other_dmode, other_fmode = (0o750, 0o600) if c["ROOT"] else (0o755, 0o644)
    work = s.base / "cache-hostile"
    outside = s.base / "cache-outside"
    payload = (s.base / "cache-payload")
    payload.write_bytes(b"not spam's")

    def fresh():
        if work.exists():
            shutil.rmtree(work)
        if outside.exists():
            shutil.rmtree(outside)
        outside.mkdir(mode=0o700)
        (outside / "keep").write_bytes(b"outside")
        (outside / (SHA + ".slpkg")).write_bytes(b"outside archive")
        # Another state's cache: only archives spam would accept, of the right
        # owner and modes, so only the link itself can refuse it (review P3-1).
        other = outside / "other-state/cache"
        other.mkdir(parents=True, mode=0o700)
        other.chmod(dmode)
        for content in [b"other archive one", b"other archive two"]:
            archive = other / (hashlib.sha256(content).hexdigest() + ".slpkg")
            archive.write_bytes(content)
            archive.chmod(fmode)
        add(s, work, "cache", directory, digest)
        cache = work / "cache"
        cache.mkdir(mode=0o700)
        cache.chmod(dmode)
        content = b"a cached archive"
        good = cache / (hashlib.sha256(content).hexdigest() + ".slpkg")
        good.write_bytes(content)
        good.chmod(fmode)
        # Sound before the damage: check passes and the dry run lists the file.
        assert s.value(work, "check")["ok"]
        assert json.loads(s.spam(work, "cache", "clean", "--dry-run", "--yes").stdout)["files"] == 1
        return cache

    def plant(name, make):
        def build(cache):
            make(cache / name)
        return build

    def fifo(p):
        os.mkfifo(p, 0o600)

    def directory_entry(p):
        p.mkdir(mode=0o700)
        (p / "inside").write_bytes(b"x")

    def hard(p):
        os.link(outside / "keep", p)
        os.chmod(p, fmode)

    def regular(mode, content=b"x"):
        def make(p):
            p.write_bytes(content)
            p.chmod(mode)
        return make

    def cache_link(cache):
        shutil.rmtree(cache)
        cache.symlink_to(outside)

    def cache_link_other(cache):
        shutil.rmtree(cache)
        cache.symlink_to(outside / "other-state/cache")

    def cache_file(cache):
        shutil.rmtree(cache)
        cache.write_bytes(b"not a directory")
        cache.chmod(0o600)

    def cache_mode(cache):
        cache.chmod(other_dmode)

    cases = [
        ("an unknown name", plant("notes.txt", regular(fmode))),
        ("an upper-case digest", plant("AB" * 32 + ".slpkg", regular(fmode))),
        ("a short digest", plant("ab" * 31 + ".slpkg", regular(fmode))),
        ("a trusted-state name", plant("s-" + "ab" * 16 + ".json", regular(fmode))),
        ("a symbolic link as archive", plant(SHA + ".slpkg", lambda p: p.symlink_to(outside / (SHA + ".slpkg")))),
        ("a symbolic link as interrupted write", plant(".tmp-" + "cd" * 16, lambda p: p.symlink_to(outside / "keep"))),
        ("a dangling symbolic link", plant(SHA + ".slpkg", lambda p: p.symlink_to(outside / "missing"))),
        ("a directory as archive", plant(SHA + ".slpkg", directory_entry)),
        ("a directory as interrupted write", plant(".tmp-" + "cd" * 16, directory_entry)),
        ("a FIFO as archive", plant(SHA + ".slpkg", fifo)),
        ("a hard link as archive", plant(SHA + ".slpkg", hard)),
        ("a hard link as interrupted write", plant(".tmp-" + "cd" * 16, hard)),
        (f"an archive of mode {other_fmode:o}", plant(SHA + ".slpkg", regular(other_fmode))),
        ("an archive of mode 0666", plant(SHA + ".slpkg", regular(0o666))),
        ("an archive of mode 4600", plant(SHA + ".slpkg", regular(0o4600))),
        ("a cache directory that is a symbolic link", cache_link),
        ("a cache directory linked to another state's sound cache", cache_link_other),
        ("a cache directory that is a file", cache_file),
        (f"a cache directory of mode {other_dmode:o}", cache_mode),
    ]
    if c["ROOT"]:
        def foreign(p):
            p.write_bytes(b"x")
            p.chmod(fmode)
            os.chown(p, 1, 1)

        def foreign_dir(cache):
            os.chown(cache, 1, 1)
        cases += [("an archive of another owner", plant(SHA + ".slpkg", foreign)),
                  ("an interrupted write of another owner", plant(".tmp-" + "cd" * 16, foreign)),
                  ("a cache directory of another owner", foreign_dir)]
    for label, damage in cases:
        cache = fresh()
        damage(cache)
        before, around = listing(work), listing(outside)
        for extra in [["--yes"], ["--dry-run", "--yes"], []]:
            error = s.error(work, "cache", "clean", *extra)
            assert error["code"] == "modified", (label, extra, error)
            assert "nothing was removed" in error["message"], (label, error)
            after, beside = listing(work), listing(outside)
            assert after == before and beside == around, (
                label, extra, {k: (before.get(k), after.get(k)) for k in set(before) | set(after) if before.get(k) != after.get(k)},
                {k: (around.get(k), beside.get(k)) for k in set(around) | set(beside) if around.get(k) != beside.get(k)})
        # spam check agrees the cache is damaged (or refuses the directory).
        assert s.error(work, "check")["code"] in ("modified", "invalid", "io"), label
    shutil.rmtree(work)
    shutil.rmtree(outside)
    return f"cache clean: {len(cases)} hostile cache trees refused, nothing removed or followed"


def concurrency(s, add, directory, digest, cached):
    """The scope lock decides, deterministically held at a checkpoint, in both
    orders; a dry run takes no lock."""
    c = s.c
    from runpy import run_path
    helpers = run_path(str(c["root"] / "scripts/tests/spam-profiles-test.py"))
    held, release = helpers["held"], helpers["release"]
    state = s.state("cache-concurrent")
    add(s, state, "cache", directory, digest)
    # An install holds the lock between fetching into the cache and staging:
    # cache clean is busy; a dry run answers (it sees the archive just written).
    proc = held(c, ["install", "hello@1", "--json", "--root", state], "cache-written")
    try:
        assert s.error(state, "cache", "clean", "--yes")["code"] == "busy"
        r = json.loads(s.spam(state, "cache", "clean", "--dry-run", "--yes").stdout)
        assert r["files"] == 1 and not r["changed"], r
    finally:
        status, _, err = release(proc)
    assert status == 0, err
    assert len(cached(state)) == 2
    # cache clean holds the lock after its inspection: install, repo update,
    # repo remove and a second cache clean are busy.
    s.value(state, "remove", "hello")
    proc = held(c, ["cache", "clean", "--yes", "--json", "--root", state], "checked")
    try:
        for args in [["install", "hello@2"], ["repo", "update"], ["repo", "remove", "cache"],
                     ["cache", "clean", "--yes"]]:
            assert s.error(state, *args)["code"] == "busy", args
    finally:
        status, out, err = release(proc)
    assert status == 0, err
    assert json.loads(out)["files"] == 2 and cached(state) == []
    s.value(state, "install", "hello@2")
    assert s.value(state, "check")["ok"]
    # A name that vanishes between the listing and its inspection (review P3-2).
    # A dry run holds no lock: it shows the cache without that name.
    planted = state / "cache" / (".tmp-" + "cd" * 16)
    planted.write_bytes(b"partial")
    planted.chmod(0o600)
    names = cached(state)
    assert len(names) == 2, names
    proc = held(c, ["cache", "clean", "--dry-run", "--yes", "--json", "--root", state], "cache-listed")
    try:
        (state / "cache" / names[0]).unlink()
    finally:
        status, out, err = release(proc)
    assert status == 0, err
    r = json.loads(out)
    assert r["files"] == 1 and [e["path"] for e in r["plan"]] == ["cache/" + names[1]], r
    assert cached(state) == names[1:]
    # A real run holds the lock, which every writer of the cache holds: a name
    # that vanishes anyway is an error and nothing is removed.
    leftover = state / "cache" / (".tmp-" + "ab" * 16)
    leftover.write_bytes(b"partial")
    leftover.chmod(0o600)
    proc = held(c, ["cache", "clean", "--yes", "--json", "--root", state], "cache-listed")
    try:
        leftover.unlink()
    finally:
        status, out, err = release(proc)
    assert status == 1 and out == b"", (status, out, err)
    assert json.loads(err)["error"]["code"] == "io", err
    assert cached(state) == names[1:]
    assert s.value(state, "check")["ok"]
    return "cache clean: the scope lock in both orders; a dry run takes none; a vanished name"


def oversized(s, add, directory, digest, cached):
    """More entries than spam reads from one directory (32,768): the message
    names the cache directory, the limit, that nothing was removed and what to
    do (review P3-5); with entries moved out, cache clean empties it."""
    c = s.c
    dmode = 0o755 if c["ROOT"] else 0o700
    state = s.state("cache-oversized")
    add(s, state, "cache", directory, digest)
    cache = state / "cache"
    cache.mkdir(mode=0o700)
    cache.chmod(dmode)
    limit = 32768
    for number in range(limit + 1):
        fd = os.open(cache / (".tmp-%032x" % number), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        os.close(fd)
    for extra in [["--yes"], ["--dry-run", "--yes"], []]:
        error = s.error(state, "cache", "clean", *extra)
        assert error["code"] == "invalid", (extra, error)
        message = error["message"]
        assert str(cache) in message and "32,768" in message and "nothing was removed" in message, message
        assert "by hand" in message, message
        assert len(os.listdir(cache)) == limit + 1
    # Moved out by hand (removed here, to stay quick under emulation).
    for number in range(2, limit + 1):
        (cache / (".tmp-%032x" % number)).unlink()
    r = json.loads(s.spam(state, "cache", "clean", "--yes").stdout)
    assert r["files"] == 2 and r["changed"], r
    assert cached(state) == []
    assert s.value(state, "check")["ok"]
    shutil.rmtree(state)
    return "cache clean: a cache above 32,768 entries is refused with what to do"


def matrix(s, add, directory, digest, cached):
    """Error and self-SIGKILL at every checkpoint of cache clean: the cache holds
    a subset of its files, spam check passes, a retry empties it and the next
    install works."""
    c = s.c
    work = s.state("cache-matrix")
    add(s, work, "cache", directory, digest)
    s.value(work, "install", "hello@1")
    leftover = work / "cache" / (".tmp-" + "ef" * 16)
    leftover.write_bytes(b"partial")
    leftover.chmod(0o600)
    files = set(cached(work))
    assert len(files) == 3
    # Tree links name the state's absolute path: the copy is restored to it.
    saved = s.base / "cache-matrix-saved"
    if saved.exists():
        shutil.rmtree(saved)
    shutil.copytree(work, saved, symlinks=True)

    def reset():
        shutil.rmtree(work)
        shutil.copytree(saved, work, symlinks=True)
    calibration = s.spam(work, "cache", "clean", "--yes", executable=c["fault"])
    steps = [l.split()[-1] for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert steps == ["locked", "cache-listed", "checked", "cache-file-removed", "cache-file-removed", "cache-file-removed",
                     "cache-synced"], steps
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            injected = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            s.spam(work, "cache", "clean", "--yes", executable=c["fault"], status=-9 if killed else 1,
                   environment=injected)
            left = set(cached(work))
            assert left <= files, (number, killed, left)
            removed = max(0, min(number - 3, 3))
            assert len(left) == 3 - removed, (number, killed, left)
            # spam check (a writer) removes an interrupted write that is left.
            assert s.value(work, "check")["ok"], (number, killed)
            assert set(cached(work)) == left - {leftover.name}, (number, killed)
            r = json.loads(s.spam(work, "cache", "clean", "--yes").stdout)
            assert r["files"] == len(left - {leftover.name}), (number, killed, r)
            assert cached(work) == [], (number, killed)
            assert s.value(work, "check")["ok"]
            assert s.names(work) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    reset()
    s.value(work, "install", "hello@2")
    assert s.value(work, "check")["ok"]
    return f"cache clean: {len(steps)} checkpoints, error and SIGKILL at each"
