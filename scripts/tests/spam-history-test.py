"""Stage 8 #12 part 1 integration (D-131), invoked only by the BUILD-confined
spam-core runner: `spam history` / `spam transaction list`, `spam rollback [ID]`
and `spam clean`. The history record `previous.json`, every refusal, hostile
generation trees for `clean`, profiles and ~/.local/bin, and fault matrices that
inject an error and a SIGKILL at every checkpoint of rollback and clean. Every
path is under BUILD/test/spam-core; HOME always points there.
"""
import fcntl
import json
import os
import shutil
import stat
import subprocess


def test(c):
    invoke, package, key, env, fault, scratch = (c["invoke"], c["package"], c["key"], c["env"],
                                                 c["fault"], c["scratch"])
    snapshot, matrix_report, ROOT = c["snapshot"], c["matrix"], c["ROOT"]
    file_mode = 0o644 if ROOT else 0o600
    root = scratch / "history-state"
    prof = root / "profiles/default"

    def at(*args, status=0, state=None, profile=None, executable=None, environment=None, json_output=True):
        extra = ["--profile", profile] if profile else []
        kw = {"executable": executable} if executable else {}
        return invoke([*args, *extra, *(["--json"] if json_output else []), "--root", state or root],
                      status=status, environment=environment or env, add_root=False, **kw)

    def val(*args, **kw):
        return json.loads(at(*args, **kw).stdout)

    def error(*args, status=1, **kw):
        return json.loads(at(*args, status=status, **kw).stderr)["error"]

    def current(state=None, profile="default"):
        return os.readlink((state or root) / "profiles" / profile / "current").split("/")[1]

    def record(gid, state=None, profile="default"):
        return json.loads(((state or root) / "profiles" / profile / "generations" / gid / "previous.json").read_text())

    def packages(**kw):
        return sorted((p["name"], p["version"], p["reason"], p["protected"], p["default"], p["pinned"])
                      for p in val("list", **kw))

    def chain(rows):
        """Every listed state names the next row as its previous state."""
        for i, row in enumerate(rows):
            assert row["current"] == (i == 0), rows
            if i + 1 < len(rows):
                assert row["earlier"] == "listed" and row["previous"] == rows[i + 1]["generation"], rows

    def history(**kw):
        rows = val("history", **kw)
        chain(rows)
        return rows

    def generations(state=None, profile="default"):
        return sorted(p.name for p in ((state or root) / "profiles" / profile / "generations").iterdir())

    alpha, beta = package("alpha"), package("beta")
    x123, x200 = package("xyz", "1.2.3"), package("xyz", "2.0.0")

    # --- Nothing installed: empty answers, nothing created.
    assert val("history") == [] and val("transaction", "list") == []
    assert error("rollback")["code"] == "not-found"
    assert val("clean")["changed"] is False and val("clean", "--yes")["plan"] == []
    assert not root.exists()

    # --- Seven states, each with its history record.
    steps = [("install", alpha, "--key", key), ("install", beta, "--key", key), ("mark-dependency", "alpha"),
             ("install", x123, "--key", key), ("install", x200, "--key", key), ("pin", "xyz@1.2.3"),
             ("remove", "beta")]
    states, ids = [], []
    for args in steps:
        assert val(*args)["changed"], args
        states.append(packages())
        ids.append(current())
    assert record(ids[0]) == {"format": 1, "previous": None}
    for older, newer in zip(ids, ids[1:]):
        assert record(newer) == {"format": 1, "previous": older}
    for gid in ids:
        st = os.lstat(prof / "generations" / gid / "previous.json")
        assert stat.S_ISREG(st.st_mode) and st.st_mode & 0o7777 == file_mode and st.st_nlink == 1
    rows = history()
    assert [r["generation"] for r in rows] == ids[::-1]
    assert [r["packages"] for r in rows] == [3, 4, 4, 3, 2, 2, 1]
    assert rows[-1]["earlier"] == "none" and rows[-1]["previous"] is None
    assert rows[-1]["changes"] == [{"action": "install", "name": "alpha", "version": "1.0.0", "reason": "explicit",
                                    "protected": False, "default": True}]
    assert rows[0]["changes"] == [{"action": "remove", "name": "beta", "version": "1.0.0"}]
    assert {"action": "pin", "name": "xyz", "version": "1.2.3"} in rows[1]["changes"]
    assert {"action": "default", "name": "xyz", "from": "2.0.0", "to": "1.2.3"} in rows[1]["changes"]
    # Owners' answer 3: one list under two names, in JSON and in human output.
    assert val("transaction", "list") == rows
    human = at("history", json_output=False).stdout.decode()
    assert human == at("transaction", "list", json_output=False).stdout.decode()
    assert f"{ids[-1]} (current) 3 package(s): remove beta@1.0.0" in human, human
    assert human.splitlines()[-1].endswith("(first state)"), human

    # --- Usage errors (exit 2) change nothing.
    before = snapshot(root)
    for args in [["rollback", "g-123"], ["rollback", "latest"], ["rollback", ids[0], ids[1]],
                 ["rollback", "G" + ids[0][1:]], ["history", "x"], ["transaction"], ["transaction", "show"],
                 ["transaction", "list", "x"], ["clean", "x"], ["history", "--dry-run"]]:
        assert error(*args, status=2)["code"] == "usage", args
    assert snapshot(root) == before

    # --- rollback: a NEW state equal to the previous one (answer 1), one step (answer 2).
    dry = val("rollback", "--dry-run")
    assert dry["dry_run"] and not dry["changed"] and dry["would_change"] and dry["restored"] == ids[5]
    assert {"action": "install", "name": "beta", "version": "1.0.0", "reason": "explicit", "protected": False,
            "default": True} in dry["plan"]
    assert snapshot(root) == before
    result = val("rollback")
    assert result["changed"] and result["restored"] == ids[5] and result["generation"] == current()
    assert current() not in ids and packages() == states[5]
    assert record(current()) == {"format": 1, "previous": ids[6]}
    rows = history()
    assert len(rows) == 8 and rows[1]["generation"] == ids[6]
    assert val("check")["ok"]
    rolled = current()
    # The rollback is in the history and can be undone by the next one-step rollback.
    assert val("rollback")["restored"] == ids[6] and packages() == states[6]
    # Any listed state (answer 2); pins, reasons and defaults come back exactly.
    assert val("rollback", ids[0])["restored"] == ids[0] and packages() == states[0]
    assert val("rollback", ids[5])["restored"] == ids[5] and packages() == states[5]
    assert ("xyz", "1.2.3", "explicit", False, True, True) in packages()
    human = at("rollback", ids[3], json_output=False).stdout.decode()
    assert f"rollback to {ids[3]} complete" in human and packages() == states[3], human
    # Rolling back to the current state changes nothing and publishes nothing.
    count = len(generations())
    same = val("rollback", current())
    assert not same["changed"] and not same["would_change"] and same["plan"] == []
    assert len(generations()) == count
    assert val("check")["ok"] and all(val("verify", n)["ok"] for n in ["alpha", "xyz"])
    # A state made by a rollback is a target too; the refusals below start from
    # the state without beta.
    assert val("rollback", rolled)["restored"] == rolled and packages() == states[5]
    assert val("rollback", ids[6])["changed"] and packages() == states[6]

    # --- Refusals: each leaves every byte unchanged.
    def refused(args, code, **kw):
        before = snapshot(root)
        e = error(*args, **kw)
        assert e["code"] == code, (args, e)
        assert snapshot(root) == before, args
        return e

    refused(["rollback", "g-" + "0" * 32], "not-found")
    if not ROOT:
        refused(["rollback", "--system"], "permission")
        refused(["clean", "--yes", "--system"], "permission")
    # A generation that was never active (an interrupted install) is not a state.
    saved = scratch / "history-saved"
    shutil.copytree(root, saved, symlinks=True)
    gamma = package("gamma")
    calibration = at("install", gamma, "--key", key, executable=fault)
    labels = [l.split()[2] for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    shutil.rmtree(root)
    shutil.copytree(saved, root, symlinks=True)
    at("install", gamma, "--key", key, executable=fault, status=1,
       environment=dict(env, SPAM_TEST_STEP=str(labels.index("generation-synced") + 1), SPAM_TEST_KILL="0"))
    abandoned = [g for g in generations() if g not in {r["generation"] for r in history()}]
    assert len(abandoned) == 1 and (prof / "generations" / abandoned[0] / "previous.json").exists()
    assert "not listed" in refused(["rollback", abandoned[0]], "not-found")["message"]
    # A dirty active tree refuses like every mutation.
    extra = prof / "current/tree/bin/user-data"
    extra.write_bytes(b"keep")
    refused(["rollback", ids[5]], "modified")
    refused(["clean", "--yes"], "modified")
    extra.unlink()
    # The target state's store object is missing or modified.
    db5 = json.loads((prof / "generations" / ids[5] / "database.json").read_text())
    beta_object = root / "store" / next(p["archive"] for p in db5["packages"] if p["name"] == "beta")
    beta_object.rename(scratch / "history-moved")
    assert "store object of beta@1.0.0" in refused(["rollback", ids[5]], "not-found")["message"]
    (scratch / "history-moved").rename(beta_object)
    stored = beta_object / "root/bin/beta"
    data = stored.read_bytes()
    stored.write_bytes(b"changed")
    refused(["rollback", ids[5]], "modified")
    stored.write_bytes(data)
    # The scope lock is held: busy for history, rollback and clean.
    with (root / ".lock").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        for args in [["rollback"], ["clean", "--yes"], ["history"]]:
            refused(args, "busy")
    # Damaged history records refuse history, rollback and clean.
    previous = prof / "generations" / ids[2] / "previous.json"
    good = previous.read_bytes()
    for bad in [b"{", b'{"format":2,"previous":null}', b'{"format":1,"previous":"g-1"}',
                b'{"format":1,"previous":null,"x":1}', b'[]', b" " * 300,
                json.dumps({"format": 1, "previous": current()}).encode()]:
        previous.write_bytes(bad)
        for args in [["history"], ["rollback", ids[0]], ["clean", "--yes"]]:
            assert error(*args)["code"] == "invalid", (bad, args)
    # A refused link in the history is `invalid` and names the path (review P3-1).
    (scratch / "history-outside-record").write_bytes(good)
    previous.unlink()
    previous.symlink_to(scratch / "history-outside-record")
    for args in [["history"], ["rollback", ids[0]], ["clean", "--yes"]]:
        e = refused(args, "invalid")
        assert f"profiles/default/generations/{ids[2]}/previous.json" in e["message"], (args, e)
    previous.unlink()
    previous.write_bytes(good)
    previous.chmod(file_mode)
    # A listed generation replaced by a link to an identical copy elsewhere.
    listed = prof / "generations" / ids[2]
    elsewhere = scratch / "history-outside-generation"
    listed.rename(elsewhere)
    listed.symlink_to(elsewhere)
    for args in [["history"], ["rollback", ids[0]], ["rollback", ids[4]], ["clean", "--yes"]]:
        e = refused(args, "invalid")
        assert f"profiles/default/generations/{ids[2]} " in e["message"], (args, e)
    listed.unlink()
    elsewhere.rename(listed)
    assert len(history()) == 14
    # A damaged listed state (its database missing, unreadable or invalid) refuses
    # history, rollback (also to states on either side of it) and clean, as a
    # damaged record does: nothing is hidden, rolled back across or removed
    # (D-131, review P3-2).
    database = listed / "database.json"
    good_db = database.read_bytes()
    for label, damage in [("missing", lambda: database.unlink()),
                          ("garbage", lambda: database.write_bytes(b"{")),
                          ("another state's", lambda: database.write_bytes(
                              (prof / "generations" / ids[3] / "database.json").read_bytes()))]:
        damage()
        for args in [["history"], ["transaction", "list"], ["rollback"], ["rollback", "--dry-run", ids[0]],
                     ["rollback", ids[4]], ["clean", "--yes"], ["clean", "--dry-run", "--yes"]]:
            e = refused(args, "invalid")
            assert f"profiles/default/generations/{ids[2]}" in e["message"], (label, args, e)
        if database.exists():
            database.unlink()
        database.write_bytes(good_db)
        database.chmod(file_mode)
    assert len(history()) == 14
    # A generation made before history was recorded ends the list ("unrecorded").
    head = prof / "generations" / current() / "previous.json"
    good = head.read_bytes()
    head.unlink()
    rows = val("history")
    assert len(rows) == 1 and rows[0]["earlier"] == "unrecorded" and rows[0]["changes"] is None
    assert "before history existed" in refused(["rollback"], "not-found")["message"]
    refused(["rollback", ids[0]], "not-found")
    head.write_bytes(good)
    head.chmod(file_mode)
    # The first state has nothing before it.
    val("profile", "create", "work")
    val("install", beta, "--key", key, profile="work")
    assert "first state" in refused(["rollback"], "not-found", profile="work")["message"]
    # Profiles are independent: a rollback in one changes no other.
    default_before = packages()
    val("install", alpha, "--key", key, profile="work")
    assert val("rollback", profile="work")["changed"]
    assert packages(profile="work") == [("beta", "1.0.0", "explicit", False, True, False)]
    assert packages() == default_before and len(history(profile="work")) == 3

    # --- clean keeps the current state and the 3 before it (answer 4, D-131).
    rows = history()
    total = len(rows)
    keep, remove = [r["generation"] for r in rows[:4]], [r["generation"] for r in rows[4:]]
    work_before = snapshot(root / "profiles/work")
    store_before = snapshot(root / "store")
    e = refused(["clean"], "confirm")
    assert f"{len(remove)} earlier state(s)" in e["message"], e
    refused(["clean", "--dry-run"], "confirm")
    before = snapshot(root)
    dry = val("clean", "--dry-run", "--yes")
    assert dry["dry_run"] and dry["would_change"] and not dry["changed"]
    assert dry["plan"] == [{"action": "remove-state", "generation": g} for g in reversed(remove)]
    assert dry["kept"] == keep and dry["unlisted"] == abandoned and dry["generation"] == current()
    assert snapshot(root) == before
    done = val("clean", "--yes")
    assert done["changed"] and done["plan"] == dry["plan"] and done["kept"] == keep
    rows = history()
    assert [r["generation"] for r in rows] == keep
    assert rows[-1]["earlier"] == "removed" and rows[-1]["changes"] is None and rows[-1]["previous"] == remove[0]
    assert generations() == sorted(keep + abandoned), generations()
    assert snapshot(root / "store") == store_before and snapshot(root / "profiles/work") == work_before
    assert val("check")["ok"] and val("verify", "alpha")["ok"]
    # "removed" is said only when the earlier generation directory is gone.
    human = at("history", json_output=False).stdout.decode()
    assert f"(the earlier state {remove[0]} no longer exists)" in human and "by spam clean" not in human, human
    assert not val("clean")["changed"] and not val("clean", "--yes")["would_change"]
    refused(["rollback", remove[0]], "not-found")
    # The current state's previous generation directory is gone.
    aside = scratch / "history-aside"
    (prof / "generations" / keep[1]).rename(aside)
    e = refused(["rollback"], "not-found")
    assert e["message"] == f"the state before {keep[0]} ({keep[1]}) no longer exists", e
    assert [r["earlier"] for r in val("history")] == ["removed"]
    aside.rename(prof / "generations" / keep[1])
    # The last kept state cannot step back further: its previous state is gone.
    for g in keep[1:]:
        assert val("rollback", g)["changed"]
    val("rollback", keep[0])
    assert packages() == states[6]
    print(f"spam-core: history: {total} states listed, clean removed {len(remove)}", flush=True)

    hostile_trees(c, at, val, error, history, generations, current, package, key)
    links(c, package, key)
    rollback_matrix(c, at, val, history, packages, package, key)
    clean_matrix(c, at, val, history, generations, package, key)
    clean_finish_matrix(c, at, val, history, generations, package, key)
    oversized(c, val, error, package, key)
    shutil.rmtree(saved)


def hostile_trees(c, at, val, error, history, generations, current, package, key):
    """clean removes only SPAM's own generation directories: before anything is
    removed every entry is checked (owner, type, file system, expected names),
    links are removed and never followed, and a refusal removes nothing."""
    scratch, snapshot, ROOT = c["scratch"], c["snapshot"], c["ROOT"]
    # Built at the path every case uses: tree links name the state path.
    base = scratch / "history-hostile-base"
    case_root = scratch / "history-hostile"
    for name in ["ha", "hb", "hc", "hd", "he", "hf"]:
        val("install", package(name), "--key", key, state=case_root)
    rows = val("history", state=case_root)
    assert len(rows) == 6
    shutil.copytree(case_root, base, symlinks=True)
    oldest, second = rows[-1]["generation"], rows[-2]["generation"]
    outside = scratch / "history-outside"
    outside.mkdir()
    (outside / "keep").write_bytes(b"outside data")
    (outside / "dir").mkdir()

    def listing(path):
        """Like snapshot(), but never opens a FIFO (snapshot reads every file)."""
        out = []
        for p in sorted(path.rglob("*")):
            st = os.lstat(p)
            out.append((str(p.relative_to(path)), st.st_mode, st.st_ino,
                        os.readlink(p) if stat.S_ISLNK(st.st_mode) else
                        p.read_bytes() if stat.S_ISREG(st.st_mode) else None))
        return out

    def case(label, damage, refused=True, check=None):
        if case_root.exists():
            shutil.rmtree(case_root)
        shutil.copytree(base, case_root, symlinks=True)
        gens = case_root / "profiles/default/generations"
        # The undamaged copy is a sound state: each refusal comes from the damage.
        assert val("check", state=case_root)["ok"] and len(val("history", state=case_root)) == 6, label
        damage(gens)
        before = listing(case_root) if refused else None
        outside_before = snapshot(outside)
        r = at("clean", "--yes", state=case_root, status=1 if refused else 0)
        if refused:
            assert listing(case_root) == before, label
        if check:
            check(gens, r)
        assert snapshot(outside) == outside_before and (outside / "keep").read_bytes() == b"outside data", label
        return r

    def mkfifo(p):
        os.mkfifo(p)

    def code(expected):
        def check(gens, r):
            assert json.loads(r.stderr)["error"]["code"] == expected, r.stderr
        return check

    case("a regular file inside tree/", lambda g: (g / oldest / "tree/bin/planted").write_bytes(b"x"),
         check=code("modified"))
    case("a FIFO inside aliases/", lambda g: mkfifo(g / oldest / "aliases/fifo"), check=code("modified"))
    case("an unexpected entry at a generation's top", lambda g: (g / oldest / "notes").mkdir(),
         check=code("modified"))
    case("an unexpected entry in generations/", lambda g: (g / "stray").write_bytes(b"x"), check=code("modified"))

    def to_link(g):
        shutil.rmtree(g / oldest)
        (g / oldest).symlink_to(outside)
    case("a generation replaced by a link to another directory", to_link, check=code("invalid"))

    def to_file(g):
        shutil.rmtree(g / oldest)
        (g / oldest).write_bytes(b"x")
    case("a generation replaced by a file", to_file, check=code("invalid"))

    def hardlink(g):
        (g / oldest / "database.json").unlink()
        os.link(outside / "keep", g / oldest / "database.json")
    case("a hard-linked database.json", hardlink)

    def tree_link(g):
        (g / oldest / "tree").rename(g / oldest / "tree.old")
        (g / oldest / "tree").symlink_to(outside)
        shutil.rmtree(g / oldest / "tree.old")
    case("tree/ replaced by a link to another directory", tree_link, check=code("modified"))
    if ROOT:
        def foreign(g):
            os.chown(g / oldest / "tree/bin", 4242, 4242, follow_symlinks=False)
        case("an entry owned by another user", foreign, check=code("modified"))
        case("a generation owned by another user",
             lambda g: os.chown(g / oldest, 4242, 4242, follow_symlinks=False))
    else:
        # Not a root skip: an ordinary user cannot create entries owned by another
        # user. CI's root run of `make check` covers these two cases.
        print("spam-core: history: foreign-owner clean cases need root (CI's root run covers them)", flush=True)

    # Allowed: links into other directories are removed, never followed; package
    # directories without the owner's write bit are removed.
    def links_and_modes(g):
        (g / oldest / "tree/bin/out").symlink_to(outside)
        (g / oldest / "tree/bin/outfile").symlink_to(outside / "keep")
        (g / oldest / "tree/bin").chmod(0o500)
        (g / second / "aliases/loop").symlink_to("loop")

    def removed(gens, r):
        out = json.loads(r.stdout)
        assert out["changed"] and not (gens / oldest).exists() and not (gens / second).exists()
        assert sorted(p.name for p in gens.iterdir()) == sorted(out["kept"])
    case("links to other directories and read-only directories", links_and_modes, refused=False, check=removed)

    # An interrupted clean left a retired directory: the next clean finishes it
    # (its links are removed, not followed).
    def retired(g):
        (g / oldest).rename(g / (".clean-" + oldest))
        (g / (".clean-" + oldest) / "tree/bin/out").symlink_to(outside)
        (g / (".clean-" + oldest) / "database.json").unlink()

    def finished(gens, r):
        out = json.loads(r.stdout)
        assert out["plan"][0] == {"action": "finish-removal", "generation": oldest}, out
        assert not any(p.name.startswith(".clean-") for p in gens.iterdir())
    case("an interrupted removal", retired, refused=False, check=finished)
    case("a retired directory with a regular file below tree/",
         lambda g: (retired(g), (g / (".clean-" + oldest) / "tree/bin/x").write_bytes(b"x")),
         check=code("modified"))
    shutil.rmtree(case_root)
    shutil.rmtree(base)
    c["matrix"].append("clean refusals on hostile generation trees: links, files, FIFOs, hard links, "
                       "unexpected entries" + (", foreign owners" if ROOT else ""))


def links(c, package, key):
    """~/.local/bin follows a rollback like any other generation switch; a
    foreign entry at a name the rollback newly provides refuses it unchanged."""
    invoke, env, scratch, snapshot = c["invoke"], c["env"], c["scratch"], c["snapshot"]
    home = scratch / "history-home"
    home.mkdir(mode=0o700)
    henv = dict(env, HOME=str(home))
    user = ["--user"] if c["ROOT"] else []
    bindir = home / ".local/bin"
    default = home / ".local/share/spam/profiles/default"

    def mine(*args, status=0):
        r = invoke([*args, *user, "--json"], status=status, environment=henv, add_root=False)
        return json.loads(r.stdout if status == 0 else r.stderr)

    mine("install", package("zeta"), "--key", key)
    mine("install", package("eta"), "--key", key)
    assert sorted(p.name for p in bindir.iterdir()) == ["eta", "zeta"]
    out = mine("rollback")
    assert {"action": "unlink", "name": "eta", "path": f"{bindir}/eta"} in out["plan"], out
    assert sorted(p.name for p in bindir.iterdir()) == ["zeta"]
    (bindir / "eta").write_bytes(b"the user's own file")
    before = snapshot(home)
    assert mine("rollback", status=1)["error"]["code"] == "conflict"
    assert snapshot(home) == before
    (bindir / "eta").unlink()
    mine("rollback")
    assert os.readlink(bindir / "eta") == f"{default}/current/tree/bin/eta"
    assert mine("check")["ok"]


def rollback_matrix(c, at, val, history, packages, package, key):
    """An error and a SIGKILL at every rollback checkpoint leave the previous
    state active (or the new one, after the commit), the database consistent
    and the history a chain; a retry finishes the rollback."""
    invoke, env, scratch, fault = c["invoke"], c["env"], c["scratch"], c["fault"]
    state = scratch / "history-rollback-fault"
    saved = scratch / "history-rollback-saved"
    val("install", package("ra"), "--key", key, state=state)
    val("install", package("rb"), "--key", key, state=state)
    val("install", package("rc"), "--key", key, state=state)
    target = val("history", state=state)[1]["generation"]
    shutil.copytree(state, saved, symlinks=True)

    def restore():
        shutil.rmtree(state)
        shutil.copytree(saved, state, symlinks=True)

    def observe():
        assert val("check", state=state)["ok"]
        rows = history(state=state)
        return (tuple(packages(state=state)), len(rows))

    old = observe()
    calibration = at("rollback", executable=fault, state=state)
    found = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    new = observe()
    assert new[1] == old[1] + 1 and new[0] != old[0]
    assert len(found) == 12 and sum(l.endswith(" alias-tree-written") for l in found) == 2, found
    print(f"spam-core: testing rollback, {len(found)} checkpoints", flush=True)
    for number in range(1, len(found) + 1):
        for killed in [False, True]:
            restore()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            at("rollback", executable=fault, state=state, environment=injected, status=-9 if killed else 1)
            seen = observe()
            assert seen in [old, new], (number, killed, seen)
            if seen == old:
                assert val("rollback", target, state=state)["restored"] == target
            assert observe() == new, (number, killed)
    restore()
    shutil.rmtree(saved)
    c["matrix"].append(f"rollback: {len(found)} checkpoints, error and SIGKILL at each")


def clean_matrix(c, at, val, history, generations, package, key):
    """An error and a SIGKILL at every clean checkpoint leave the current state
    and the kept states untouched, the history a chain, and at most the states
    being removed partly gone; the next clean finishes the removal."""
    env, scratch, fault = c["env"], c["scratch"], c["fault"]
    state = scratch / "history-clean-fault"
    saved = scratch / "history-clean-saved"
    for name in ["ca", "cb", "cc", "cd", "ce", "cf", "cg"]:
        val("install", package(name), "--key", key, state=state)
    rows = history(state=state)
    keep = [r["generation"] for r in rows[:4]]
    remove = [r["generation"] for r in rows[4:]]
    shutil.copytree(state, saved, symlinks=True)

    def restore():
        shutil.rmtree(state)
        shutil.copytree(saved, state, symlinks=True)

    calibration = at("clean", "--yes", executable=fault, state=state)
    found = [l.split()[2] for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    # generation-emptying: inside the removal of one generation, after its first
    # entry is gone (review P3-6a: a removal in place, without the rename, would
    # leave a listed, incomplete state here).
    assert found == ["locked", "checked"] + ["generation-retired", "generation-emptying",
                                             "generation-removed"] * 3, found
    print(f"spam-core: testing clean, {len(found)} checkpoints", flush=True)
    for number in range(1, len(found) + 1):
        for killed in [False, True]:
            restore()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            at("clean", "--yes", executable=fault, state=state, environment=injected, status=-9 if killed else 1)
            assert val("check", state=state)["ok"], (number, killed)
            listed = [r["generation"] for r in history(state=state)]
            # Oldest first: what is left is always the newest part of the chain.
            assert listed[:4] == keep and listed[4:] == remove[:len(listed) - 4], (number, killed, listed)
            gens = state / "profiles/default/generations"
            for g in listed:
                assert {"database.json", "previous.json", "tree", "aliases"} <= {p.name for p in (gens / g).iterdir()}, \
                    (number, killed, g)
            val("clean", "--yes", state=state)
            assert [r["generation"] for r in history(state=state)] == keep
            assert generations(state=state) == sorted(keep), (number, killed)
    restore()
    shutil.rmtree(saved)
    c["matrix"].append(f"clean: {len(found)} checkpoints, error and SIGKILL at each")


def clean_finish_matrix(c, at, val, history, generations, package, key):
    """Clean's finish loop for retired `.clean-g-...` directories: an error and
    a SIGKILL at every checkpoint leave the history a chain, `check` passing and
    at most the states being removed partly gone; the next clean finishes the
    retired directory and the remaining removals, leaving exactly the kept
    generations."""
    env, scratch, fault = c["env"], c["scratch"], c["fault"]
    state = scratch / "history-clean-finish-fault"
    saved = scratch / "history-clean-finish-saved"
    for name in ["fa", "fb", "fc", "fd", "fe", "ff", "fg"]:
        val("install", package(name), "--key", key, state=state)
    rows = history(state=state)
    keep = [r["generation"] for r in rows[:4]]
    remove = [r["generation"] for r in rows[4:]]
    gens = state / "profiles/default/generations"
    retired_id = remove.pop()  # oldest state, retired first by clean
    retired = gens / (".clean-" + retired_id)
    # Partly emptied as an interrupted clean leaves it: the generation is
    # renamed, aliases/ and database.json are gone, and directories already
    # opened for removal are 0700; previous.json and tree/ remain.
    (gens / retired_id).rename(retired)
    shutil.rmtree(retired / "aliases")
    (retired / "database.json").unlink()
    for path in [retired, retired / "tree", retired / "tree/bin"]:
        path.chmod(0o700)
    assert [r["generation"] for r in history(state=state)] == keep + remove
    dry = val("clean", "--dry-run", "--yes", state=state)
    assert dry["plan"] == [{"action": "finish-removal", "generation": retired_id}] + [
        {"action": "remove-state", "generation": g} for g in reversed(remove)], dry
    assert dry["kept"] == keep and val("check", state=state)["ok"]
    shutil.copytree(state, saved, symlinks=True)

    def restore():
        shutil.rmtree(state)
        shutil.copytree(saved, state, symlinks=True)

    calibration = at("clean", "--yes", executable=fault, state=state)
    found = [l.split()[2] for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    # The finish loop runs before the removal loop: generation-emptying and
    # generation-removed for the retired directory, with no generation-retired.
    assert found == ["locked", "checked", "generation-emptying", "generation-removed"] + [
        "generation-retired", "generation-emptying", "generation-removed"] * len(remove), found
    print(f"spam-core: testing clean finish loop, {len(found)} checkpoints", flush=True)
    for number in range(1, len(found) + 1):
        for killed in [False, True]:
            restore()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            at("clean", "--yes", executable=fault, state=state, environment=injected, status=-9 if killed else 1)
            assert val("check", state=state)["ok"], (number, killed)
            listed = [r["generation"] for r in history(state=state)]
            assert listed[:4] == keep and listed[4:] == remove[:len(listed) - 4], (number, killed, listed)
            gens = state / "profiles/default/generations"
            for g in listed:
                assert {"database.json", "previous.json", "tree", "aliases"} <= {p.name for p in (gens / g).iterdir()}, \
                    (number, killed, g)
            # Checkpoints 3 and 4 are the finish loop's: after the emptying the
            # retired directory is still there (with tree/ left), after the
            # removal it is gone.
            retired_path = gens / (".clean-" + retired_id)
            assert retired_path.exists() == (number <= 3), (number, killed)
            if number == 3:
                assert (retired_path / "tree/bin/fa").is_symlink() and "previous.json" not in os.listdir(retired_path), \
                    (number, killed)
            val("clean", "--yes", state=state)
            assert [r["generation"] for r in history(state=state)] == keep
            assert generations(state=state) == sorted(keep), (number, killed)
    restore()
    shutil.rmtree(saved)
    c["matrix"].append(f"clean finish loop: {len(found)} checkpoints, error and SIGKILL at each")


def oversized(c, val, error, package, key):
    """clean reads at most 32,768 entries of generations/ (the shared directory
    reader's bound): one more refuses clean with a message saying so, while
    history and check still work (review P3-5)."""
    state = c["scratch"] / "history-oversized"
    for name in ["oa", "ob"]:
        val("install", package(name), "--key", key, state=state)
    gens = state / "profiles/default/generations"
    have = len(list(gens.iterdir()))
    # Empty generation-named directories, as interrupted operations leave.
    for i in range(32_769 - have):
        os.mkdir(gens / f"g-{i:032x}", 0o700)
    for args in [["clean", "--yes"], ["clean", "--dry-run", "--yes"]]:
        e = error(*args, state=state)
        assert e["code"] == "invalid" and "32,768" in e["message"] and "nothing was removed" in e["message"], e
    assert len(val("history", state=state)) == 2 and val("check", state=state)["ok"]
    assert len(list(gens.iterdir())) == 32_769
    shutil.rmtree(state)
    c["matrix"].append("clean above 32,768 generation entries: refused with the limit named")
