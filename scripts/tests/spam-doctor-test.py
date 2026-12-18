"""Stage 8 #12 part 5 integration (D-136), invoked only by the BUILD-confined
spam-core runner: `spam doctor [--fix --yes]` and `spam env shell NAME`.

Every check doctor makes is run against a deliberately damaged state that it
must report; every repair against one where the damage must be gone and nothing
else changed; the repairs run under a fault and self-SIGKILL matrix after which
the next doctor still finishes them. Hostile trees (links out of SPAM's
directories, foreign entry types) must be reported and left alone.

`env shell` is exercised up to and through the real exec: SHELL names a test
script that prints its argv, environment and exit status, so the environment the
shell receives is observed without a seam in spam. Every path is under
BUILD/test/spam-core; HOME always points there.
"""
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
from runpy import run_path


class Doctor:
    def __init__(self, c, label):
        self.c = c
        self.base = c["scratch"] / f"doctor-{label}"
        if self.base.exists():
            shutil.rmtree(self.base)
        self.base.mkdir(mode=0o700)
        self.home = self.base / "home"
        self.home.mkdir(mode=0o700)
        self.env = dict(c["env"], HOME=str(self.home))
        self.state = self.base / "state"
        self.user = ["--user"] if c["ROOT"] else []
        self.dir_mode = 0o755 if c["ROOT"] else 0o700
        self.file_mode = 0o644 if c["ROOT"] else 0o600

    def spam(self, *args, status=0, executable=None, environment=None, mine=False):
        """--root state, or (mine) the HOME-based default user state with ~/.local/bin."""
        where = self.user if mine else ["--root", self.state]
        kw = {"executable": executable} if executable else {}
        return self.c["invoke"]([*args, "--json", *where], status=status, add_root=False,
                                environment=environment or self.env, **kw)

    def val(self, *args, **kw):
        return json.loads(self.spam(*args, **kw).stdout)

    def error(self, *args, status=1, **kw):
        return json.loads(self.spam(*args, status=status, **kw).stderr)["error"]

    def doctor(self, *extra, status=0, mine=False, executable=None, environment=None):
        """Run doctor; returns (report, error or None)."""
        r = self.spam("doctor", *extra, status=status, mine=mine, executable=executable,
                      environment=environment)
        report = json.loads(r.stdout) if r.stdout else None
        err = json.loads(r.stderr)["error"] if status else None
        return report, err

    def install(self, name, profile=None, mine=False, **kw):
        extra = ["--profile", profile] if profile else []
        return self.val("install", self.c["package"](name, **kw), "--key", self.c["key"], *extra, mine=mine)

    def snap(self, path=None):
        return self.c["snapshot"](path or self.base)

    def profile(self, name, mine=False):
        return (self.home / ".local/share/spam" if mine else self.state) / "profiles" / name


def problems(report, **match):
    return [p for p in report["problems"] if all(p[k] == v for k, v in match.items())]


def one(report, **match):
    found = problems(report, **match)
    assert len(found) == 1, (match, report)
    return found[0]


def pointer(home):
    """A pending pointer as an interrupted operation leaves it."""
    (home / "current.next").symlink_to("generations/g-" + "0" * 32)


def rewrite(path, change):
    """Change a file's bytes in place, keeping its mode."""
    mode = stat.S_IMODE(os.lstat(path).st_mode)
    path.chmod(0o600)
    path.write_bytes(change(path.read_bytes()))
    path.chmod(mode)


def held(c, args, label, environment):
    command = [str(c["fault"]), *map(str, args)]
    proc = subprocess.Popen(command, cwd=c["scratch"], env=dict(environment, SPAM_TEST_HOLD=label),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    seen = []
    while True:
        line = proc.stderr.readline()
        assert line, (command, seen, proc.wait(timeout=30))
        seen.append(line)
        if line.strip() == f"fault-hold: {label}".encode():
            return proc


def usage(c):
    d = Doctor(c, "usage")
    for args in [["doctor", "extra"], ["doctor", "--profile", "work"], ["doctor", "--dry-run"],
                 ["doctor", "--fix", "--dry-run"], ["check", "--fix"], ["list", "--fix"],
                 ["env"], ["env", "create", "x"], ["env", "shell"], ["env", "shell", "a", "b"],
                 ["env", "shell", "-bad"], ["env", "shell", "a:b"], ["env", "shell", "x" * 65],
                 ["env", "shell", "work", "--profile", "work"], ["env", "shell", "work", "--with", "x"]]:
        assert d.error(*args, status=2)["code"] == "usage", args
    # --json without --dry-run would mix JSON with the shell's own output.
    r = c["invoke"](["env", "shell", "work", "--json", "--root", d.state], status=2, add_root=False,
                    environment=d.env)
    assert json.loads(r.stderr)["error"]["code"] == "usage", r.stderr
    assert not d.state.exists()
    # An ordinary user may not repair the system scope (refused before anything).
    if not c["ROOT"]:
        r = c["invoke"](["doctor", "--system", "--fix", "--yes", "--json"], status=1, add_root=False,
                        environment=d.env)
        assert json.loads(r.stderr)["error"]["code"] == "permission", r.stderr


def clean(c):
    d = Doctor(c, "clean")
    # No state: nothing to check, nothing created (also with --fix --yes).
    for extra in [(), ("--fix", "--yes")]:
        report, _ = d.doctor(*extra)
        assert report["ok"] and report["problems"] == [] and report["profiles"] == [], report
        assert not d.state.exists()
    d.install("dcalpha")
    d.val("profile", "create", "work")
    d.install("dcbeta", profile="work")
    d.val("profile", "create", "empty")
    before = d.snap()
    report, _ = d.doctor()
    assert report == {
        "ok": True, "fix": False, "problems": [], "remaining": 0, "repairable": 0, "notes": [],
        "profiles": [{"name": "default", "packages": 1}, {"name": "empty", "packages": 0},
                     {"name": "work", "packages": 1}],
        "repositories": [], "read_only": False, "scope": "system" if c["ROOT"] else "user",
        "state": str(d.state)}, report
    out = c["invoke"](["doctor", "--root", d.state], add_root=False, environment=d.env).stdout.decode()
    assert out.startswith(f"doctor: {'system' if c['ROOT'] else 'user'} scope at {d.state}: 3 profile(s), 0 repositories checked")
    assert out.rstrip().endswith("doctor: PASS"), out
    report, _ = d.doctor("--fix", "--yes")
    assert report["ok"] and report["fix"] and report["problems"] == []
    assert d.snap() == before


def pending_pointers(c):
    """A pending pointer in an active and in an inactive profile: reported with its
    repair; --fix without --yes changes nothing (confirm); --fix --yes removes
    exactly the pointers. A pointer that is not one SPAM writes is reported and
    never removed or followed."""
    d = Doctor(c, "pointer")
    d.install("dpalpha")
    d.val("profile", "create", "work")
    d.install("dpbeta", profile="work")
    d.val("profile", "create", "idle")
    pointer(d.profile("work"))
    pointer(d.profile("idle"))
    before = d.snap()
    report, err = d.doctor(status=1)
    assert err["code"] == "problems" and "2 problem(s) remain (2 repairable" in err["message"], err
    for name in ("work", "idle"):
        p = one(report, name=name)
        assert p["area"] == "profile" and p["code"] == "interrupted" and p["fix"] and not p["fixed"], p
        assert str(d.profile(name) / "current.next") in p["message"], p
    assert report["remaining"] == 2 and report["repairable"] == 2 and not report["ok"]
    report, err = d.doctor("--fix", status=1)
    assert err["code"] == "confirm" and not report["fix"], (report, err)
    assert d.snap() == before
    report, _ = d.doctor("--fix", "--yes")
    assert report["ok"] and [p["fixed"] for p in report["problems"]] == [True, True], report
    after = d.snap()
    gone = {f"state/profiles/{n}/current.next" for n in ("work", "idle")}
    assert [e for e in before if e[0] not in gone] == after, "doctor changed more than the pointers"
    assert d.doctor()[0]["ok"] and d.val("check")["ok"]
    # Hostile pointers: a link out of the state, a regular file. Never removed.
    outside = d.base / "outside"
    outside.mkdir()
    (outside / "keep").write_text("keep")
    (d.profile("work") / "current.next").symlink_to(outside)
    (d.profile("idle") / "current.next").write_text("not a link")
    before = d.snap()
    report, err = d.doctor("--fix", "--yes", status=1)
    assert one(report, name="work")["code"] == "invalid" and one(report, name="work")["fix"] is None, report
    assert one(report, name="idle")["fix"] is None and not one(report, name="idle")["fixed"], report
    assert report["remaining"] == 2 and err["code"] == "problems"
    assert d.snap() == before and (outside / "keep").read_text() == "keep"
    # A pointer with the right text that another account owns is not SPAM's
    # either (only root can give a link to another uid).
    if not c["ROOT"]:
        print("spam-doctor: SKIP when not root: a pending pointer owned by another uid (needs lchown)",
              flush=True)
        return
    (d.profile("work") / "current.next").unlink()
    (d.profile("idle") / "current.next").unlink()
    foreign = d.profile("work") / "current.next"
    pointer(d.profile("work"))
    os.lchown(foreign, 1000, 1000)
    before = d.snap()
    report, err = d.doctor("--fix", "--yes", status=1)
    p = one(report, name="work")
    assert p["code"] == "invalid" and "foreign pending pointer" in p["message"], p
    assert p["fix"] is None and not p["fixed"] and err["code"] == "problems", report
    assert d.snap() == before and os.lstat(foreign).st_uid == 1000
    foreign.unlink()


def damaged_profiles(c):
    """Damage in several profiles at once: every profile is reported (doctor does
    not stop at the first), none is repaired, nothing changes."""
    d = Doctor(c, "damaged")
    d.install("ddalpha")
    for name in ("one", "two", "three", "four", "idle"):
        d.val("profile", "create", name)
    for name in ("one", "two", "three", "four"):
        d.install(f"dd{name}", profile=name)
    # one: an unmanaged file in the active tree; two: a changed store object;
    # three: an unreadable database; four: a group-writable profile directory;
    # idle: its generations/ directory is missing.
    (d.profile("one") / "current/tree/stray").write_text("stray")
    db = json.loads((d.profile("two") / "current/database.json").read_text())
    rewrite(d.state / "store" / db["packages"][0]["archive"] / "root/bin/ddtwo", lambda b: b + b"x")
    rewrite(d.profile("three") / "current/database.json", lambda b: b"{")
    d.profile("four").chmod(0o770)
    (d.profile("idle") / "generations").rmdir()
    # Unmanaged entries in profiles/, and an interrupted profile create.
    (d.state / "profiles/Bad name").mkdir(mode=d.dir_mode)
    (d.state / "profiles/.junk").write_text("x")
    (d.state / "profiles" / (".create-" + "a" * 32)).mkdir(mode=d.dir_mode)
    before = d.snap()
    report, err = d.doctor("--fix", "--yes", status=1)
    assert d.snap() == before, "doctor --fix changed a damaged state"
    assert one(report, name="one")["code"] == "modified" and one(report, name="one")["remedy"], report
    assert one(report, name="two")["code"] == "modified", report
    assert one(report, name="three")["area"] == "profile", report
    assert one(report, name="four")["code"] == "invalid", report
    assert one(report, name="idle")["area"] == "profile", report
    unmanaged = problems(report, area="profile", name="")
    assert sorted(p["message"].split("/")[-1].split(";")[0] for p in unmanaged) == [".junk", "Bad name"], unmanaged
    assert any(".create-" in n and "interrupted profile create" in n for n in report["notes"]), report
    assert all(not p["fixed"] and p["fix"] is None for p in report["problems"]), report
    assert {p["name"] for p in report["profiles"]} >= {"default", "one", "two", "three", "four", "idle"}
    assert report["remaining"] == len(report["problems"]) == 7 and err["code"] == "problems"
    # The state root itself: unsafe mode and the layout before profiles.
    d.state.chmod(0o777)
    report, _ = d.doctor(status=1)
    assert [(p["area"], p["code"]) for p in report["problems"]] == [("state", "invalid")], report
    d.state.chmod(d.dir_mode)
    (d.state / "current").symlink_to("generations/x")
    report, _ = d.doctor("--fix", "--yes", status=1)
    assert [(p["area"], p["code"]) for p in report["problems"]] == [("state", "unsupported-layout")], report
    (d.state / "current").unlink()
    assert d.snap() == before


def store_object(c):
    """Issue #181: doctor reports a damaged store object no profile uses once,
    with its digest and path, and leaves it alone with --fix."""
    d = Doctor(c, "store-object")
    d.install("dgkeep")
    d.install("dgdrop")
    db = json.loads((d.profile("default") / "current/database.json").read_text())
    digest = next(p["archive"] for p in db["packages"] if p["name"] == "dgdrop")
    d.val("remove", "dgdrop")
    obj = d.state / "store" / digest
    target = obj / "root/bin/dgdrop"
    rewrite(target, lambda b: b + b"x")
    before = d.snap()
    report, err = d.doctor(status=1)
    p = one(report, area="store")
    assert p["code"] == "modified" and digest in p["message"], p
    assert f"store/{digest}/root/bin/dgdrop" in p["message"], p
    assert p["fix"] is None and p["remedy"] and not p["fixed"], p
    assert report["remaining"] == len(report["problems"]) == 1 and err["code"] == "problems", report
    error = d.error("check")
    assert error["code"] == "modified" and digest in error["message"], error
    report, _ = d.doctor("--fix", "--yes", status=1)
    assert d.snap() == before and one(report, area="store")["fix"] is None, report
    shutil.rmtree(obj)
    report, _ = d.doctor()
    assert report["ok"] and report["problems"] == [], report


def links(c):
    """The default profile's ~/.local/bin (user scope, default state): each link
    repair spam check makes is reported, then made by --fix --yes, and nothing
    else changes; occupied names and an unusable directory are notes."""
    d = Doctor(c, "links")
    bindir = d.home / ".local/bin"
    record = d.profile("default", mine=True) / "links.json"
    d.install("dlalpha", mine=True)
    d.install("dlbeta", mine=True)
    d.install("dlgamma", mine=True)
    d.install("dldelta", mine=True)
    clean = d.snap(d.home)
    (bindir / "dlalpha").unlink()                             # add
    (bindir / "dlbeta").unlink()
    (bindir / "dlbeta").write_text("the user's own")          # release (replaced)
    rec = json.loads(record.read_text())
    rec["links"].remove("dlgamma")                            # adopt
    record.write_text(json.dumps(rec, separators=(",", ":")))
    before = d.snap(d.home)
    report, err = d.doctor(status=1, mine=True)
    fixes = sorted(p["fix"] for p in problems(report, area="links"))
    assert fixes == ["add dlalpha", "adopt dlgamma", "release dlbeta (drop it from links.json)"], report
    assert all(p["name"] == "default" for p in problems(report, area="links"))
    assert any(f"{bindir}/dlbeta" in n for n in report["notes"]), report  # released and occupied
    assert d.snap(d.home) == before
    report, _ = d.doctor("--fix", "--yes", mine=True)
    assert report["ok"] and all(p["fixed"] for p in report["problems"]), report
    assert os.readlink(bindir / "dlalpha") == f"{d.profile('default', mine=True)}/current/tree/bin/dlalpha"
    assert (bindir / "dlbeta").read_text() == "the user's own"
    assert json.loads(record.read_text())["links"] == ["dlalpha", "dldelta", "dlgamma"]
    report, _ = d.doctor(mine=True)
    assert report["ok"] and any(f"{bindir}/dlbeta" in n for n in report["notes"]), report
    (bindir / "dlbeta").unlink()
    assert d.doctor("--fix", "--yes", mine=True)[0]["ok"] and d.snap(d.home) == clean
    # A damaged links.json is rebuilt; a lost one adopts every link.
    record.write_text("{")
    report, _ = d.doctor(status=1, mine=True)
    assert [p["fix"] for p in report["problems"]] == ["rebuild links.json (malformed link record)", "adopt dlalpha",
                                                      "adopt dlbeta", "adopt dldelta", "adopt dlgamma"], report
    d.doctor("--fix", "--yes", mine=True)
    assert d.snap(d.home) == clean
    record.unlink()
    report, _ = d.doctor("--fix", "--yes", mine=True)
    assert len(report["problems"]) == 4 and d.snap(d.home) == clean, report
    # An unusable ~/.local/bin (a symbolic link elsewhere) is a note; nothing is
    # created or removed through it.
    elsewhere = d.base / "elsewhere"
    elsewhere.mkdir(mode=0o700)
    shutil.rmtree(bindir)
    bindir.symlink_to(elsewhere)
    report, _ = d.doctor("--fix", "--yes", mine=True)
    assert report["ok"] and any("cannot hold spam's links" in n for n in report["notes"]), report
    assert list(elsewhere.iterdir()) == []
    # Links of a dirty default profile are not checked (as by check).
    bindir.unlink()
    bindir.mkdir(mode=0o700)
    (d.profile("default", mine=True) / "current/tree/stray").write_text("x")
    report, _ = d.doctor("--fix", "--yes", status=1, mine=True)
    assert not problems(report, area="links") and any("was not checked" in n for n in report["notes"]), report
    assert list(bindir.iterdir()) == []


def hostile_pointer_links(c):
    """Review of PR #170, P2-1: a default profile whose current.next is not one
    SPAM writes is not clean (spam check refuses it), so doctor --fix --yes must
    not repair its ~/.local/bin either: it says the links were not checked."""
    d = Doctor(c, "hostile-links")
    d.install("dhalpha", mine=True)
    d.install("dhbeta", mine=True)
    bindir = d.home / ".local/bin"
    (bindir / "dhalpha").unlink()
    default = d.profile("default", mine=True)
    for make in (lambda p: p.symlink_to("generations/not-a-generation"), lambda p: p.mkdir(),
                 lambda p: p.write_text("not a link")):
        make(default / "current.next")
        before = d.snap(d.home)
        assert d.error("check", mine=True)["code"] in ("invalid", "io")
        report, _ = d.doctor("--fix", "--yes", status=1, mine=True)
        assert not problems(report, area="links"), report
        assert any("was not checked" in n for n in report["notes"]), report
        assert one(report, name="default")["fix"] is None, report
        assert d.snap(d.home) == before and not (bindir / "dhalpha").exists()
        target = default / "current.next"
        target.rmdir() if target.is_dir() and not target.is_symlink() else target.unlink()


def leftovers(c):
    """`.tmp-` files of interrupted writes in repositories/ and cache/ are removed
    by --fix --yes; one that is not a plain file of the owner, an unmanaged entry
    and a cached archive that does not match its name are reported and left."""
    d = Doctor(c, "leftovers")
    d.install("dfalpha")
    repos, cache = d.state / "repositories", d.state / "cache"
    repos.mkdir(mode=d.dir_mode)
    cache.mkdir(mode=d.dir_mode)
    clean = d.snap()
    for directory in (repos, cache):
        (directory / (".tmp-" + "1" * 32)).write_text("partial")
        (directory / (".tmp-" + "2" * 32)).write_text("partial")
    before = d.snap()
    report, err = d.doctor(status=1)
    assert [(p["area"], p["code"]) for p in report["problems"]] == [("repositories", "interrupted")] * 2 + [("cache", "interrupted")] * 2, report
    assert d.snap() == before
    report, _ = d.doctor("--fix", "--yes")
    assert report["ok"] and len(report["problems"]) == 4 and d.snap() == clean, report
    # Hostile leftovers: a link out of the state, a directory; plus foreign files.
    target = d.base / "victim"
    target.write_text("victim")
    (repos / (".tmp-" + "3" * 32)).symlink_to(target)
    (cache / (".tmp-" + "4" * 32)).mkdir()
    before = d.snap()
    report, _ = d.doctor("--fix", "--yes", status=1)
    assert [(p["area"], p["code"], p["fix"]) for p in report["problems"]] == [
        ("repositories", "modified", None), ("cache", "modified", None)], report
    assert d.snap() == before and target.read_text() == "victim"
    (repos / (".tmp-" + "3" * 32)).unlink()
    (cache / (".tmp-" + "4" * 32)).rmdir()
    (repos / "unmanaged").write_text("x")
    bad = cache / (("ab" * 32) + ".slpkg")
    bad.write_text("not this digest")
    bad.chmod(d.file_mode)
    (cache / (".tmp-" + "5" * 32)).write_text("partial")
    before = d.snap()
    report, _ = d.doctor("--fix", "--yes", status=1)
    # A directory with another problem gets no repair, not even its leftovers.
    assert [(p["area"], p["code"]) for p in report["problems"]] == [("repositories", "modified"), ("cache", "modified")], report
    assert d.snap() == before


def reader_leftovers(c):
    """An ordinary user's read-only doctor of the system scope cannot tell a
    `.tmp-` file of an interrupted write from one root is writing right now
    (it takes no lock): the message says both and the remedy is root's."""
    if not c["ROOT"]:
        print("spam-doctor: SKIP when not root: a read-only doctor of a root-owned system state",
              flush=True)
        return
    d = Doctor(c, "reader")
    d.install("dralpha")
    cache = d.state / "cache"
    cache.mkdir(mode=0o755)
    leftover = cache / (".tmp-" + "6" * 32)
    leftover.write_text("partial")
    leftover.chmod(0o644)

    def drop():
        os.setgroups([])
        os.setgid(1000)
        os.setuid(1000)

    opened = (c["scratch"], d.base)
    for path in opened:
        path.chmod(0o755)
    try:
        probe = subprocess.run([sys.executable, "-c", f"import os; os.listdir({str(cache)!r})"],
                               preexec_fn=drop, capture_output=True)
        if probe.returncode != 0:
            print("spam-doctor: SKIP: uid 1000 cannot reach the scratch directory", flush=True)
            return
        before = d.snap()
        r = c["invoke"](["doctor", "--system", "--json", "--root", d.state], status=1, add_root=False,
                        environment=d.env, setup=drop)
        report = json.loads(r.stdout)
        assert report["read_only"], report
        p = one(report, area="cache")
        assert p["code"] == "interrupted" and "root's running operation" in p["message"], p
        assert p["remedy"] == "run spam doctor --fix --yes as root" and not p["fixed"], p
        assert d.snap() == before
    finally:
        for path in opened:
            path.chmod(0o700)


def distinct_errors(c):
    """Two different problems whose errors read the same (a profile that is a
    symbolic link, a cache directory that is one) are both reported."""
    d = Doctor(c, "distinct")
    d.install("dyalpha")
    d.val("profile", "create", "work")
    (d.state / "profiles/alias").symlink_to("work")
    outside = d.base / "elsewhere"
    outside.mkdir(mode=d.dir_mode)
    (d.state / "cache").symlink_to(outside)
    report, _ = d.doctor(status=1)
    one(report, area="profile", name="alias")
    one(report, area="cache")
    assert report["remaining"] == 2, report


def paths(c):
    """A finding of doctor's own names the entry it is about, even when the
    error underneath (a readlink, an open) carries no path."""
    d = Doctor(c, "paths")
    d.install("dxalpha")
    d.val("profile", "create", "work")
    d.install("dxbeta", profile="work")
    work = d.profile("work")
    (work / "current.next").mkdir()
    (d.state / "profiles/alias").symlink_to("work")
    outside = d.base / "elsewhere"
    outside.mkdir(mode=d.dir_mode)
    (d.state / "cache").symlink_to(outside)
    before = d.snap()
    report, _ = d.doctor("--fix", "--yes", status=1)
    for match, path in [({"name": "work"}, work / "current.next"),
                        ({"name": "alias"}, d.state / "profiles/alias"),
                        ({"area": "cache"}, d.state / "cache")]:
        p = one(report, **match)
        assert str(path) in p["message"] and p["fix"] is None, (path, p)
    assert d.snap() == before


def hostile_names(c):
    """A name with a line break in the state never starts a line of doctor's
    human report: a forged verdict, repair or note stays inside its own line."""
    d = Doctor(c, "names")
    d.install("dnalpha")
    repos = d.state / "repositories"
    repos.mkdir(mode=d.dir_mode)
    (d.state / "profiles" / "x\ndoctor: PASS").mkdir()
    (d.state / "profiles" / ".create-x\nnote: forged").mkdir()
    (repos / "z\nfixed: everything").write_text("x")
    for extra in ([], ["--fix", "--yes"]):
        r = c["invoke"](["doctor", *extra, "--root", d.state], status=1, add_root=False, environment=d.env)
        lines = r.stdout.decode().split("\n")
        for forged in ("doctor: PASS", "note: forged", "fixed: everything"):
            assert not any(line.startswith(forged) for line in lines), (forged, r.stdout)
        assert lines[-2].startswith("doctor: ") and "problem(s)" in lines[-2], r.stdout


def repositories(c):
    """Repository availability from the stored state (no fetch): a failed last
    update and a damaged state, each once, with what the user should run."""
    suite = run_path(str(c["root"] / "scripts/tests/spam-repo-test.py"))
    Suite = suite["Suite"]
    d = Doctor(c, "repos")
    s = Suite.__new__(Suite)
    s.c, s.base, s.counter = c, d.base, 0
    s.fixture = c["build"] / "bin/spam-repo-fixture"
    s.seeds = subprocess.run([s.fixture, "keys"], capture_output=True, timeout=30, check=True).stdout.decode().split()
    s.publisher = c["key"].read_bytes().hex()
    s.payload = (c["build"] / "bin/slophello").read_bytes()
    directory, digest, _ = suite["standard"](s, "main")
    other, other_digest, _ = suite["standard"](s, "other")
    suite["add"](s, d.state, "main", directory, digest)
    suite["add"](s, d.state, "other", other, other_digest)
    d.val("install", "hello")
    report, _ = d.doctor()
    assert report["ok"] and report["repositories"] == ["main", "other"], report
    # A damaged stored CA file is told apart from a damaged trusted state:
    # the remedy names repo set-ca, not a fresh re-add.
    lst_path = d.state / "repositories/list.json"
    original_list = lst_path.read_text()
    lst = json.loads(original_list)
    entry = lst["repositories"][1]
    assert entry["name"] == "other", entry
    ca_name = "c-" + "2" * 32
    ca_file = d.state / "repositories" / (ca_name + ".pem")
    ca_bytes = b"-----BEGIN CERTIFICATE-----\ntest\n-----END CERTIFICATE-----\n"
    ca_file.write_bytes(ca_bytes)
    ca_file.chmod(d.file_mode)
    entry.update(url="https://example.test/r", mirrors=[],
                 ca={"file": ca_name, "sha256": hashlib.sha256(ca_bytes).hexdigest()})
    lst_path.write_text(json.dumps(lst, separators=(",", ":")))
    report, _ = d.doctor()
    assert report["ok"] and report["repositories"] == ["main", "other"], report
    rewrite(ca_file, lambda b: b[:-1] + b"X")
    before = d.snap()
    report, err = d.doctor("--fix", "--yes", status=1)
    ca = one(report, area="repository", name="other")
    assert ca["code"] == "state" and "spam repo set-ca other FILE" in ca["message"], ca
    assert ca["remedy"].startswith("spam repo set-ca other FILE") and "--ca FILE" in ca["remedy"], ca
    assert len(report["problems"]) == 1 and d.snap() == before, report
    ca_file.write_bytes(ca_bytes)
    metadata = d.state / "repositories" / (entry["state"] + ".json")
    saved = metadata.read_bytes()
    metadata.write_bytes(saved + b" ")
    report, _ = d.doctor(status=1)
    broken = one(report, area="repository", name="other")
    assert "--ca FILE" in broken["message"] and "--ca FILE" in broken["remedy"], broken
    assert "rollback protection" in broken["message"] and "set-ca" not in broken["remedy"], broken
    metadata.write_bytes(saved)
    ca_file.unlink()
    lst_path.write_text(original_list)
    # A failed update makes "main" unavailable.
    (directory / "repository.json").rename(directory / "repository.away")
    d.spam("repo", "update", "main", status=1)
    (directory / "repository.away").rename(directory / "repository.json")
    # A damaged state makes "other" damaged.
    lst = json.loads((d.state / "repositories/list.json").read_text())
    state_file = d.state / "repositories" / (lst["repositories"][1]["state"] + ".json")
    rewrite(state_file, lambda b: b + b" ")
    before = d.snap()
    report, err = d.doctor("--fix", "--yes", status=1)
    main = one(report, area="repository", name="main")
    assert main["remedy"].startswith("spam repo update main") and main["fix"] is None, main
    other_p = one(report, area="repository", name="other")
    assert other_p["code"] == "state" and other_p["remedy"].startswith("spam repo remove other"), other_p
    assert "--ca FILE" not in other_p["remedy"] and "--ca FILE" not in other_p["message"], other_p
    assert len(report["problems"]) == 2, report  # the damaged state is not reported twice
    assert d.snap() == before, "doctor fetched or changed repository state"
    # A retained state that cannot be used fails the repository check.
    d.spam("repo", "remove", "other")
    d.spam("repo", "update", "main")
    d.spam("repo", "add", "other", other, "--root-sha256", other_digest)
    d.spam("repo", "remove", "other")
    lst = json.loads((d.state / "repositories/list.json").read_text())
    retained = d.state / "repositories" / (lst["retained"][0]["state"] + ".json")
    rewrite(retained, lambda b: b"{}")
    report, _ = d.doctor(status=1)
    p = one(report, area="repositories")
    assert p["code"] == "invalid" and "retained" in p["message"], report


def busy(c):
    """doctor takes the scope lock (busy while another spam holds it), and an
    install waits for nobody: doctor holding the lock makes it busy."""
    d = Doctor(c, "busy")
    d.install("dbalpha")
    proc = held(c, ["install", c["package"]("dbbeta"), "--key", c["key"], "--json", "--root", d.state],
                "locked", d.env)
    try:
        assert d.error("doctor")["code"] == "busy"
        assert d.error("doctor", "--fix", "--yes")["code"] == "busy"
    finally:
        out, err = proc.communicate(b"x", timeout=30)
    assert proc.returncode == 0, err
    proc = held(c, ["doctor", "--fix", "--yes", "--json", "--root", d.state], "locked", d.env)
    try:
        assert d.error("install", c["package"]("dbgamma"), "--key", c["key"])["code"] == "busy"
    finally:
        proc.communicate(b"x", timeout=30)
    assert proc.returncode == 0


def matrix(c):
    """Error and SIGKILL at every checkpoint of a --fix run that makes every kind
    of repair; the next doctor --fix --yes must finish them all."""
    d = Doctor(c, "matrix")
    state = d.home / ".local/share/spam"
    d.install("dmalpha", mine=True)
    d.install("dmbeta", mine=True)
    d.val("profile", "create", "work", mine=True)
    d.val("install", c["package"]("dmgamma"), "--key", c["key"], "--profile", "work", mine=True)
    for name in ("repositories", "cache"):
        (state / name).mkdir(mode=0o700)  # the user scope, also as uid 0 (--user)
    expected_after = None
    backup = d.base / "backup"

    def damage():
        (d.home / ".local/bin/dmalpha").unlink()
        pointer(state / "profiles/work")
        pointer(state / "profiles/default")
        (state / "repositories" / (".tmp-" + "6" * 32)).write_text("partial")
        (state / "cache" / (".tmp-" + "7" * 32)).write_text("partial")

    expected = d.snap(d.home)
    damage()
    shutil.copytree(d.home, backup, symlinks=True)

    def restore():
        shutil.rmtree(d.home)
        shutil.copytree(backup, d.home, symlinks=True)

    fault = c["fault"]
    r = d.spam("doctor", "--fix", "--yes", executable=fault, mine=True)
    steps = [line.split()[2] for line in r.stderr.decode().splitlines() if line.startswith("fault-step: ")]
    assert steps == ["locked", "pointer-removed", "links-intent", "links-removed", "links-added",
                     "links-recorded", "pointer-removed", "leftover-removed", "leftover-removed"], steps
    assert d.snap(d.home) == expected
    expected_after = expected
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            restore()
            injected = dict(d.env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            d.spam("doctor", "--fix", "--yes", executable=fault, environment=injected,
                   status=-9 if killed else 1, mine=True)
            report, _ = d.doctor("--fix", "--yes", mine=True)
            assert report["ok"], (number, killed, report)
            assert d.snap(d.home) == expected_after, (number, killed)
            assert d.val("check", mine=True)["ok"]
    c["matrix"].append(f"doctor --fix: {len(steps)} checkpoints, error and SIGKILL at each")


SHELL_SCRIPT = """import json, os, sys
fds = {}
for fd in os.listdir("/proc/self/fd"):
    try:
        fds[fd] = os.readlink("/proc/self/fd/" + fd)
    except OSError:
        pass
with open(os.environ["DOCTOR_SHELL_OUT"], "w") as f:
    json.dump({"argv": sys.argv, "env": dict(os.environ), "fds": fds}, f)
sys.exit(int(os.environ.get("DOCTOR_SHELL_STATUS", "0")))
"""


def env_shell(c):
    """spam env shell NAME through the real exec of a test SHELL."""
    d = Doctor(c, "env")
    script = d.base / "shell.py"
    script.write_text(f"#!{sys.executable}\n" + SHELL_SCRIPT)
    script.chmod(0o755)
    seen = d.base / "seen.json"
    d.install("dealpha")
    d.val("profile", "create", "work")
    d.install("debeta", profile="work")
    d.val("profile", "create", "idle")
    bin_dir = f"{d.state}/profiles/work/current/tree/bin"
    base = dict(d.env, SHELL=str(script), DOCTOR_SHELL_OUT=str(seen), PATH="/usr/bin:/bin",
                DOCTOR_KEEP="kept value")

    def shell(*args, status=0, environment=None, executable=None):
        if seen.exists():
            seen.unlink()
        kw = {"executable": executable} if executable else {}
        r = c["invoke"](["env", "shell", *args, "--root", d.state], status=status, add_root=False,
                        environment=environment or base, **kw)
        return r, (json.loads(seen.read_text()) if seen.exists() else None)

    r, got = shell("work")
    assert got["argv"] == [str(script)], got
    # The shell inherits no descriptor of spam's: nothing in the state, not the lock.
    state = os.path.realpath(d.state)
    leaked = {fd: path for fd, path in got["fds"].items()
              if path == state or path.startswith(state + "/")}
    assert not leaked, got["fds"]
    expected = dict(base, PATH=f"{bin_dir}:/usr/bin:/bin", SPAM_ENV="work")
    assert {k: got["env"].get(k) for k in expected} == expected, got["env"]
    # Nothing else is added (Python itself may set LC_CTYPE, PEP 538).
    assert set(got["env"]) - set(expected) <= {"LC_CTYPE"}, got["env"]
    assert b"profile work" in r.stderr and r.stdout == b"", r
    # The shell's exit status is the command's.
    r, got = shell("work", status=7, environment=dict(base, DOCTOR_SHELL_STATUS="7"))
    assert got is not None
    # No PATH: the profile's directory, then the shell's default /bin:/usr/bin.
    without = {k: v for k, v in base.items() if k != "PATH"}
    r, got = shell("work", environment=without)
    assert got["env"]["PATH"] == f"{bin_dir}:/bin:/usr/bin", got
    # The dry run shows the same and runs nothing.
    r, got = shell("work", "--dry-run", "--json")
    assert got is None and json.loads(r.stdout) == {
        "ok": True, "dry_run": True, "profile": "work", "scope": "system" if c["ROOT"] else "user",
        "shell": str(script), "argv": [str(script)], "path": bin_dir,
        "environment": {"PATH": f"{bin_dir}:/usr/bin:/bin", "SPAM_ENV": "work"}}, r.stdout
    r, got = shell("work", "--dry-run")
    assert got is None and r.stdout.decode().startswith(f"would start {script} with PATH={bin_dir}:")
    # Refusals: nothing is executed.
    for args, environment, code in [
        (["work"], dict(base, SPAM_ENV="other"), "invalid"),         # nesting
        (["default"], base, "invalid"),
        (["missing"], base, "not-found"),
        (["idle"], base, "not-found"),                                # no active generation
        (["work"], dict(base, SHELL="relative/sh"), "invalid"),
        (["work"], dict(base, SHELL="/bin/sh\x1b[2J"), "invalid"),
    ]:
        r, got = shell(*args, "--dry-run", "--json", status=1, environment=environment)
        assert got is None and json.loads(r.stderr)["error"]["code"] == code, (args, r.stderr)
        r, got = shell(*args, status=1, environment=environment)
        assert got is None, args
    # SHELL unset: /bin/slopsh (shown by the dry run).
    r, _ = shell("work", "--dry-run", "--json", environment={k: v for k, v in base.items() if k != "SHELL"})
    assert json.loads(r.stdout)["shell"] == "/bin/slopsh"
    # A shell that cannot be started: the error names it and says where it came
    # from (SHELL, or the default when SHELL is unset).
    plain_file = d.base / "not-executable"
    plain_file.write_text("x")
    plain_file.chmod(0o644)
    cases = [(dict(base, SHELL="/no/such/shell"), "/no/such/shell", "SHELL")]
    cases.append((dict(base, SHELL=str(plain_file)), str(plain_file), "SHELL"))
    if not os.path.exists("/bin/slopsh"):
        cases.append(({k: v for k, v in base.items() if k != "SHELL"}, "/bin/slopsh", "default"))
    for environment, program, source in cases:
        r, got = shell("work", status=1, environment=environment)
        assert got is None, r
        message = r.stderr.decode()
        assert f"cannot start {program}" in message and source in message, message
    # A damaged profile is never put on PATH.
    stray = d.state / "profiles/work/current/tree/stray"
    stray.write_text("x")
    r, got = shell("work", status=1)
    assert got is None and b"modified" in r.stderr, r.stderr
    stray.unlink()
    # Nor is a profile whose current.next is not a pointer spam writes (spam
    # check refuses it); a dry run says the same.
    work = d.state / "profiles/work"
    for make in (lambda p: p.symlink_to("generations/not-a-generation"), lambda p: p.mkdir(),
                 lambda p: p.write_text("not a link")):
        make(work / "current.next")
        r, got = shell("work", "--dry-run", "--json", status=1)
        assert got is None and json.loads(r.stderr)["error"]["code"] in ("invalid", "io"), r.stderr
        r, got = shell("work", status=1)
        assert got is None, r.stderr
        target = work / "current.next"
        target.rmdir() if target.is_dir() and not target.is_symlink() else target.unlink()
    # A pending pointer of an interrupted operation does not change what is active.
    pointer(work)
    r, got = shell("work")
    assert got["env"]["SPAM_ENV"] == "work", got
    (work / "current.next").unlink()
    # A state path PATH would split is refused.
    colon = d.base / "co:lon"
    r = c["invoke"](["env", "shell", "work", "--root", colon], status=1, add_root=False, environment=base)
    assert b"cannot be put on PATH" in r.stderr, r.stderr
    # An injected failure at the exec checkpoint runs nothing.
    r, got = shell("work", status=1, executable=c["fault"], environment=dict(base, SPAM_TEST_STEP="1"))
    assert got is None and b"fault-step: 1 exec" in r.stderr, r.stderr


def other_parts(c):
    """Stage 8 #12: the files the other parts write are not damage. History
    records (previous.json, part 1) in every generation, a rollback and a clean,
    a lockfile (part 3), and a user configuration file (part 4, D-132) outside
    the state: doctor reports nothing and --fix --yes changes nothing."""
    d = Doctor(c, "other-parts")
    d.install("dpone")
    d.install("dptwo")
    d.val("lock")
    assert d.val("rollback")["changed"]
    d.val("clean", "--yes")
    d.val("export", d.base / "exported")
    assert (d.profile("default") / "lock.json").is_file()
    generations = list((d.profile("default") / "generations").iterdir())
    assert generations and all((g / "previous.json").is_file() for g in generations), generations
    before = d.snap()
    for extra in [(), ("--fix", "--yes")]:
        report, _ = d.doctor(*extra)
        assert report["ok"] and report["problems"] == [] and report["notes"] == [], (extra, report)
        assert report["profiles"] == [{"name": "default", "packages": 1}], report
        assert d.snap() == before, extra
    # The user scope with a configuration file and its own state.
    d.val("config", "set", "download.idle_timeout_ms", "3000", mine=True)
    d.install("dpone", mine=True)
    before = d.snap()
    for extra in [(), ("--fix", "--yes")]:
        report, _ = d.doctor(*extra, mine=True)
        assert report["ok"] and report["problems"] == [], (extra, report)
        assert d.snap() == before, extra


def test(c):
    usage(c)
    clean(c)
    other_parts(c)
    pending_pointers(c)
    damaged_profiles(c)
    store_object(c)
    links(c)
    hostile_pointer_links(c)
    leftovers(c)
    reader_leftovers(c)
    hostile_names(c)
    distinct_errors(c)
    paths(c)
    repositories(c)
    busy(c)
    matrix(c)
    env_shell(c)
