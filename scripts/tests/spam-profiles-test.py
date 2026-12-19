"""Stage 8 #8 integration (D-093), invoked only by the BUILD-confined spam-core runner.
Scopes, named profiles, the per-profile layout, the old layout refusal, profile
create/list/remove, independence of profiles (criterion 6), the scope lock,
~/.local/bin links and fault matrices. Every path is under BUILD/test/spam-core;
HOME always points there, never at the real home or /var/lib/spam.
"""
import fcntl
import hashlib
import json
import os
import shutil
import subprocess


def held(c, args, label, environment=None):
    """Start the fault CLI with `args` and hold it at the first checkpoint `label`.
    Returns the process; release it with release()."""
    command = [str(c["fault"]), *map(str, args)]
    proc = subprocess.Popen(command, cwd=c["scratch"], env=dict(environment or c["env"], SPAM_TEST_HOLD=label),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    seen = []
    while True:
        line = proc.stderr.readline()
        assert line, (command, seen, proc.wait(timeout=30))
        seen.append(line)
        if line.strip() == f"fault-hold: {label}".encode():
            return proc


def release(proc):
    out, err = proc.communicate(b"x", timeout=30)
    return proc.returncode, out, err


def concurrent_profile_remove(c):
    """PR #110 review (ZBager, P2): `profile remove` of a profile that looks empty
    must not retire it after another process installed into it. The remover is
    held right after its emptiness check; a second spam installs into the
    profile; then the remover resumes without --yes. Either the install is
    refused while the remover holds the scope lock, or the remover refuses: a
    profile with packages is never retired without --yes."""
    invoke, package, key = c["invoke"], c["package"], c["key"]
    state = c["scratch"] / "profiles-race"

    def at(*args, status=0):
        return invoke([*args, "--json", "--root", state], status=status, add_root=False)
    at("profile", "create", "race")
    remover = held(c, ["profile", "remove", "race", "--json", "--root", state], "checked")
    try:
        installed = invoke(["install", package("racer"), "--key", key, "--profile", "race", "--json",
                            "--root", state], status=None, add_root=False)
    finally:
        status, out, err = release(remover)
    retired = [p for p in (state / "profiles").iterdir() if p.name.startswith(".removed-race-")]
    populated = [p for p in retired if (p / "current").is_symlink()]
    assert not populated, ("a profile with packages was retired without --yes",
                           installed.returncode, installed.stderr, status, err)
    assert installed.returncode == 1 and json.loads(installed.stderr)["error"]["code"] == "busy", installed
    assert status == 0 and len(retired) == 1, (status, err)
    # And the other order: the installer holds the lock, the remover is busy.
    at("profile", "create", "race")
    installer = held(c, ["install", package("racer"), "--key", key, "--profile", "race", "--json",
                         "--root", state], "locked")
    try:
        r = at("profile", "remove", "race", status=1)
        assert json.loads(r.stderr)["error"]["code"] == "busy", r.stderr
    finally:
        status, out, err = release(installer)
    assert status == 0, err
    r = at("profile", "remove", "race", status=1)
    assert json.loads(r.stderr)["error"]["code"] == "confirm", r.stderr
    at("profile", "remove", "race", "--yes")


class Home:
    """A fresh HOME-based default user state with ~/.local/bin (as uid 0 through
    --user, D-093 answer J). Every path is under BUILD/test/spam-core."""

    def __init__(self, c, label):
        self.c = c
        self.home = c["scratch"] / f"home-{label}"
        self.home.mkdir(mode=0o700)
        self.env = dict(c["env"], HOME=str(self.home))
        self.bindir = self.home / ".local/bin"
        self.state = self.home / ".local/share/spam"
        self.default = self.state / "profiles/default"
        self.user = ["--user"] if c["ROOT"] else []

    def run(self, *args, status=0, json_output=True, executable=None):
        kw = {"executable": executable} if executable else {}
        return self.c["invoke"]([*args, *self.user, *(["--json"] if json_output else [])], status=status,
                                environment=self.env, add_root=False, **kw)

    def val(self, *args, **kw):
        return json.loads(self.run(*args, **kw).stdout)

    def error(self, *args):
        return json.loads(self.run(*args, status=1).stderr)["error"]

    def install(self, archive, **kw):
        return self.val("install", archive, "--key", self.c["key"], **kw)

    def links(self):
        if not self.bindir.is_dir():
            return {}
        return {p.name: (os.readlink(p) if p.is_symlink() else ("file", p.read_bytes()))
                for p in sorted(self.bindir.iterdir())}

    def ours(self, name):
        return f"{self.default}/current/tree/bin/{name}"

    def record(self):
        path = self.default / "links.json"
        return json.loads(path.read_text()) if path.exists() else None

    def snapshot(self):
        return self.c["snapshot"](self.home)

    def entry(self, action, name, reason=None):
        e = {"action": action, "name": name, "path": f"{self.bindir}/{name}"}
        if reason:
            e["reason"] = reason
        return e


def first_install_refusal(c):
    """Item 4: a first install refused for a foreign ~/.local/bin entry creates
    no state at all (the owner's rule: refused before anything changes)."""
    h = Home(c, "first-refusal")
    h.bindir.mkdir(parents=True, mode=0o700)
    (h.bindir / "firstfoo").write_text("the user's own program")
    before = h.snapshot()
    e = h.error("install", c["package"]("firstfoo"), "--key", c["key"])
    assert e["code"] == "conflict" and f"{h.bindir}/firstfoo" in e["message"], e
    assert not (h.home / ".local/share").exists(), "a refused first install created state"
    assert h.snapshot() == before
    # A named profile that does not exist is refused before anything too.
    e = h.error("install", c["package"]("firstbar"), "--key", c["key"], "--profile", "work")
    assert e["code"] == "not-found" and h.snapshot() == before, e


def released_links(c):
    """Owner answer (a): a link SPAM created that the user replaced or changed
    is released (forgotten, left alone) and every operation continues; plans and
    check say so. A free name is linked again; an occupied one refuses only an
    operation that newly wants it (decision 4)."""
    h, package, key = Home(c, "released"), c["package"], c["key"]
    h.install(package("relalpha"))
    h.install(package("reldelta"))
    h.install(package("relgamma"))
    (h.bindir / "reldelta").unlink()
    (h.bindir / "reldelta").write_text("replaced by the user")
    r = h.val("mark-dependency", "relalpha")
    assert r["changed"] and h.entry("release", "reldelta", "replaced") in r["plan"], r
    assert h.record() == {"directory": str(h.bindir), "format": 1,
                          "links": ["relalpha", "relgamma"], "pending": []}, h.record()
    assert (h.bindir / "reldelta").read_text() == "replaced by the user"
    checked = h.val("check")
    assert checked["ok"] and checked["released"] == [] and checked["repaired"] == []
    assert checked["occupied"] == [f"{h.bindir}/reldelta"], checked
    out = h.run("check", json_output=False).stdout.decode()
    assert out.startswith("check: PASS\n") and f"{h.bindir}/reldelta" in out, out
    # The human plan names the release and its reason.
    (h.bindir / "relgamma").unlink()
    (h.bindir / "relgamma").symlink_to(c["scratch"] / "elsewhere")
    out = h.run("mark-explicit", "relalpha", json_output=False).stdout.decode()
    assert '"action":"release"' in out and '"name":"relgamma"' in out and '"reason":"replaced"' in out, out
    assert os.readlink(h.bindir / "relgamma") == str(c["scratch"] / "elsewhere")
    # Removing the package leaves the user's entry alone.
    h.val("remove", "reldelta")
    assert (h.bindir / "reldelta").read_text() == "replaced by the user"
    # Installing it again newly wants the occupied name: that install is refused.
    before = h.snapshot()
    e = h.error("install", package("reldelta", "2.0.0"), "--key", key)
    assert e["code"] == "conflict" and f"{h.bindir}/reldelta" in e["message"], e
    assert h.snapshot() == before
    # Free again: the next operation that wants the name links it.
    (h.bindir / "reldelta").unlink()
    h.install(package("reldelta", "2.0.0"))
    assert h.links()["reldelta"] == h.ours("reldelta")
    # check itself releases a replaced link and repairs nothing else.
    (h.bindir / "reldelta").unlink()
    (h.bindir / "reldelta").symlink_to("/elsewhere")
    checked = h.val("check")
    assert checked["ok"] and checked["released"] == [
        {"name": "reldelta", "path": f"{h.bindir}/reldelta", "reason": "replaced"}], checked
    assert os.readlink(h.bindir / "reldelta") == "/elsewhere" and "reldelta" not in h.record()["links"]
    # The user removes their entry: check links the name again.
    (h.bindir / "reldelta").unlink()
    assert h.val("check")["repaired"] == ["add reldelta"]
    assert h.links()["reldelta"] == h.ours("reldelta")


def adopted_links(c):
    """Owner answer (b) and item 8: a lost, truncated or hand-edited links.json.
    check adopts exactly SPAM's links (owned by the caller, a symlink whose text
    is byte for byte what SPAM creates, for a name the active generation
    provides) and nothing else; a mutation adopts such a link for a name it wants."""
    h, package, key = Home(c, "adopt"), c["package"], c["key"]
    h.install(package("adalpha"))
    h.install(package("adbeta"))
    record = h.default / "links.json"
    full = {"directory": str(h.bindir), "format": 1, "links": ["adalpha", "adbeta"], "pending": []}
    assert h.record() == full
    # Missing: treated as empty; check adopts both links.
    record.unlink()
    checked = h.val("check")
    assert checked["ok"] and checked["repaired"] == ["adopt adalpha", "adopt adbeta"], checked
    assert h.record() == full
    # Not adopted: SPAM's text for a name the generation does not provide, or
    # another text for a name it does.
    (h.bindir / "adextra").symlink_to(h.ours("adextra"))
    (h.bindir / "adbeta").unlink()
    (h.bindir / "adbeta").symlink_to(h.ours("adbeta") + "x")
    record.unlink()
    checked = h.val("check")
    assert checked["repaired"] == ["adopt adalpha"] and checked["occupied"] == [f"{h.bindir}/adbeta"], checked
    assert h.record()["links"] == ["adalpha"]
    assert os.readlink(h.bindir / "adextra") == h.ours("adextra")
    (h.bindir / "adextra").unlink()
    (h.bindir / "adbeta").unlink()
    assert h.val("check")["repaired"] == ["add adbeta"] and h.record() == full
    if c["ROOT"]:
        # Owned by another user: never adopted.
        record.unlink()
        os.lchown(h.bindir / "adbeta", 1, 1)
        checked = h.val("check")
        assert checked["repaired"] == ["adopt adalpha"] and checked["occupied"] == [f"{h.bindir}/adbeta"], checked
        (h.bindir / "adbeta").unlink()
        h.val("check")
        assert h.record() == full
    # Truncated or unsorted: mutations are refused and point at check, which rebuilds it.
    for damaged in [record.read_bytes()[:10],
                    json.dumps(dict(full, links=["adbeta", "adalpha"])).encode()]:
        record.write_bytes(damaged)
        before = h.snapshot()
        e = h.error("mark-dependency", "adalpha")
        assert e["code"] == "invalid" and "links.json" in e["message"] and "spam check" in e["message"], e
        assert h.snapshot() == before
        checked = h.val("check")
        assert checked["ok"] and checked["repaired"][0].startswith("rebuild links.json"), checked
        assert checked["repaired"][1:] == ["adopt adalpha", "adopt adbeta"] and h.record() == full, checked
    # Hand-edited to claim the user's own file: it is released, never touched.
    (h.bindir / "adnotes").write_text("the user's notes")
    record.write_text(json.dumps(dict(full, links=["adalpha", "adbeta", "adnotes"])))
    r = h.val("mark-dependency", "adalpha")
    assert h.entry("release", "adnotes", "replaced") in r["plan"] and h.record() == full, r
    assert (h.bindir / "adnotes").read_text() == "the user's notes"
    # A mutation adopts SPAM's exact link for a name it wants.
    (h.bindir / "adgamma").symlink_to(h.ours("adgamma"))
    r = h.install(package("adgamma"))
    assert h.entry("adopt", "adgamma") in r["plan"] and "adgamma" in h.record()["links"], r
    h.val("remove", "adgamma")
    assert "adgamma" not in h.links()


def unusable_link_directory(c):
    """Owner answer (c) and item 5: a symlinked, group/other-writable or foreign
    ~/.local/bin refuses only operations that would add or remove a link there,
    with a clear message; others proceed and check reports the condition. A
    symlinked ~/.local makes the state itself unusable, with a clear error."""
    h, package, key = Home(c, "unusable"), c["package"], c["key"]
    h.install(package("unalpha"))
    beta = package("unbeta")
    real = h.home / "real-bin"

    def blocked(why):
        before = h.snapshot()
        e = h.error("install", beta, "--key", key)
        assert e["code"] == "invalid" and "~/.local/bin" in e["message"] and why in e["message"], e
        assert h.snapshot() == before
        e = h.error("remove", "unalpha")
        assert e["code"] == "invalid" and why in e["message"], e
        assert h.snapshot() == before
        r = h.val("mark-dependency", "unalpha")
        assert r["changed"] and {"action": "links-skipped", "path": str(h.bindir), "reason": r["plan"][-1]["reason"]} == r["plan"][-1], r
        assert why in r["plan"][-1]["reason"]
        h.val("mark-explicit", "unalpha")
        checked = h.val("check")
        assert checked["ok"] and any(why in w for w in checked["warnings"]), checked
    h.bindir.rename(real)
    h.bindir.symlink_to(real)
    blocked("symbolic link")
    assert os.readlink(real / "unalpha") == h.ours("unalpha")
    h.bindir.unlink()
    real.rename(h.bindir)
    for mode in [0o770, 0o702]:
        h.bindir.chmod(mode)
        blocked("writable by group or others")
        h.bindir.chmod(0o700)
    if c["ROOT"]:
        os.chown(h.bindir, 1, 1)
        blocked("not owned by you")
        os.chown(h.bindir, 0, 0)
    assert h.val("check")["warnings"] == []
    h.install(beta)
    assert h.links()["unbeta"] == h.ours("unbeta")
    # ~/.local itself a symbolic link: the state path is refused with a clear error.
    local = h.home / ".local"
    local.rename(h.home / "real-local")
    local.symlink_to(h.home / "real-local")
    for args in [["list"], ["check"], ["install", package("ungamma"), "--key", key]]:
        e = h.error(*args)
        assert e["code"] == "invalid" and "symbolic link" in e["message"], (args, e)
    local.unlink()
    (h.home / "real-local").rename(local)
    assert h.val("check")["ok"]


def pending_name_matrix(c):
    """Item 2: after an error or SIGKILL at every checkpoint of an install that
    adds a link and of a remove that deletes one, the user creates a file with
    the name the operation links (or unlinks), or with an unrelated name. The
    defined result: every later operation works, the user's file is never
    touched, a never-created name is never reported as SPAM's link, and the
    name is linked again only once it is free."""
    h, package, key = Home(c, "pending"), c["package"], c["key"]
    h.install(package("pbase"))
    zeta = package("pzeta")
    base = c["scratch"] / "pending-base"

    def save():
        shutil.rmtree(base, ignore_errors=True)
        shutil.copytree(h.home, base, symlinks=True)

    def restore():
        shutil.rmtree(h.home)
        shutil.copytree(base, h.home, symlinks=True)

    def steps(args):
        found = [l for l in h.run(*args, executable=c["fault"]).stderr.decode().splitlines()
                 if l.startswith("fault-step:")]
        restore()
        return len(found)

    def installed():
        return "pzeta" in {p["name"] for p in h.val("list")}

    def scenario(args, number, killed, action):
        restore()
        injected = dict(h.env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
        c["invoke"]([*args, *h.user, "--json"], executable=c["fault"], environment=injected,
                    status=-9 if killed else 1, add_root=False)
        target = h.bindir / ("pzeta" if action == "pending" else "unrelated")
        if target.is_symlink() or target.exists():
            target.unlink()
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text("the user's file")
        # Unrelated operations work, check passes, nothing is pending afterwards.
        h.val("protect", "pbase")
        h.val("unprotect", "pbase")
        checked = h.val("check")
        assert checked["ok"], checked
        assert target.read_text() == "the user's file"
        record = h.record()
        assert record.get("pending", []) == [], record
        if action == "pending":
            assert "pzeta" not in record["links"], record
            if args[0] == "install" and not installed():
                e = h.error("install", zeta, "--key", key)
                assert e["code"] == "conflict", e
            elif args[0] == "install":
                assert not h.install(zeta)["changed"]
            elif installed():
                h.val("remove", "pzeta")
        else:
            if args[0] == "install":
                h.install(zeta)
                assert h.links()["pzeta"] == h.ours("pzeta")
            elif installed():
                h.val("remove", "pzeta")
            assert "pzeta" not in h.links() or args[0] == "install"
        assert target.read_text() == "the user's file"
        assert h.val("check")["ok"]
    cases = 0
    for args in [["install", zeta, "--key", key], ["remove", "pzeta"]]:
        save()
        count = steps(args)
        for number in range(1, count + 1):
            for killed in [False, True]:
                for action in ["pending", "unrelated"]:
                    scenario(args, number, killed, action)
                    cases += 1
        restore()
        h.install(zeta)  # the remove matrix starts from an installed pzeta
    c["matrix"].append(f"pending and unrelated user files after every link checkpoint: {cases} cases")
    shutil.rmtree(base)


def linked_bin_shapes(c):
    """PR #110 re-review (ZBager, P2): the executable names come from what a lookup
    of `current/tree/bin/NAME` resolves to in the merged tree, not from literal
    `bin/` manifest paths. The reviewer's shape: `toolpayload` provides
    `sbin/mytool`, `tool-layout` depends on it and provides `bin -> sbin`. Also the
    neighbouring shapes: `bin -> usr/bin`, a chain `bin -> a`, `a -> sbin`, a link to
    a directory inside `bin/` (excluded like a real subdirectory), an entry of
    `bin/` linking to a file elsewhere (linked), and a link that dangles in the
    active tree (not an executable name)."""
    package, key = c["package"], c["key"]

    def fresh(label):
        return Home(c, f"bin-{label}")

    def runs(path):
        r = subprocess.run([path], capture_output=True, timeout=10)
        return r.returncode == 0 and b"Slopinux" in r.stdout

    def clean(h):
        checked = h.val("check")
        assert checked["ok"] and checked["repaired"] == [] and checked["released"] == [] \
            and checked["occupied"] == [] and checked["warnings"] == [], checked

    # The reviewer's reproduction.
    h = fresh("sbin")
    payload = package("toolpayload", path="sbin/mytool")
    layout = package("tool-layout", path="bin", target="sbin", dependency="toolpayload")
    r = h.val("install", layout, "--with", payload, "--key", key)
    assert {"action": "link", "name": "mytool", "path": f"{h.bindir}/mytool"} in r["plan"], r["plan"]
    assert runs(h.default / "current/tree/bin/mytool")
    assert h.links() == {"mytool": h.ours("mytool")}, h.links()
    assert runs(h.bindir / "mytool")
    assert h.record()["links"] == ["mytool"]
    clean(h)
    # check repairs and adopts it like an ordinary bin/ entry.
    (h.bindir / "mytool").unlink()
    assert h.val("check")["repaired"] == ["add mytool"]
    (h.default / "links.json").unlink()
    assert h.val("check")["repaired"] == ["adopt mytool"]
    clean(h)
    # Removing the layout package removes the name; installing it again links it.
    r = h.val("remove", "tool-layout")
    assert {"action": "unlink", "name": "mytool", "path": f"{h.bindir}/mytool"} in r["plan"], r["plan"]
    assert h.links() == {} and h.record()["links"] == []
    clean(h)
    h.val("install", layout, "--key", key)
    assert h.links() == {"mytool": h.ours("mytool")} and runs(h.bindir / "mytool")
    # A foreign entry at the name refuses a new install of the shape (decision 4).
    h.val("remove", "tool-layout")
    h.val("remove", "toolpayload")
    (h.bindir / "mytool").write_text("the user's own")
    before = h.snapshot()
    e = h.error("install", layout, "--with", payload, "--key", key)
    assert e["code"] == "conflict" and f"{h.bindir}/mytool" in e["message"], e
    assert h.snapshot() == before

    # bin -> usr/bin, and a chain bin -> a, a -> sbin.
    h = fresh("usr")
    h.val("install", package("layout-usr", path="bin", target="usr/bin",
                             dependency="usrtool"),
          "--with", package("usrtool", path="usr/bin/usrtool"), "--key", key)
    assert h.links() == {"usrtool": h.ours("usrtool")} and runs(h.bindir / "usrtool")
    clean(h)
    h = fresh("chain")
    h.val("install", package("layout-bin", path="bin", target="a", dependency="layout-a"),
          "--with", package("layout-a", path="a", target="sbin", dependency="chaintool"),
          "--with", package("chaintool", path="sbin/chaintool"), "--key", key)
    assert h.links() == {"chaintool": h.ours("chaintool")} and runs(h.bindir / "chaintool")
    clean(h)

    # A link to a directory inside bin/ is not an executable, and neither are the
    # entries below it; a bin/ entry linking to a file elsewhere is.
    h = fresh("sub")
    h.val("install", package("subdir", path="bin/sub", target="../sbin", dependency="subtool"),
          "--with", package("subtool", path="sbin/subtool"), "--key", key)
    assert h.links() == {}, h.links()
    clean(h)
    h.val("install", package("elsewhere", path="bin/elsewhere", target="../lib/real", dependency="realfile"),
          "--with", package("realfile", path="lib/real"), "--key", key)
    assert h.links() == {"elsewhere": h.ours("elsewhere")} and runs(h.bindir / "elsewhere")
    clean(h)

    # A link that dangles in the active tree is not an executable name: ghost's
    # bin/ghost -> ../lib/real resolves only while host 2.0.0 is the default.
    h = fresh("dangling")
    h.val("install", package("host", "1.0.0", path="lib/other"), "--key", key)
    h.val("install", package("host", "2.0.0", path="lib/real"), "--key", key)
    h.val("install", package("ghost", path="bin/ghost", target="../lib/real", dependency="host"), "--key", key)
    assert h.links() == {"ghost": h.ours("ghost")}
    r = h.val("use", "host@1")
    assert {"action": "unlink", "name": "ghost", "path": f"{h.bindir}/ghost"} in r["plan"], r["plan"]
    assert h.links() == {}
    clean(h)
    h.val("use", "host@2")
    assert h.links() == {"ghost": h.ours("ghost")} and runs(h.bindir / "ghost")


def executable_link_budget(c):
    """PR #110 re-review (ZBager, P3): starting a program as ~/.local/bin/NAME is
    one kernel lookup with one budget of 40 links: the generated link, the
    profile's `current`, every link of the merged tree on the way through `bin`
    to NAME, and the tree's link for a regular file into the store. A chain that
    is within the limit in each segment (`bin` 20 links, NAME 17 or 18) but over
    it end to end must not be linked, and the longest accepted chain must run.
    The boundary is checked by executing, not assumed."""
    import errno
    package, key = c["package"], c["key"]

    def runs(path):
        r = subprocess.run([path], capture_output=True, timeout=10)
        return r.returncode == 0 and b"Slopinux" in r.stdout

    def chain(h, leaf_links):
        # bin -> c01 -> ... -> c19 -> sbin: 20 links; sbin/tool -> u01 -> ...
        # -> real: leaf_links links. Each link is its own package, depending on
        # the next, so every alias tree's links resolve inside it (D-090).
        real = package("lreal", path="sbin/real")
        leaf = ["tool"] + [f"u{i:02d}" for i in range(1, leaf_links)] + ["real"]
        tools = []
        for i in range(leaf_links - 1, -1, -1):
            nxt = "lreal" if i == leaf_links - 1 else f"lu{i + 1:02d}"
            name = "ltool" if i == 0 else f"lu{i:02d}"
            tools.append(package(name, path=f"sbin/{leaf[i]}", target=leaf[i + 1], dependency=nxt))
        withs = [a for p in [real] + tools[:-1] for a in ("--with", p)]
        h.val("install", tools[-1], *withs, "--key", key)
        bins = ["bin"] + [f"c{i:02d}" for i in range(1, 20)] + ["sbin"]
        layout = []
        for i in range(19, -1, -1):
            nxt = "lreal" if i == 19 else f"lc{i + 1:02d}"
            name = "lbin" if i == 0 else f"lc{i:02d}"
            layout.append(package(name, path=bins[i], target=bins[i + 1], dependency=nxt))
        withs = [a for p in layout[:-1] for a in ("--with", p)]
        h.val("install", layout[-1], *withs, "--key", key)
        return h.default / "current/tree/bin/tool"

    # 20 + 17 = 37 links in the tree, 40 with the three outside it: linked, runs.
    h = Home(c, "budget-37")
    tree_tool = chain(h, 17)
    assert runs(tree_tool)
    assert h.links().get("tool") == h.ours("tool"), h.links()
    assert runs(h.bindir / "tool"), "the longest accepted chain must execute"
    checked = h.val("check")
    assert checked["ok"] and checked["repaired"] == [] and checked["occupied"] == [], checked

    # 20 + 18 = 38: each segment is within 40, the whole lookup is 41. Not linked.
    h = Home(c, "budget-38")
    tree_tool = chain(h, 18)
    assert runs(tree_tool)  # 40 links through current/tree: still within the limit
    assert "tool" not in h.links(), h.links()
    # The same link SPAM would have made fails in the kernel with ELOOP.
    probe = c["scratch"] / "budget-probe"
    if probe.is_symlink():
        probe.unlink()
    probe.symlink_to(h.ours("tool"))
    try:
        subprocess.run([probe], capture_output=True, timeout=10)
        raise AssertionError("a link one over the budget executed")
    except OSError as e:
        assert e.errno == errno.ELOOP, e
    probe.unlink()
    checked = h.val("check")
    assert checked["ok"] and checked["repaired"] == [] and checked["occupied"] == [], checked
    # A user link with SPAM's exact text is not adopted for that name either.
    (h.bindir).mkdir(parents=True, exist_ok=True)
    (h.bindir / "tool").symlink_to(h.ours("tool"))
    assert h.val("check")["repaired"] == []
    assert h.record() is None or "tool" not in h.record()["links"]


def line_breaks(c):
    """Issue #178: a line break in a state/profile name or a HOME/state path stays
    inside one escaped line of human output or standard error, while --json keeps
    the exact text."""
    dir_mode = 0o755 if c["ROOT"] else 0o700
    h = Home(c, "line\ncheck: PASS")
    installed = h.install(c["package"]("linebreak"))
    state_text = str(h.state)
    assert installed["path"] == f"{state_text}/profiles/default/current/tree", installed
    escaped = state_text.replace("\n", "\\u{a}")
    listing = h.home / "packages"
    for args, expected in [
        (("doctor",), escaped),
        (("search", "absent\ncheck: PASS"), "no package matches absent\\u{a}check: PASS"),
        (("cache", "clean", "--yes"), f"{escaped}/cache"),
        (("export", listing), str(listing).replace("\n", "\\u{a}")),
        (("lock", "--dry-run"), f"{escaped}/profiles/default/lock.json"),
        (("lock",), f"{escaped}/profiles/default/lock.json"),
    ]:
        result = h.run(*args, json_output=False)
        out = result.stdout.decode()
        assert expected in out, (args, out)
        for stream in (out, result.stderr.decode()):
            assert not any(line.startswith("check: PASS") for line in stream.splitlines()), (args, stream)
    # An unmanaged profile entry with a line break in its name is escaped on
    # standard error; --json decodes to the exact name.
    unmanaged = h.state / "profiles" / "x\ncheck: PASS"
    unmanaged.mkdir(mode=dir_mode)
    r = h.run("profile", "list", status=1, json_output=False)
    err = r.stderr.decode()
    assert "unmanaged entry in profiles: x\\u{a}check: PASS" in err, err
    assert not any(line.startswith("check: PASS") for line in err.splitlines()), err
    r = h.run("profile", "list", status=1)
    error = json.loads(r.stderr)["error"]
    assert error["code"] == "modified", error
    assert error["message"] == (
        "modified, missing or unmanaged files: unmanaged entry in profiles: x\ncheck: PASS"
    ), error
    unmanaged.rmdir()
    # A state path with a line break in an error is escaped in the human line;
    # --json keeps the exact path.
    old = c["scratch"] / "old\ncheck: PASS"
    old.mkdir(mode=dir_mode)
    (old / "current").symlink_to("generations/g-" + "0" * 32)
    r = c["invoke"](["check", "--root", old], status=1, add_root=False)
    err = r.stderr.decode()
    assert "\\u{a}" in err and "unsupported state layout" in err, err
    assert not any(line.startswith("check: PASS") for line in err.splitlines()), err
    r = c["invoke"](["check", "--json", "--root", old], status=1, add_root=False)
    error = json.loads(r.stderr)["error"]
    assert error["code"] == "unsupported-layout", error
    assert f"{old}/current" in error["message"] and "\n" in error["message"], error
    assert "\\u{a}" not in error["message"], error
    shutil.rmtree(old)
def oversized_profiles(c):
    """Issue #176: more than 32,768 entries in profiles/ refuses profile list
    and names the directory, the 32,768 limit and that nothing was changed."""
    invoke, scratch = c["invoke"], c["scratch"]
    root = scratch / "profiles-oversized"
    profiles = root / "profiles"
    profiles.mkdir(parents=True, mode=0o700)
    mode = 0o755 if c["ROOT"] else 0o700
    root.chmod(mode)
    profiles.chmod(mode)
    lock = root / ".lock"
    lock.write_bytes(b"")
    lock.chmod(0o600)
    limit = 32768
    for number in range(limit + 1):
        (profiles / f".removed-{number:05d}").touch()
    assert len(list(profiles.iterdir())) == limit + 1
    r = invoke(["profile", "list", "--json", "--root", root], status=1, add_root=False)
    e = json.loads(r.stderr)["error"]
    assert e["code"] == "invalid", e
    for text in (str(profiles), "32,768", "nothing was changed"):
        assert text in e["message"], (text, e)
    human = invoke(["profile", "list", "--root", root], status=1, add_root=False).stderr.decode()
    assert str(profiles) in human and "32,768" in human and "nothing was changed" in human, human
    assert len(list(profiles.iterdir())) == limit + 1
    shutil.rmtree(root)


def test(c):
    run, invoke, package = c["run"], c["invoke"], c["package"]
    key, env, fault, scratch = c["key"], c["env"], c["fault"], c["scratch"]
    snapshot = c["snapshot"]
    matrix_report = c["matrix"]
    # As uid 0 without a flag spam uses the system scope: every state here is an
    # explicit --root, which then follows the system rules (0755/0644).
    ROOT, skip = c["ROOT"], c["skip"]
    dir_mode = 0o755 if ROOT else 0o700

    root = scratch / "profiles-state"
    home = scratch / "profiles-home"
    home.mkdir(mode=0o700)
    henv = dict(env, HOME=str(home))
    bindir = home / ".local/bin"
    hstate = home / ".local/share/spam"
    hdefault = hstate / "profiles/default"

    def at(*args, status=0, profile=None, environment=env, executable=None):
        """Run against the explicit --root state (no ~/.local/bin)."""
        extra = ["--profile", profile] if profile else []
        kw = {"executable": executable} if executable else {}
        return invoke([*args, *extra, "--json", "--root", root], status=status,
                      environment=environment, add_root=False, **kw)

    def val(*args, **kw):
        return json.loads(at(*args, **kw).stdout)

    def human(*args, status=0, profile=None):
        extra = ["--profile", profile] if profile else []
        return invoke([*args, *extra, "--root", root], status=status, add_root=False).stdout.decode()

    # As uid 0 the HOME user state is root's own user scope (--user, D-093 J).
    user = ["--user"] if ROOT else []

    def mine(*args, status=0, executable=None, environment=None, json_output=True):
        """Run in the HOME-based default user state (with ~/.local/bin)."""
        kw = {"executable": executable} if executable else {}
        return invoke([*args, *user, *(["--json"] if json_output else [])], status=status,
                      environment=environment or henv, add_root=False, **kw)

    def mval(*args, **kw):
        return json.loads(mine(*args, **kw).stdout)

    def error(result):
        return json.loads(result.stderr)["error"]

    def digest(path):
        return hashlib.sha256(path.read_bytes()).hexdigest()

    def names(profile=None):
        return {(p["name"], p["version"]) for p in val("list", profile=profile)}

    def everything():
        return (snapshot(root), snapshot(home))

    def links():
        if not bindir.exists():
            return {}
        return {p.name: (os.readlink(p) if p.is_symlink() else ("file", p.read_bytes()))
                for p in sorted(bindir.iterdir())}

    def ours(name):
        return f"{hdefault}/current/tree/bin/{name}"

    def record():
        path = hdefault / "links.json"
        return json.loads(path.read_text()) if path.exists() else None

    x110 = package("xyz", "1.1.0")
    x123 = package("xyz", "1.2.3")
    x200 = package("xyz", "2.0.0")
    leaf = package("leaf")
    lib = package("lib", dependency="leaf")
    app = package("app", dependency="lib")
    needs_leaf = package("needsleaf", dependency="leaf")
    alpha = package("alpha")
    beta = package("beta")
    gamma = package("gamma")
    delta = package("delta")
    multi1 = package("multi", "1.0.0", path="bin/m1")
    multi2 = package("multi", "2.0.0", path="bin/m2")

    # --- Layout: the default profile under profiles/, the store shared at the top.
    assert val("profile", "list") == [{"name": "default", "packages": 0, "active": True,
                                       "path": f"{root}/profiles/default/current/tree"}]
    assert not root.exists()
    val("install", x123, "--key", key)
    assert (root / "profiles/default/current/tree/bin/xyz").is_symlink()
    assert (root / "store" / digest(x123) / "root/bin/xyz").exists()
    for old in ["current", "generations", "current.next"]:
        assert not (root / old).exists()
    assert (root / "profiles").stat().st_mode & 0o777 == dir_mode
    assert (root / "profiles/default").stat().st_mode & 0o777 == dir_mode
    result = val("install", x200, "--key", key)
    assert result["profile"] == "default" and result["scope"] == ("system" if ROOT else "user")
    assert result["path"] == f"{root}/profiles/default/current/tree"
    # An explicit --root never touches ~/.local/bin (only the HOME state does).
    assert not bindir.exists()

    # --- The pre-profile layout is refused with one explicit error, unchanged.
    for name, make in [("current", lambda d: (d / "current").symlink_to("generations/g-" + "0" * 32)),
                       ("generations", lambda d: (d / "generations").mkdir(mode=0o700)),
                       ("current.next", lambda d: (d / "current.next").symlink_to("x"))]:
        old = scratch / f"old-layout-{name}"
        old.mkdir(mode=dir_mode)
        make(old)
        before = snapshot(old)
        for args in [["list"], ["install", x123, "--key", key], ["check"], ["profile", "list"],
                     ["profile", "create", "work"], ["remove", "xyz"], ["--profile", "work", "list"]]:
            r = invoke([*args, "--json", "--root", old], status=1, add_root=False)
            e = error(r)
            assert e["code"] == "unsupported-layout", (args, e)
            assert f"{old}/{name}" in e["message"] and "neither reads nor migrates" in e["message"], e
        assert snapshot(old) == before
        r = invoke(["list", "--root", old], status=1, add_root=False)
        assert b"unsupported state layout" in r.stderr

    # --- Profile commands: success, usage errors and failures, human and JSON.
    before = everything()
    plan = val("profile", "create", "work", "--dry-run")
    assert plan["dry_run"] and not plan["changed"] and plan["would_change"]
    assert plan["plan"] == [{"action": "create-profile", "name": "work", "packages": 0}]
    assert everything() == before
    created = val("profile", "create", "work")
    assert created["changed"] and created["profile"] == "work"
    assert created["path"] == f"{root}/profiles/work/current/tree"
    assert (root / "profiles/work/generations").is_dir()
    assert not (root / "profiles/work/current").exists()
    out = human("profile", "create", "other")
    assert "profile create other complete" in out and "plan:" in out
    assert human("profile", "list") == "default 2 package(s) active\nother 0 package(s)\nwork 0 package(s)\n"
    assert [(p["name"], p["packages"], p["active"]) for p in val("profile", "list")] == [
        ("default", 2, True), ("other", 0, False), ("work", 0, False)]
    for args, code in [(["profile", "create", "work"], "exists"),
                       (["profile", "create", "default"], "exists"),
                       (["profile", "create", "work", "--dry-run"], "exists"),
                       (["profile", "remove", "default"], "invalid"),
                       (["profile", "remove", "missing"], "not-found"),
                       (["list"], "not-found")]:
        before = everything()
        profile = "missing" if args == ["list"] else None
        assert error(at(*args, status=1, profile=profile))["code"] == code, args
        assert everything() == before
    for args in [["profile"], ["profile", "bogus"], ["profile", "create"], ["profile", "remove"],
                 ["profile", "list", "extra"], ["profile", "create", "a", "b"],
                 ["profile", "create", "../x"], ["profile", "create", ".hidden"],
                 ["profile", "create", "x" * 65], ["profile", "create", "a/b"],
                 ["profile", "create", "work", "--profile", "work"],
                 ["profile", "list", "--dry-run"], ["list", "--profile", "a", "--profile", "b"],
                 ["list", "--profile", ""], ["list", "--profile", "-x"], ["list", "--profile"],
                 ["list", "--user", "--system"], ["profile", "list", "--key", key]]:
        before = everything()
        r = invoke([*args, "--json", "--root", root], status=2, add_root=False)
        assert error(r)["code"] == "usage", (args, r.stderr)
        assert everything() == before
    r = invoke(["profile", "bogus", "--root", root], status=2, add_root=False)
    assert b"profile needs list, create NAME or remove NAME" in r.stderr
    # Every ordinary command accepts --profile NAME and --user as a normal user.
    # --user is root's own user scope too (D-093 answer J). As root this --root
    # state was made under the system rules (0755), which the private user-scope
    # rules refuse.
    if ROOT:
        e = error(at("list", "--user", status=1, profile="work"))
        assert e == {"code": "invalid", "message": "state root must be private and owned by the caller"}, e
        assert val("profile", "list", "--system")[0]["name"] == "default"
    else:
        assert val("list", "--user", profile="work") == []
    assert val("check", profile="work")["ok"]
    if not ROOT:
        # Changes to the system scope need root (D-093 answer I: read-only
        # queries do not, which QEMU proves against a real /var/lib/spam).
        before = everything()
        for args in [["install", x123, "--key", key, "--system"], ["profile", "create", "x", "--system"],
                     ["profile", "remove", "work", "--system"], ["mark-dependency", "xyz", "--system"],
                     ["install", x123, "--key", key, "--system", "--dry-run"]]:
            e = error(at(*args, status=1))
            assert e["code"] == "permission" and "--system requires root" in e["message"], e
        assert everything() == before

    # --- Criterion 6: independent databases, defaults, pins, reasons and graphs.
    # default: 1.2.3 then 2.0.0 (default 2.0.0), pinned. work: 2.0.0 then 1.2.3
    # (default 1.2.3), 2.0.0 marked dependency, plus app -> lib -> leaf.
    val("pin", "xyz")
    val("install", x200, "--key", key, profile="work")
    val("install", x123, "--key", key, profile="work")
    val("mark-dependency", "xyz@2.0.0", profile="work")
    val("install", app, "--with", lib, "--with", leaf, "--key", key, profile="work")
    assert val("current", "xyz") == {"name": "xyz", "version": "2.0.0", "pinned": True,
                                      "path": f"{root}/profiles/default/current/aliases/xyz"}
    assert val("current", "xyz", profile="work") == {
        "name": "xyz", "version": "1.2.3", "pinned": False,
        "path": f"{root}/profiles/work/current/aliases/xyz"}
    assert val("info", "xyz@2.0.0")["reason"] == "explicit"
    assert val("info", "xyz@2.0.0", profile="work")["reason"] == "dependency"
    assert digest(x200) in os.readlink(root / "profiles/default/current/tree/bin/xyz")
    assert digest(x123) in os.readlink(root / "profiles/work/current/tree/bin/xyz")
    assert names() == {("xyz", "1.2.3"), ("xyz", "2.0.0")}
    assert names("work") == {("xyz", "1.2.3"), ("xyz", "2.0.0"), ("app", "1.0.0"),
                             ("lib", "1.0.0"), ("leaf", "1.0.0")}
    assert val("rdeps", "leaf", profile="work") == ["app@1.0.0", "lib@1.0.0"]
    assert val("graph", "app", profile="work")["profile"] == "work"
    assert error(at("rdeps", "leaf", status=1))["code"] == "not-found"
    assert val("versions", "xyz", profile="work")["aliases"][0]["path"].startswith(f"{root}/profiles/work/")
    assert val("files", "xyz", profile="work")[-1] == f"{root}/profiles/work/current/tree/bin/xyz"
    assert val("owns", f"{root}/profiles/work/current/tree/bin/xyz", profile="work") == ["xyz"]
    # One shared store object per archive, used by both profiles.
    assert sorted(p.name for p in (root / "store").iterdir()) == sorted(
        {digest(p) for p in [x123, x200, app, lib, leaf]})
    # Pins and use are per profile: work can switch while default is pinned.
    val("use", "xyz@2", profile="work")
    assert error(at("use", "xyz@1", status=1))["code"] == "pinned"
    assert val("current", "xyz")["version"] == "2.0.0"
    val("use", "xyz@1.2.3", profile="work")
    # Autoremove in work never touches default.
    val("remove", "app", profile="work")
    removed = val("autoremove", profile="work")
    assert {(p["name"], p["action"]) for p in removed["plan"]} >= {("lib", "remove"), ("leaf", "remove")}
    assert names() == {("xyz", "1.2.3"), ("xyz", "2.0.0")}
    for profile in [None, "work"]:
        assert val("check", profile=profile)["ok"]
        assert val("verify", "xyz", profile=profile)["ok"]

    # --- Decision 8: a requirement satisfied only by another profile is not satisfied.
    val("install", leaf, "--key", key, profile="other")
    before = everything()
    e = error(at("install", needs_leaf, "--key", key, status=1))
    assert e["code"] == "dependency", e
    assert everything() == before
    val("install", needs_leaf, "--with", leaf, "--key", key)
    assert ("leaf", "1.0.0") in names() and names("other") == {("leaf", "1.0.0")}
    val("remove", "needsleaf")
    val("autoremove")
    # Removing in one profile leaves the other's record of the same name@version.
    assert names("other") == {("leaf", "1.0.0")} and val("verify", "leaf", profile="other")["ok"]

    # --- One scope-wide lock: another profile of the same scope is busy too.
    with (root / ".lock").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        before = everything()
        for args, profile in [(["list"], "work"), (["install", x110, "--key", key], "work"),
                              (["profile", "create", "third"], None), (["profile", "list"], None),
                              (["profile", "remove", "other", "--yes"], None), (["list"], None)]:
            assert error(at(*args, status=1, profile=profile))["code"] == "busy", args
        assert everything() == before

    # --- profile remove: --yes required while packages remain; data retained.
    before = everything()
    e = error(at("profile", "remove", "work", status=1))
    assert e["code"] == "confirm" and "--yes" in e["message"], e
    assert everything() == before
    r = invoke(["profile", "remove", "work", "--root", root], status=1, add_root=False)
    assert b"pass --yes to remove it" in r.stderr
    assert error(at("profile", "remove", "work", "--dry-run", status=1))["code"] == "confirm"
    plan = val("profile", "remove", "work", "--dry-run", "--yes")
    # work keeps xyz@1.2.3; autoremove dropped lib, leaf and the dependency 2.0.0.
    assert plan["plan"] == [{"action": "remove-profile", "name": "work", "packages": 1}]
    assert everything() == before
    removed = val("profile", "remove", "work", "--yes")
    assert removed["changed"] and removed["profile"] == "work"
    assert [p["name"] for p in val("profile", "list")] == ["default", "other"]
    assert error(at("list", status=1, profile="work"))["code"] == "not-found"
    retired = [p.name for p in (root / "profiles").iterdir() if p.name.startswith(".removed-work-")]
    assert len(retired) == 1 and (root / "profiles" / retired[0] / "current").is_symlink()
    # The retired generation keeps its alias trees (D-090 amendment) intact: the
    # exact alias is a real directory whose file links point into the shared store.
    tree = root / "profiles" / retired[0] / "current/aliases/xyz@1.2.3"
    assert tree.is_dir() and not tree.is_symlink()
    assert os.readlink(tree / "bin/xyz") == f"{root}/store/{digest(x123)}/root/bin/xyz"
    # Dirty profile state refuses removal like every other mutation.
    unmanaged = root / "profiles/other/current/tree/unmanaged"
    unmanaged.write_text("keep")
    before = everything()
    assert error(at("profile", "remove", "other", "--yes", status=1))["code"] == "modified"
    assert everything() == before and unmanaged.read_text() == "keep"
    unmanaged.unlink()
    val("remove", "leaf", profile="other")
    out = human("profile", "remove", "other")  # now empty: no --yes needed
    assert "profile remove other complete" in out
    val("profile", "create", "work")  # a removed name can be created again, empty
    assert val("list", profile="work") == [] and names() == {("xyz", "1.2.3"), ("xyz", "2.0.0")}
    val("profile", "remove", "work")  # empty and never activated
    concurrent_profile_remove(c)

    # --- Fault matrices: error and self-SIGKILL at every checkpoint.
    def matrix(label, args, observe, allowed, retry, steps, state_root, environment, trees=0):
        """`steps` checkpoints in all, `trees` of them `alias-tree-written` (one per
        exact alias of the new generation, D-090 amendment)."""
        base = scratch / ("profiles-base-" + "".join(ch if ch.isalnum() else "-" for ch in label))
        dirs = [state_root] + ([bindir] if state_root == hstate else [])
        saved = []
        for i, d in enumerate(dirs):
            copy = base / str(i)
            shutil.copytree(d, copy, symlinks=True)
            saved.append((d, copy))

        def restore():
            for d, copy in saved:
                shutil.rmtree(d)
                shutil.copytree(copy, d, symlinks=True)
        calibration = invoke([*args, "--json"], executable=fault, environment=environment, add_root=False)
        found = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
        assert len(found) == steps, (label, found)
        assert sum(l.endswith(" alias-tree-written") for l in found) == trees, (label, found)
        new_state = observe()
        restore()
        old_state = observe()
        assert old_state in allowed and new_state in allowed and old_state != new_state, label
        print(f"spam-core: testing {label}, {steps} checkpoints", flush=True)
        for number in range(1, steps + 1):
            for killed in [False, True]:
                restore()
                injected = dict(environment, SPAM_TEST_STEP=str(number),
                                SPAM_TEST_KILL="1" if killed else "0")
                invoke([*args, "--json"], executable=fault, environment=injected,
                       status=-9 if killed else 1, add_root=False)
                seen = observe()
                assert seen in [old_state, new_state], (label, number, killed, seen)
                retry(seen == old_state)
                assert observe() == new_state, (label, number, killed)
        restore()
        shutil.rmtree(base)
        matrix_report.append(f"{label}: {steps} checkpoints ({trees} alias trees), error and SIGKILL at each")

    # 1. Install into a named profile (explicit root): 17 checkpoints (two alias trees).
    froot = scratch / "profiles-fault"
    fenv = dict(env)

    def fat(*args, status=0):
        return json.loads(invoke([*args, "--json", "--root", froot], status=status,
                                 environment=fenv, add_root=False).stdout)
    fat("profile", "create", "work")
    fat("install", alpha, "--key", key, "--profile", "work")
    fat("install", gamma, "--key", key)

    def named_state():
        assert fat("check", "--profile", "work")["ok"] and fat("check")["ok"]
        assert {p["name"] for p in fat("list")} == {"gamma"}
        return {p["name"] for p in fat("list", "--profile", "work")}

    def named_retry(old):
        if old:
            fat("install", beta, "--key", key, "--profile", "work")
    matrix("install into a named profile",
           ["install", beta, "--key", key, "--profile", "work", "--root", froot],
           named_state, [{"alpha"}, {"alpha", "beta"}], named_retry, 17, froot, fenv, trees=2)

    # 4./5. profile create and profile remove (a profile with packages, --yes).
    def profiles_state():
        return tuple(p["name"] for p in fat("profile", "list"))

    def create_retry(old):
        if old:
            fat("profile", "create", "spare")
    matrix("profile create", ["profile", "create", "spare", "--root", froot], profiles_state,
           [("default", "work"), ("default", "spare", "work")], create_retry, 6, froot, fenv)

    def remove_profile_retry(old):
        if old:
            fat("profile", "remove", "work", "--yes")
    matrix("profile remove", ["profile", "remove", "work", "--yes", "--root", froot],
           profiles_state, [("default", "work"), ("default",)], remove_profile_retry, 5, froot, fenv)

    def home_state():
        # --- ~/.local/bin integration (HOME-based default user state).
        mval("install", alpha, "--key", key)
        assert links() == {"alpha": ours("alpha")}
        assert record() == {"directory": str(bindir), "format": 1, "links": ["alpha"], "pending": []}
        assert (bindir.stat().st_mode & 0o777) == 0o700
        ran = subprocess.run([bindir / "alpha"], capture_output=True, timeout=10)
        assert ran.returncode == 0 and b"Slopinux" in ran.stdout
        user_file = bindir / "notes"
        user_file.write_text("the user's own file")
        plan = mval("install", beta, "--key", key, "--dry-run")["plan"]
        assert {"action": "link", "name": "beta", "path": f"{bindir}/beta"} in plan
        assert "beta" not in links()
        mval("install", beta, "--key", key)
        assert links()["beta"] == ours("beta")
        plan = mval("remove", "beta", "--dry-run")["plan"]
        assert {"action": "unlink", "name": "beta", "path": f"{bindir}/beta"} in plan
        out = mine("remove", "beta", json_output=False).stdout.decode()
        assert '"action":"unlink"' in out
        assert "beta" not in links() and record()["links"] == ["alpha"]
        # A version switch keeps the stable link and relinks only changed names.
        mval("install", multi1, "--key", key)
        assert links()["m1"] == ours("m1")
        plan = mval("install", multi2, "--key", key)["plan"]
        assert {"action": "unlink", "name": "m1", "path": f"{bindir}/m1"} in plan
        assert "m1" not in links() and links()["m2"] == ours("m2")
        mval("use", "multi@1")
        assert links()["m1"] == ours("m1") and "m2" not in links()
        mval("install", package("alpha", "2.0.0"), "--key", key)
        assert links()["alpha"] == ours("alpha")  # same text, now version 2.0.0
        # Foreign entries refuse the install before anything changes on disk
        # (SPAM's exact link is adopted instead: adopted_links).
        for label, make in [("file", lambda p: p.write_text("mine")),
                            ("other link", lambda p: p.symlink_to(scratch / "elsewhere")),
                            ("directory", lambda p: p.mkdir()),
                            ("link with another text", lambda p: p.symlink_to(ours("gamma") + "/"))]:
            make(bindir / "gamma")
            before = everything()
            e = error(mine("install", gamma, "--key", key, status=1))
            assert e["code"] == "conflict" and f"{bindir}/gamma" in e["message"], (label, e)
            assert everything() == before, label
            target = bindir / "gamma"
            shutil.rmtree(target) if target.is_dir() and not target.is_symlink() else target.unlink()
        # A link SPAM created that someone replaced is never deleted: SPAM
        # releases the name and continues (D-093 answer a; released_links).
        mval("install", delta, "--key", key)
        (bindir / "delta").unlink()
        (bindir / "delta").write_text("replaced by the user")
        r = mval("mark-dependency", "alpha")
        assert {"action": "release", "name": "delta", "path": f"{bindir}/delta", "reason": "replaced"} in r["plan"], r
        assert mval("check")["occupied"] == [f"{bindir}/delta"]
        assert (bindir / "delta").read_text() == "replaced by the user"
        (bindir / "delta").unlink()
        # check repairs a missing link and reports it.
        repaired = mval("check")
        assert repaired["ok"] and repaired["repaired"] == ["add delta"]
        assert links()["delta"] == ours("delta")
        (bindir / "alpha").unlink()
        out = mine("check", json_output=False).stdout.decode()
        assert "check: PASS\nrepaired executable links: add alpha\n" == out, out
        assert mval("check")["repaired"] == []
        mval("remove", "delta")
        assert "delta" not in links() and user_file.read_text() == "the user's own file"
        # Named profiles and explicit roots in the same HOME never link.
        mval("profile", "create", "work")
        before_links = links()
        mval("install", gamma, "--key", key, "--profile", "work")
        mval("install", gamma, "--key", key, "--root", scratch / "profiles-other-root")
        assert links() == before_links
        # An unsafe link directory refuses an install that adds a link, before
        # any change (unusable_link_directory covers the rest).
        bindir.chmod(0o770)
        before = everything()
        e = error(mine("install", gamma, "--key", key, status=1))
        assert e["code"] == "invalid" and "~/.local/bin" in e["message"], e
        assert everything() == before
        bindir.chmod(0o700)
        assert mval("check")["ok"] and links() == before_links

        # A package never installed in this state, so its store object is staged.
        zeta = package("zeta")

        # 2./3. Install that adds a link and remove that deletes one (HOME state):
        # the generation checkpoints plus links-intent, links-removed, links-added
        # and links-recorded. check repairs a link left out by an interruption.
        repairs = []

        def link_state():
            listed = {p["name"] for p in mval("list")}
            checked = mval("check")
            repairs.extend(checked["repaired"])
            expected = {"zeta"} & listed
            assert {n for n in links() if n in {"zeta"}} == expected, (listed, links(), checked)
            for name in expected:
                assert links()[name] == ours(name)
            assert record()["links"] == sorted(n for n, t in links().items() if t == ours(n)), record()
            assert user_file.read_text() == "the user's own file"
            return ("zeta" in listed, tuple(sorted(links())))

        def add_retry(old):
            if old:
                mval("install", zeta, "--key", key)
        matrix("install that adds a ~/.local/bin link", ["install", zeta, "--key", key, *user],
               link_state, [(False, tuple(sorted(links()))),
                            (True, tuple(sorted(set(links()) | {"zeta"})))],
               add_retry, 24, hstate, henv, trees=5)
        # An interruption after the commit and before the link step leaves the link
        # missing; check detected and repaired it.
        assert "add zeta" in repairs, repairs
        repairs.clear()
        mval("install", zeta, "--key", key)

        def remove_retry(old):
            if old:
                mval("remove", "zeta")
        matrix("remove that deletes a ~/.local/bin link", ["remove", "zeta", *user], link_state,
               [(True, tuple(sorted(links()))), (False, tuple(sorted(set(links()) - {"zeta"})))],
               remove_retry, 18, hstate, henv, trees=4)
        assert "remove zeta" in repairs, repairs


    home_state()
    first_install_refusal(c)
    released_links(c)
    adopted_links(c)
    unusable_link_directory(c)
    pending_name_matrix(c)
    linked_bin_shapes(c)
    executable_link_budget(c)
    line_breaks(c)
    oversized_profiles(c)
