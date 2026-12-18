"""Stage 8 #9 part 4 integration (D-130), invoked only by the BUILD-confined
spam-core runner after the publishing suite. `spam repo unpublish` through the
real `spam`: usage errors; one version, several packages and every version
(`--all-versions`); the removal record and its reason; the archive kept; the
never-again rule against `repo publish`; the dependents rule and
`--ignore-dependents`; the half-signed flow finished by `repo sign`; what a
client that installed the removed package sees; `repo clean` deleting only the
removed archives; error and self-SIGKILL at every
checkpoint, after which a client sees the complete old or new release and
`repo sign` finishes it. Uses the publishing suite's helpers (`Pub`). Every path
is under BUILD/test/spam-core.
"""
import hashlib
import json
import shutil
from runpy import run_path


def setup(c):
    helpers = run_path(str(c["root"] / "scripts/tests/spam-publish-test.py"))
    p = helpers["Pub"](c)
    directory = p.base / "unpublish-repo"
    digest = p.create(directory)
    archives = {
        "libgreet1": p.archive("libgreet", "1.0.0", path="lib/greet1"),
        "libgreet2": p.archive("libgreet", "2.0.0", path="lib/greet2"),
        "hello": p.archive("hello", dependency="libgreet@>=2.0.0"),
        "app1": p.archive("app", "1.0.0", path="bin/app1"),
        "app2": p.archive("app", "2.0.0", path="bin/app2"),
    }
    p.publish(directory, digest, list(archives.values()))
    return p, directory, digest, archives, helpers


def unpublish_args(p, directory, digest, *operands, reason="withdrawn", extra=(), keys=("targets", "snapshot", "timestamp")):
    args = ["repo", "unpublish", directory, *operands, "--root-sha256", digest]
    if reason is not None:
        args += ["--reason", reason]
    for r in ("targets", "snapshot", "timestamp"):
        if r in keys:
            args += ["--expires", f"{r}={p.far}"]
    for k in keys:
        args += ["--signing-key", p.key(k)]
    return [*args, *extra]


def usage(p, directory, digest, snapshot):
    """Usage errors (exit 2) change nothing."""
    before = snapshot(directory)
    for args in (
        unpublish_args(p, directory, digest, "app@1.0.0", reason=None),
        unpublish_args(p, directory, digest, "app"),
        unpublish_args(p, directory, digest, "app@1.0.0", extra=("--all-versions",)),
        unpublish_args(p, directory, digest, "app@1.0.0", "app@1.0.0"),
        unpublish_args(p, directory, digest, "app@>=1"),
        unpublish_args(p, directory, digest, "app@1.0.0", reason=""),
        unpublish_args(p, directory, digest, "app@1.0.0", reason="two\nlines"),
        unpublish_args(p, directory, digest, "app@1.0.0", extra=("--expires", f"root={p.far}")),
        unpublish_args(p, directory, digest, "app@1.0.0", extra=("--user",)),
        ["repo", "unpublish", directory, "app@1.0.0", "--reason", "x", "--expires", f"targets={p.far}",
         "--signing-key", p.key("targets")],
    ):
        assert p.error(*args, status=2)["code"] == "usage", args
    assert snapshot(directory) == before


def basics(p, directory, digest, archives):
    """One version, the record, the kept archive, never again, dependents."""
    state = p.client("unpublish")
    p.cval(state, "repo", "add", "main", directory, "--root-sha256", digest)
    # The client installs app 1.0.0 (and libgreet 1.0.0) before the removal.
    assert p.cval(state, "install", "app@1.0.0")["changed"]
    assert p.cval(state, "install", "libgreet@1.0.0")["changed"]
    assert p.cval(state, "check")["unpublished"] == []
    assert p.cval(state, "info", "app")["removal"] is None
    out = p.value(*unpublish_args(p, directory, digest, "app@1.0.0", reason="broken build \u202e"))
    assert out["committed"] and [(g["name"], g["version"], g["reason"]) for g in out["unpublished"]] == [
        ("app", "1.0.0", "broken build \u202e")], out
    sha = hashlib.sha256(archives["app1"].read_bytes()).hexdigest()
    assert out["unpublished"][0]["sha256"] == sha and out["added"] == [], out
    assert (directory / f"packages/{sha}.slpkg").exists(), "the archive stays until spam repo clean"
    human = p.spam(*unpublish_args(p, directory, digest, "app@2.0.0", reason="bidi \u202e text"), status=None)
    assert human.returncode == 0 and b"\\u{202e}" in human.stdout and "\u202e".encode() not in human.stdout, human.stdout
    # Owners' answer 158.b: the update that makes it disappear warns.
    rows = p.cval(state, "update")
    assert [(g["name"], g["version"], g["reason"], g["profile"]) for g in rows[0]["disappeared"]] == [
        ("app", "1.0.0", "broken build \u202e", "default")], rows
    assert p.cval(state, "update")[0]["disappeared"] == [], "only the update in which it disappears warns"
    versions = p.cval(state, "search", "app")["results"]
    assert versions == [], versions
    # A client without it can no longer install it (this one has it: no change).
    fresh = p.client("unpublish-fresh")
    p.cval(fresh, "repo", "add", "main", directory, "--root-sha256", digest)
    assert p.cerr(fresh, "install", "app@1.0.0")["code"] == "not-found"
    assert p.cerr(fresh, "install", "app")["code"] == "not-found"
    # Import names every missing listed package, including one its repository removed.
    listed = p.base / "import-missing.txt"
    listed.write_bytes(b"# spam export 1\naaa@1.0.0\napp@1.0.0\n")
    listed.chmod(0o600)
    error = p.cerr(fresh, "import", listed)
    assert error["code"] == "not-found" and error["message"].startswith("nothing was imported:"), error
    assert "aaa@1.0.0" in error["message"] and "app@1.0.0" in error["message"], error
    assert "repository main removed every version of it: 1.0.0 (broken build" in error["message"], error
    # Answer 155.b: check warns (and passes); the package stays installed.
    checked = p.cval(state, "check")
    assert checked["ok"] and [(g["name"], g["reason"]) for g in checked["unpublished"]] == [("app", "broken build \u202e")], checked
    assert any("no longer offers it" in w for w in checked["warnings"]), checked
    plain = p.c["invoke"](["check", "--root", state], add_root=False).stdout
    assert b"warning: app 1.0.0" in plain and b"\\u{202e}" in plain and "\u202e".encode() not in plain, plain
    # Answer 161.b: info shows the reason, for the installed version and by name.
    info = p.cval(state, "info", "app")
    assert info["removal"] == {"repository": "main", "reason": "broken build \u202e"}, info
    assert p.cval(state, "info", "libgreet")["removal"] is None
    # A damaged repository list leaves the installed package's info usable, with
    # the optional removal annotation unknown.
    repo_list = state / "repositories/list.json"
    saved_list = repo_list.read_text()
    repo_list.write_text("{")
    try:
        broken = p.cval(state, "info", "app")
        assert broken["name"] == "app" and broken["version"] == "1.0.0" and broken["removal"] is None, broken
    finally:
        repo_list.write_text(saved_list)
    # Doctor passes check's unpublished warning on in its notes, naming the profile.
    doctor = p.cval(state, "doctor")
    expected = ("app 1.0.0 (profile default) is installed from repository main, which no longer offers it "
                "(it was removed from the repository: broken build \u202e); it stays installed")
    assert doctor["ok"] and expected in doctor["notes"], doctor
    error = p.cerr(state, "info", "app@2.0.0")
    assert error["code"] == "not-found" and "repository main removed every version of it" in error["message"] and \
        "1.0.0 (broken build \u202e)" in error["message"], error
    # Stage 8 #12 part 2 meets D-130: outdated and upgrade NAME name the removal
    # as install and info do; the agent's choice (D-134): the status stays
    # not-offered, and nothing is upgraded.
    row = {r["name"]: r for r in p.cval(state, "outdated")["packages"]}["app"]
    assert row["status"] == "not-offered" and row["repository"] == "main" and row["available"] is None \
        and "repository main removed every version of it" in row["message"] and "broken build" in row["message"], row
    plain = p.c["invoke"](["outdated", "--root", state], add_root=False).stdout
    assert b"app 1.0.0 not offered: repository main removed every version of it" in plain, plain
    # The package is installed: the refusal says its repository no longer offers it.
    error = p.cerr(state, "upgrade", "app")
    assert error["code"] == "not-found" and error["message"] == (
        "app is installed, but repository main removed every version of it: 1.0.0 (broken build \u202e), "
        "2.0.0 (bidi \u202e text); a later repository's package of that name is not used"), error
    planned = p.cval(state, "upgrade", "--dry-run")
    assert [u["name"] for u in planned["upgrades"]] == ["libgreet"], planned
    # Issue #206 / D-134 (owner decision 2026-12-16): a full upgrade shows a
    # package whose repository removed every version of it as held, with the
    # removal reason, in JSON and human output, consistent with outdated and
    # upgrade NAME. Names no repository lists are not held (spam-upgrade-test.py).
    removal = ("repository main removed every version of it: 1.0.0 (broken build \u202e), "
               "2.0.0 (bidi \u202e text); a later repository's package of that name is not used")
    assert [h["name"] for h in planned["held"]] == ["app"], planned
    assert planned["held"] == [{
        "name": "app", "installed": "1.0.0", "default": "1.0.0", "pinned": False,
        "from": "main", "repository": "main", "available": None, "status": "not-offered",
        "message": removal,
    }], planned
    plain = p.c["invoke"](["upgrade", "--dry-run", "--root", state], add_root=False).stdout
    assert b"upgrade libgreet 1.0.0 -> 2.0.0 (repository main)" in plain, plain
    escaped = removal.replace("\u202e", "\\u{202e}")
    assert f"held app: {escaped}".encode() in plain, plain
    # Never published again (owners' answer 154.a), also as a rebuilt twin.
    for archive in (archives["app1"], p.archive("app", "1.0.0+rebuild", path="bin/app1b"),
                    p.archive("app", "1.0.0", path="bin/app1c", architecture="aarch64")):
        error = p.error("repo", "publish", directory, archive, "--root-sha256", digest, "--publisher-key", p.publisher,
                        "--expires", f"targets={p.far}", "--signing-key", p.key("targets"))
        assert error["code"] == "exists" and "never published again" in error["message"], error
    assert not (directory / "pending").exists()
    # Dependents (answer 156.a): hello needs libgreet >= 2.0.0.
    error = p.error(*unpublish_args(p, directory, digest, "libgreet@2.0.0"))
    assert error["code"] == "dependency" and "hello 1.0.0" in error["message"], error
    assert p.value(*unpublish_args(p, directory, digest, "libgreet@1.0.0"))["committed"], "nothing needs 1.0.0"
    error = p.error(*unpublish_args(p, directory, digest, "libgreet", extra=("--all-versions",)))
    assert error["code"] == "dependency", error
    out = p.value(*unpublish_args(p, directory, digest, "libgreet", extra=("--all-versions", "--ignore-dependents")))
    assert [g["version"] for g in out["unpublished"]] == ["2.0.0"], out
    error = p.error(*unpublish_args(p, directory, digest, "libgreet", extra=("--all-versions",)))
    assert error["code"] == "not-found" and "removed earlier" in error["message"], error
    assert p.error(*unpublish_args(p, directory, "0" * 64, "hello@1.0.0"))["code"] == "repository"
    rows = p.cval(state, "update")
    assert [(g["name"], g["version"]) for g in rows[0]["disappeared"]] == [("libgreet", "1.0.0")], rows
    assert p.cval(state, "search", "libgreet")["results"] == []
    hello = p.cval(state, "info", "hello")
    assert hello["installed"] is False and hello["removed"] == [], hello
    return state


def cleaning(p, directory, digest, archives, state):
    """`repo clean` (answer 153.c) deletes only the removed archives, once."""
    sha = {k: hashlib.sha256(v.read_bytes()).hexdigest() for k, v in archives.items()}
    assert p.error("repo", "clean", directory, "--root-sha256", digest, "--signing-key", p.key("targets"),
                   status=2)["code"] == "usage"
    assert p.error("repo", "clean", directory, "--root-sha256", "0" * 64)["code"] == "repository"
    out = p.value("repo", "clean", directory, "--root-sha256", digest)
    removed = ("app1", "app2", "libgreet1", "libgreet2")
    assert sorted(out["deleted"]) == sorted(f"packages/{sha[k]}.slpkg" for k in removed) and out["left"] == [], out
    assert all(not (directory / f"packages/{sha[k]}.slpkg").exists() for k in removed)
    assert (directory / f"packages/{sha['hello']}.slpkg").exists(), "a current package's archive stays"
    assert p.value("repo", "clean", directory, "--root-sha256", digest)["deleted"] == []
    assert p.cval(state, "update")[0]["last_update"] == "ok"
    assert [r["name"] for r in p.cval(state, "search", "hello")["results"]] == ["hello"]


def forgotten(p, directory, digest, state):
    """`repo remove --forget` then `repo add`: the fresh state invents no warning
    from the forgotten one; `check` reports what the repository says now."""
    assert {(g["name"], g["version"]) for g in p.cval(state, "check")["unpublished"]} == {
        ("app", "1.0.0"), ("libgreet", "1.0.0")}
    p.cval(state, "repo", "remove", "--forget", "main")
    assert p.cval(state, "check")["unpublished"] == [], "no repository configured: nothing to compare with"
    added = p.cval(state, "repo", "add", "main", directory, "--root-sha256", digest)
    assert added.get("resumed") is not True, added
    rows = p.cval(state, "update")
    assert rows[0]["last_update"] == "ok" and rows[0]["disappeared"] == [], rows
    gone = p.cval(state, "check")["unpublished"]
    assert {(g["name"], g["version"], g["reason"]) for g in gone} == {
        ("app", "1.0.0", "broken build \u202e"), ("libgreet", "1.0.0", "withdrawn")}, gone
    assert p.cval(state, "info", "app")["removal"] == {"repository": "main", "reason": "broken build \u202e"}


def installs(p, directory, digest):
    """An install by name chooses only among versions the repository still offers
    (install::chosen_version): exact, series and bare, without the reason."""
    p.publish(directory, digest, [p.archive("multi", v, path=f"bin/multi-{v}") for v in ("1.0.0", "1.1.0", "2.0.0")])
    assert p.value(*unpublish_args(p, directory, digest, "multi@1.1.0", "multi@2.0.0", reason="multi gone"))["committed"]
    fresh = p.client("unpublish-installs")
    p.cval(fresh, "repo", "add", "main", directory, "--root-sha256", digest)
    for spec in ("multi@2.0.0", "multi@1.1.0", "multi@2", "multi@1.1"):
        error = p.cerr(fresh, "install", spec)
        assert error["code"] == "not-found" and "multi gone" not in error["message"], (spec, error)
    for spec in ("multi@1", "multi"):
        other = p.client("unpublish-installs-" + spec.replace("@", "-"))
        p.cval(other, "repo", "add", "main", directory, "--root-sha256", digest)
        assert p.cval(other, "install", spec)["changed"], spec
        listed = p.cval(other, "list")
        assert "multi" in json.dumps(listed) and "1.0.0" in json.dumps(listed) and "2.0.0" not in json.dumps(listed), (spec, listed)


def two_key(p, directory):
    """A repository whose targets role needs both of two keys."""
    args = ["repo", "create", directory, "--name", "two"]
    for r in ("root", "timestamp", "snapshot"):
        args += ["--role-key", f"{r}={p.pub('u2-' + r)}"]
    args += ["--role-key", f"targets={p.pub('u2-targets-a')}", "--role-key", f"targets={p.pub('u2-targets-b')}",
             "--threshold", "targets=2"]
    for r in ("root", "targets", "snapshot", "timestamp"):
        args += ["--expires", f"{r}={p.far}"]
    for k in ("u2-root", "u2-timestamp", "u2-snapshot", "u2-targets-a", "u2-targets-b"):
        args += ["--signing-key", p.key(k)]
    return p.value(*args)["root_sha256"]


def shadowed(p):
    """Review finding P2-2 (the reviewer's probe 1): a name the first repository
    removed entirely is not taken from a later repository (D-091 decision 7);
    install and info stop with not-found and the reason, search shows it. Only
    the repository that holds a name gives reasons (finding P3-9)."""
    alpha, beta = p.base / "unpublish-alpha", p.base / "unpublish-beta"
    da = p.create(alpha, name="alpha", prefix="sa-")
    db = p.create(beta, name="beta", prefix="sb-")
    p.publish(alpha, da, [p.archive("foo", "1.0.0", path="bin/foo-a"), p.archive("bar", "1.0.0", path="bin/bar-a")], prefix="sa-")
    p.publish(beta, db, [p.archive("foo", "9.9.9", path="bin/foo-b"), p.archive("bar", "2.0.0", path="bin/bar-b"),
                         p.archive("usesfoo", "1.0.0", dependency="foo@>=1.0.0", path="bin/usesfoo")], prefix="sb-")
    state = p.client("unpublish-shadowed")
    p.cval(state, "repo", "add", "alpha", alpha, "--root-sha256", da)
    p.cval(state, "repo", "add", "beta", beta, "--root-sha256", db)
    assert p.cval(state, "info", "foo")["repository"] == "alpha"
    keys = ("sa-targets", "sa-snapshot", "sa-timestamp")
    args = ["repo", "unpublish", alpha, "foo", "--all-versions", "--reason", "malware found", "--root-sha256", da]
    for r in ("targets", "snapshot", "timestamp"):
        args += ["--expires", f"{r}={p.far}"]
    for k in keys:
        args += ["--signing-key", p.key(k)]
    assert p.value(*args)["committed"]
    keys = ("sb-targets", "sb-snapshot", "sb-timestamp")
    args = ["repo", "unpublish", beta, "bar@2.0.0", "--reason", "beta's own reason", "--root-sha256", db]
    for r in ("targets", "snapshot", "timestamp"):
        args += ["--expires", f"{r}={p.far}"]
    for k in keys:
        args += ["--signing-key", p.key(k)]
    assert p.value(*args)["committed"]
    p.cval(state, "update")
    for spec in ("foo", "foo@1.0.0", "foo@9.9.9", "foo@9", "usesfoo"):
        error = p.cerr(state, "install", spec)
        assert error["code"] == "not-found" and "malware found" in error["message"] and "alpha" in error["message"], (spec, error)
    assert p.cval(state, "list") == []
    error = p.cerr(state, "info", "foo")
    assert error["code"] == "not-found" and "malware found" in error["message"] and "alpha" in error["message"], error
    found = p.cval(state, "search", "foo")
    assert [(r["name"], r["version"], r["repository"], r["reason"]) for r in found["removed"]] == [
        ("foo", "1.0.0", "alpha", "malware found")], found
    plain = p.c["invoke"](["search", "foo", "--root", state], add_root=False).stdout
    assert b"malware found" in plain and b"alpha" in plain, plain
    # bar: alpha holds the name, so beta's removal reason is not alpha's business.
    error = p.cerr(state, "info", "bar@2.0.0")
    assert error["code"] == "not-found" and "beta's own reason" not in error["message"], error


def variant(c):
    """Review finding P3-3: a repository made by other tooling drops the x86_64
    entry of an installed version and keeps its aarch64 entry. The package is
    no longer offered for this machine, so update and check report it (with no
    reason: no removal record names it). Uses the repository suite's fixture."""
    s = run_path(str(c["root"] / "scripts/tests/spam-repo-test.py"))["Suite"](c)
    directory = s.base / "repo-variant"
    x86 = s.archive("multiarch", "1.0.0", path="bin/ma-x86")
    arm = s.archive("multiarch", "1.0.0", path="bin/ma-arm", architecture="aarch64")
    roots = s.publish(directory, "main", roots=[s.root()],
                      packages=[(x86, "packages/ma-x86.slpkg"), (arm, "packages/ma-arm.slpkg")])
    state = s.state("variant")
    s.value(state, "repo", "add", "main", directory, "--root-sha256", roots["1"])
    assert s.value(state, "install", "multiarch")["changed"]
    s.publish(directory, "main", packages=[(arm, "packages/ma-arm.slpkg")], version=2)
    rows = s.value(state, "update")
    assert [(g["name"], g["version"], g["reason"]) for g in rows[0]["disappeared"]] == [("multiarch", "1.0.0", None)], rows
    gone = s.value(state, "check")["unpublished"]
    assert [(g["name"], g["reason"]) for g in gone] == [("multiarch", None)], gone


def threshold(p):
    """A removal waits for the second targets key, as a publish does (157.a)."""
    directory = p.base / "unpublish-threshold"
    digest = two_key(p, directory)
    p.publish(directory, digest, [p.archive("solo")], targets="u2-targets-a", prefix="u2-",
              extra=("--signing-key", p.key("u2-targets-b")))
    first = p.error("repo", "unpublish", directory, "solo@1.0.0", "--root-sha256", digest, "--reason", "half",
                    "--expires", f"targets={p.far}", "--signing-key", p.key("u2-targets-a"))
    assert first["code"] == "incomplete" and (directory / "pending").exists(), first
    assert p.error("repo", "clean", directory, "--root-sha256", digest)["code"] == "pending"
    state = p.client("unpublish-threshold")
    p.cval(state, "repo", "add", "two", directory, "--root-sha256", digest)
    assert [r["name"] for r in p.cval(state, "search", "solo")["results"]] == ["solo"]
    done = p.value("repo", "sign", directory, "--root-sha256", digest, "--expires", f"snapshot={p.far}",
                   "--expires", f"timestamp={p.far}", "--signing-key", p.key("u2-targets-b"),
                   "--signing-key", p.key("u2-snapshot"), "--signing-key", p.key("u2-timestamp"))
    assert done["committed"], done
    # Review finding P2-1: the co-signer is shown what the release removes.
    assert [(g["name"], g["version"], g["reason"]) for g in done["unpublished"]] == [("solo", "1.0.0", "half")], done
    p.cval(state, "update")
    assert p.cval(state, "search", "solo")["results"] == []


def swapped(p):
    """Review finding P2-1: holder A starts a targets renewal, makes a removal in
    a copy of the directory and puts its targets file in the renewal's place.
    Holder B, finishing what it believes is a renewal, is shown the removal."""
    directory = p.base / "unpublish-swapped"
    digest = two_key(p, directory)
    p.publish(directory, digest, [p.archive("victim"), p.archive("bystander")], targets="u2-targets-a", prefix="u2-",
              extra=("--signing-key", p.key("u2-targets-b")))
    renewal = p.error("repo", "sign", directory, "--root-sha256", digest, "--expires", f"targets={p.far}",
                      "--signing-key", p.key("u2-targets-a"))
    assert renewal["code"] == "incomplete", renewal
    copy = p.base / "unpublish-swapped-copy"
    shutil.copytree(directory, copy)
    shutil.rmtree(copy / "pending")
    planted = p.error("repo", "unpublish", copy, "victim@1.0.0", "--root-sha256", digest, "--reason",
                      "planted by holder A", "--expires", f"targets={p.far}", "--signing-key", p.key("u2-targets-a"))
    assert planted["code"] == "incomplete", planted
    assert (copy / "pending/plan.json").read_bytes() == (directory / "pending/plan.json").read_bytes()
    (directory / "pending/targets.json").write_bytes((copy / "pending/targets.json").read_bytes())
    look = p.spam("repo", "sign", directory, "--root-sha256", digest, status=None)
    assert b"victim 1.0.0" in look.stdout and b"planted by holder A" in look.stdout, look.stdout
    done = p.value("repo", "sign", directory, "--root-sha256", digest, "--expires", f"snapshot={p.far}",
                   "--expires", f"timestamp={p.far}", "--signing-key", p.key("u2-targets-b"),
                   "--signing-key", p.key("u2-snapshot"), "--signing-key", p.key("u2-timestamp"))
    assert done["committed"] and [(g["name"], g["version"], g["reason"]) for g in done["unpublished"]] == [
        ("victim", "1.0.0", "planted by holder A")], done


def names(p, state):
    """Every package a client's repositories offer, as "NAME VERSION"."""
    return {r["name"] + " " + r["version"] for r in p.cval(state, "search", "for publishing tests")["results"]}


def matrix(p, helpers):
    """Error and self-SIGKILL at every checkpoint of unpublish."""
    c = p.c
    directory = p.base / "unpublish-matrix-base"
    digest = p.create(directory)
    p.publish(directory, digest, [p.archive("gone"), p.archive("stays")])
    work = p.base / "unpublish-matrix"
    client = p.client("unpublish-matrix")
    args = unpublish_args(p, work, digest, "gone@1.0.0", reason="matrix")

    def reset():
        for path in (work, client):
            if path.exists():
                shutil.rmtree(path)
        shutil.copytree(directory, work)
        p.cval(client, "repo", "add", "main", work, "--root-sha256", digest)

    reset()
    calibration = p.spam(*args, executable=c["fault"])
    steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
    assert [s.split()[-1] for s in steps] == ["pending-written", "targets-written", "snapshot-written",
                                              "timestamp-written", "pending-retired", "pending-removed"], steps
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            reset()
            env = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            p.spam(*args, executable=c["fault"], status=-9 if killed else 1, environment=env)
            assert p.cval(client, "repo", "update")[0]["last_update"] == "ok", (number, killed)
            assert names(p, client) in ({"gone 1.0.0", "stays 1.0.0"}, {"stays 1.0.0"}), (number, killed)
            finish = p.spam("repo", "sign", work, "--root-sha256", digest, "--json", status=None)
            if finish.returncode != 0:
                assert json.loads(finish.stderr)["error"]["code"] == "usage", (number, killed, finish.stderr)
            assert not (work / "pending").exists(), (number, killed)
            p.cval(client, "repo", "update")
            assert names(p, client) == {"stays 1.0.0"}, (number, killed)
    return f"unpublish: {len(steps)} checkpoints, error and SIGKILL at each"


def clean_matrix(p):
    """Review finding P3-7: error and self-SIGKILL at every checkpoint of
    `repo clean`; a later run deletes what is left and clients are unaffected."""
    c = p.c
    directory = p.base / "unpublish-clean-matrix-base"
    digest = p.create(directory)
    archives = [p.archive(n) for n in ("cone", "ctwo", "cthree")]
    p.publish(directory, digest, archives)
    assert p.value(*unpublish_args(p, directory, digest, "cone@1.0.0", "ctwo@1.0.0", reason="matrix"))["committed"]
    sha = [hashlib.sha256(a.read_bytes()).hexdigest() for a in archives]
    work = p.base / "unpublish-clean-matrix"
    client = p.client("unpublish-clean-matrix")
    args = ["repo", "clean", work, "--root-sha256", digest]

    def reset():
        for path in (work, client):
            if path.exists():
                shutil.rmtree(path)
        shutil.copytree(directory, work)
        p.cval(client, "repo", "add", "main", work, "--root-sha256", digest)

    reset()
    calibration = p.spam(*args, executable=c["fault"])
    steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
    assert [s.split()[-1] for s in steps] == ["archive-removed", "archive-removed"], steps
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            reset()
            env = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            p.spam(*args, executable=c["fault"], status=-9 if killed else 1, environment=env)
            gone = [not (work / f"packages/{h}.slpkg").exists() for h in sha]
            assert gone == [True] * number + [False] * (3 - number), (number, killed, gone)
            assert p.cval(client, "repo", "update")[0]["last_update"] == "ok", (number, killed)
            assert names(p, client) == {"cthree 1.0.0"}, (number, killed)
            rest = p.value(*args)
            assert len(rest["deleted"]) == 2 - number and rest["left"] == [], (number, killed, rest)
            assert not (work / f"packages/{sha[1]}.slpkg").exists() and (work / f"packages/{sha[2]}.slpkg").exists()
            assert not any(e.name.startswith(".tmp") for e in (work / "packages").iterdir()), (number, killed)
    return f"repo clean: {len(steps)} checkpoints, error and SIGKILL at each"


def test(c):
    p, directory, digest, archives, helpers = setup(c)
    usage(p, directory, digest, helpers["snapshot"])
    state = basics(p, directory, digest, archives)
    cleaning(p, directory, digest, archives, state)
    forgotten(p, directory, digest, state)
    installs(p, directory, digest)
    threshold(p)
    swapped(p)
    shadowed(p)
    variant(c)
    c["matrix"].append(matrix(p, helpers))
    c["matrix"].append(clean_matrix(p))
    secrets = helpers["secrets"]
    c["matrix"].append(f"unpublishing: no private key in {secrets(p)} outputs")
