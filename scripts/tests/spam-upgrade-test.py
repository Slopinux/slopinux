"""Stage 8 #12 part 2 (D-134), invoked by spam-repo-test.py inside the
BUILD-confined spam-core runner, through the real `spam`: `spam outdated`,
`spam upgrade [NAME]` and the recommendations of optional dependencies at
install. Covers the owners' answers 6, 7 and 15 and every agent's choice of
D-134: no metadata refresh, never a downgrade, the first-repository rule, pins,
protection, versions still needed, other sources, unavailable repositories,
hostile archives, several versions, profiles, usage errors, and errors and
self-SIGKILL at every checkpoint of an upgrade.
"""
import json
import shutil
import subprocess
import time


def archive(s, name, version="1.0.0", dependency="", optional="", path=None, conflicts="", provides=""):
    """A signed archive with optional dependencies (core fixture seed)."""
    s.counter += 1
    path = path or f"bin/{name}"
    result = subprocess.run([s.c["fixture"], "build", name, version, path, "", dependency,
                             "x86_64", "755", optional, provides, conflicts, "Upgrade test"],
                            input=s.payload, capture_output=True, timeout=30)
    assert result.returncode == 0, result.stderr
    dest = s.base / f"up-{name}-{version}-{s.counter}.slpkg"
    dest.write_bytes(result.stdout)
    return dest


def entries(*archives):
    return [(a, f"p/{a.name}") for a in archives]


def repository(s, label, packages):
    """A new repository directory with release 1; returns (directory, root SHA-256)."""
    d = s.base / f"up-{label}"
    if d.exists():
        shutil.rmtree(d)
    roots = s.publish(d, label, roots=[s.root()], packages=entries(*packages))
    return d, roots["1"]


def release(s, directory, label, packages, version, **kw):
    s.publish(directory, label, packages=entries(*packages), version=version, **kw)


def add(s, state, label, directory, digest):
    s.value(state, "repo", "add", label, directory, "--root-sha256", digest)


def human(s, state, *args, status=0):
    r = s.c["invoke"]([*args, "--root", state], add_root=False, status=status)
    return r.stdout.decode(), r.stderr.decode()


def rows(s, state, *extra):
    return {r["name"]: r for r in s.value(state, "outdated", *extra)["packages"]}


def usage(s):
    state = s.state("up-usage")
    for args in [["upgrade", "a", "b"], ["upgrade", "hello@2"], ["upgrade", "hello@1.0.0"],
                 ["outdated", "hello"], ["outdated", "--dry-run"], ["upgrade", "--with-optional"],
                 ["upgrade", "--with", "x.slpkg"], ["upgrade", "--key", "k"], ["outdated", "--yes", "--with-optional"],
                 ["upgrade", "--root-sha256", "ab" * 32], ["upgrade", "--forget"], ["upgrade", "--explicit"]]:
        error = s.error(state, *args, status=2)
        assert error["code"] == "usage", (args, error)
    error = s.error(state, "upgrade", "-bad", status=2)
    assert error["code"] == "usage", error
    # A NAME that is not a package name is refused before anything is read.
    assert s.error(state, "upgrade", "Bad!Name")["code"] == "invalid"
    # Nothing installed: outdated is empty, upgrade changes nothing, NAME is not found;
    # nothing is created.
    value = s.value(state, "outdated")
    assert value["packages"] == [] and value["repositories"] == [], value
    assert value["profile"] == "default" and value["scope"] in ("user", "system"), value
    value = s.value(state, "upgrade")
    assert not value["changed"] and value["upgrades"] == [] and value["plan"] == [], value
    assert s.value(state, "upgrade", "--dry-run")["would_change"] is False
    assert s.error(state, "upgrade", "hello")["code"] == "not-found"
    assert not state.exists()
    out, _ = human(s, state, "outdated")
    assert "no repositories configured" in out and "no installed package" in out, out


def basics(s):
    """Answer 7 (`update` refreshes), the comparison, a complete upgrade of an
    application and its library, the old versions removed (answer 6)."""
    lib1 = archive(s, "libgreet", "1.0.0", path="lib/greet")
    hello1 = archive(s, "hello", "1.0.0", dependency="libgreet@>=1.0.0")
    lib2 = archive(s, "libgreet", "1.1.0", path="lib/greet")
    hello2 = archive(s, "hello", "1.1.0", dependency="libgreet@>=1.1.0")
    directory, digest = repository(s, "upmain", [lib1, hello1])
    state = s.state("up-basic")
    add(s, state, "upmain", directory, digest)
    s.value(state, "install", "hello")
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    found = rows(s, state)
    assert found["hello"]["status"] == "current" and found["hello"]["available"] == "1.0.0", found
    assert found["hello"]["from"] == "upmain" and found["hello"]["repository"] == "upmain"
    # A newer release is published; outdated and upgrade do not fetch metadata:
    # they use what the last update fetched and say when that was.
    release(s, directory, "upmain", [lib1, hello1, lib2, hello2], 2)
    checked = s.value(state, "repo", "list")[0]["checked"]
    value = s.value(state, "outdated")
    assert all(r["status"] == "current" for r in value["packages"]), value
    assert value["repositories"] == [{"name": "upmain", "checked": checked, "last_update": "ok",
                                      "status": "ok"}], value
    out, _ = human(s, state, "outdated")
    assert "repository upmain: metadata from the last spam update at" in out and " ago)" in out, out
    assert s.value(state, "upgrade")["changed"] is False
    # spam update = spam repo update (answer 7).
    updated = s.value(state, "update")
    assert updated[0]["versions"]["targets"] == 2, updated
    found = rows(s, state)
    assert found["hello"]["status"] == "outdated" and found["hello"]["available"] == "1.1.0", found
    assert found["libgreet"]["status"] == "outdated", found
    out, _ = human(s, state, "outdated")
    assert "hello 1.0.0 -> 1.1.0 (repository upmain)" in out and "2 package(s) can be upgraded" in out, out
    # A dry run shows the complete plan and changes nothing.
    before = s.snapshot(state)
    dry = s.value(state, "upgrade", "--dry-run")
    assert dry["dry_run"] and dry["would_change"] and not dry["changed"], dry
    actions = {(p["action"], p["name"], p.get("version")) for p in dry["plan"]}
    assert actions >= {("install", "hello", "1.1.0"), ("remove", "hello", "1.0.0"),
                       ("install", "libgreet", "1.1.0"), ("remove", "libgreet", "1.0.0")}, dry["plan"]
    assert dry["upgrades"] == [
        {"name": "hello", "from": "1.0.0", "to": "1.1.0", "repository": "upmain"},
        {"name": "libgreet", "from": "1.0.0", "to": "1.1.0", "repository": "upmain"}], dry
    assert s.snapshot(state) == before
    # Human output prints the plan before anything is staged.
    out, _ = human(s, state, "upgrade", "--dry-run")
    assert out.startswith("plan: ") and "upgrade hello 1.0.0 -> 1.1.0" in out, out
    done = s.value(state, "upgrade")
    assert done["changed"] and done["kept"] == [] and done["held"] == [], done
    assert s.names(state) == {("hello", "1.1.0"), ("libgreet", "1.1.0")}, s.names(state)
    info = s.value(state, "info", "hello")
    assert info["reason"] == "explicit" and info["default"] and info["repository"] == "upmain", info
    assert s.value(state, "info", "libgreet")["reason"] == "dependency"
    assert s.value(state, "check")["ok"]
    assert all(r["status"] == "current" for r in s.value(state, "outdated")["packages"])
    again = s.value(state, "upgrade")
    assert not again["changed"] and again["upgrades"] == [], again
    out, _ = human(s, state, "upgrade")
    assert "nothing to upgrade" in out and "no change" in out, out
    return directory, digest, state, (lib1, hello1, lib2, hello2)


def never_downgrade(s, directory, state, archives):
    """A repository whose newest version is older than the installed one, or
    whose newer version is only a pre-release: no change (D-134 (c))."""
    lib1, hello1, lib2, hello2 = archives
    rc = archive(s, "hello", "1.2.0-rc.1", dependency="libgreet@>=1.1.0")
    release(s, directory, "upmain", [lib1, hello1, lib2, rc], 3)
    s.value(state, "update")
    found = rows(s, state)
    # available is never older than the installed 1.1.0 (review P3-1): the
    # newest listed version is shown, and why it is not taken.
    assert found["hello"]["status"] == "current" and found["hello"]["available"] == "1.2.0-rc.1", found
    assert "is a pre-release" in found["hello"]["message"], found
    before = s.snapshot(state)
    assert not s.value(state, "upgrade")["changed"]
    assert not s.value(state, "upgrade", "hello")["changed"]
    assert s.snapshot(state) == before
    release(s, directory, "upmain", [lib1, hello1, lib2, hello2], 4)
    s.value(state, "update")


def pins_and_protection(s, directory, state, archives):
    """Pinned names are held (never upgraded); a protected old version stays;
    a version another package still needs stays (answer 6)."""
    lib1, hello1, lib2, hello2 = archives
    hello3 = archive(s, "hello", "1.2.0", dependency="libgreet@>=1.1.0")
    lib3 = archive(s, "libgreet", "1.2.0", path="lib/greet")
    old_app = archive(s, "oldapp", "1.0.0", dependency="libgreet@<1.2.0")
    release(s, directory, "upmain", [lib1, hello1, lib2, hello2, hello3, lib3, old_app], 5)
    s.value(state, "update")
    s.value(state, "install", "oldapp")
    s.value(state, "pin", "hello")
    found = rows(s, state)
    assert found["hello"]["status"] == "pinned" and found["hello"]["pinned"], found
    assert "spam unpin hello" in found["hello"]["message"], found
    before = s.snapshot(state)
    error = s.error(state, "upgrade", "hello")
    assert error["code"] == "pinned" and "hello@1.1.0 is pinned" in error["message"], error
    assert s.snapshot(state) == before
    s.value(state, "protect", "oldapp")
    done = s.value(state, "upgrade")
    assert [u["name"] for u in done["upgrades"]] == ["libgreet"], done
    assert [h["name"] for h in done["held"]] == ["hello"] and done["held"][0]["status"] == "pinned", done
    # oldapp needs libgreet below 1.2.0: 1.1.0 stays, named in the plan.
    assert done["kept"] == [{"name": "libgreet", "version": "1.1.0", "reason": "needed",
                             "message": done["kept"][0]["message"]}], done
    assert "oldapp@1.0.0 requires libgreet@<1.2.0" in done["kept"][0]["message"], done
    assert {"action": "keep", "name": "libgreet", "version": "1.1.0", "reason": "needed"} in done["plan"]
    assert {("libgreet", "1.1.0"), ("libgreet", "1.2.0"), ("hello", "1.1.0")} <= s.names(state)
    assert s.value(state, "current", "libgreet")["version"] == "1.2.0"
    assert s.value(state, "check")["ok"]
    # The pin keeps the version and the default through the upgrade.
    assert s.value(state, "current", "hello") == {**s.value(state, "current", "hello"), "version": "1.1.0",
                                                  "pinned": True}
    # A protected old version stays; the new one becomes the default.
    s.value(state, "unpin", "hello")
    s.value(state, "protect", "hello")
    done = s.value(state, "upgrade", "hello")
    assert done["kept"][0]["reason"] == "protected" and done["kept"][0]["name"] == "hello", done
    assert {("hello", "1.1.0"), ("hello", "1.2.0")} <= s.names(state)
    current = s.value(state, "current", "hello")
    assert current["version"] == "1.2.0" and not current["pinned"], current
    assert s.value(state, "info", "hello@1.2.0")["protected"] is False
    assert s.value(state, "info", "hello@1.1.0")["protected"] is True
    assert s.value(state, "check")["ok"]


def several_versions(s):
    """With several installed versions the newest is replaced; a default chosen
    with `use` stays (D-134 (d), (f))."""
    v1 = archive(s, "multi", "1.0.0", path="bin/multi")
    v2 = archive(s, "multi", "2.0.0", path="bin/multi")
    v3 = archive(s, "multi", "2.1.0", path="bin/multi")
    directory, digest = repository(s, "upmulti", [v1, v2])
    state = s.state("up-multi")
    add(s, state, "upmulti", directory, digest)
    s.value(state, "install", "multi@1")
    s.value(state, "install", "multi@2")
    s.value(state, "use", "multi@1.0.0")
    release(s, directory, "upmulti", [v1, v2, v3], 2)
    s.value(state, "update")
    found = rows(s, state)["multi"]
    assert found["installed"] == "2.0.0" and found["default"] == "1.0.0" and found["status"] == "outdated", found
    done = s.value(state, "upgrade")
    assert done["upgrades"] == [{"name": "multi", "from": "2.0.0", "to": "2.1.0", "repository": "upmulti"}], done
    assert s.names(state) == {("multi", "1.0.0"), ("multi", "2.1.0")}, s.names(state)
    assert s.value(state, "current", "multi")["version"] == "1.0.0"
    assert s.value(state, "check")["ok"]
    # A major version is crossed like install NAME does (D-134 (b)).
    v4 = archive(s, "multi", "3.0.0", path="bin/multi")
    release(s, directory, "upmulti", [v1, v2, v3, v4], 3)
    s.value(state, "update")
    s.value(state, "upgrade", "multi")
    assert s.names(state) == {("multi", "1.0.0"), ("multi", "3.0.0")}, s.names(state)
    # Another profile is not touched (D-093): its own upgrade.
    s.value(state, "profile", "create", "work")
    s.value(state, "install", "multi@2.0.0", "--profile", "work")
    before = s.snapshot(state / "profiles/default")
    done = s.value(state, "upgrade", "--profile", "work")
    assert done["profile"] == "work" and done["upgrades"][0]["to"] == "3.0.0", done
    assert s.names(state, "work") == {("multi", "3.0.0")}
    assert s.snapshot(state / "profiles/default") == before


def sources(s):
    """The first-repository rule, packages installed from a local archive or
    another repository, unavailable repositories (D-134 (g), (k))."""
    a1 = archive(s, "shared", "1.0.0", path="bin/shared")
    b9 = archive(s, "shared", "9.0.0", path="bin/shared")
    tool2 = archive(s, "tool", "2.0.0", path="bin/tool")
    a = repository(s, "upa", [a1])
    b = repository(s, "upb", [b9, tool2])
    state = s.state("up-sources")
    add(s, state, "upa", *a)
    add(s, state, "upb", *b)
    s.value(state, "install", "shared")
    local = archive(s, "tool", "1.0.0", path="bin/tool")
    s.value(state, "install", local, "--key", s.c["key"])
    found = rows(s, state)
    # upa has shared first: upb's 9.0.0 is never considered.
    assert found["shared"]["status"] == "current" and found["shared"]["repository"] == "upa", found
    assert found["shared"]["available"] == "1.0.0", found
    # tool came from a local archive: held, never replaced by upb's package.
    assert found["tool"]["status"] == "other-source" and found["tool"]["from"] is None, found
    assert "a local archive" in found["tool"]["message"], found
    before = s.snapshot(state)
    done = s.value(state, "upgrade")
    assert not done["changed"] and [h["name"] for h in done["held"]] == ["tool"], done
    error = s.error(state, "upgrade", "tool")
    assert error["code"] == "unsupported" and "local archive" in error["message"], error
    assert s.snapshot(state) == before
    # upa fails its update (a timestamp signed by the wrong key): it decides
    # shared, so outdated says unavailable and upgrade refuses everything; upb's
    # version is never taken.
    s.publish(a[0], "upa", packages=entries(a1), version=2, signers=([9], [4], [5]))
    s.error(state, "update")
    before = s.snapshot(state / "profiles")
    found = rows(s, state)
    assert found["shared"]["status"] == "unavailable" and "repository upa is unavailable" in found["shared"]["message"]
    error = s.error(state, "upgrade")
    assert error["code"] == "unavailable" and "nothing was upgraded" in error["message"], error
    assert s.error(state, "upgrade", "shared")["code"] == "unavailable"
    out, _ = human(s, state, "outdated")
    assert "shared 1.0.0 unknown: repository upa is unavailable" in out, out
    assert s.snapshot(state / "profiles") == before and s.names(state) == {("shared", "1.0.0"), ("tool", "1.0.0")}
    # Removing upa makes upb decide shared: the record came from upa, so it is held.
    s.value(state, "repo", "remove", "upa")
    found = rows(s, state)
    assert found["shared"]["status"] == "other-source" and found["shared"]["available"] == "9.0.0", found
    assert "repository upa" in found["shared"]["message"], found
    assert not s.value(state, "upgrade")["changed"]
    # A name no repository lists.
    lone = archive(s, "lone", "1.0.0", path="bin/lone")
    s.value(state, "install", lone, "--key", s.c["key"])
    assert rows(s, state)["lone"]["status"] == "not-offered"
    assert s.error(state, "upgrade", "lone")["code"] == "not-found"
    assert s.error(state, "upgrade", "absent")["code"] == "not-found"
    # Issue #206 / D-134: a name no repository lists is not held by a full
    # upgrade (only a repository removal of every version is; see the
    # unpublish suite).
    dry = s.value(state, "upgrade", "--dry-run")
    assert dry["upgrades"] == [] and {h["name"]: h["status"] for h in dry["held"]} == {
        "shared": "other-source", "tool": "other-source"}, dry


def hostile(s):
    """A newer entry whose archive on the server differs from the signed entry
    is refused at upgrade; nothing changes (D-091 decision 2)."""
    old = archive(s, "victim", "1.0.0", path="bin/victim")
    new = archive(s, "victim", "1.1.0", path="bin/victim")
    directory, digest = repository(s, "uphostile", [old])
    state = s.state("up-hostile")
    add(s, state, "uphostile", directory, digest)
    s.value(state, "install", "victim")
    release(s, directory, "uphostile", [old, new], 2)
    s.value(state, "update")
    swapped = archive(s, "victim", "1.1.0", path="bin/victim2")
    (directory / f"p/{new.name}").write_bytes(swapped.read_bytes())
    before = s.snapshot(state)
    error = s.error(state, "upgrade")
    assert error["code"] == "untrusted" and "victim@1.1.0" in error["message"], error
    assert s.snapshot(state) == before


def recommendations(s):
    """Answer 15: optional dependencies are shown at install, never installed
    by it; also for a package already installed (D-134 (m))."""
    extra = archive(s, "extra", "1.0.0", path="bin/extra")
    app = archive(s, "app", "1.0.0", path="bin/app", optional="extra@>=1.0.0")
    directory, digest = repository(s, "uprec", [extra, app])
    state = s.state("up-rec")
    add(s, state, "uprec", directory, digest)
    done = s.value(state, "install", "app")
    assert done["recommendations"] == [{"package": "app@1.0.0", "requirement": "extra@>=1.0.0",
                                        "installed": False}], done
    assert s.names(state) == {("app", "1.0.0")}
    out, _ = human(s, state, "install", "app")
    assert "recommended by app@1.0.0: extra@>=1.0.0 (not installed)\n" in out, out
    s.value(state, "install", "extra")
    again = s.value(state, "install", "app")
    assert not again["changed"] and again["recommendations"][0]["installed"] is True, again
    # Selected optional dependencies are requirements, not recommendations.
    other = s.state("up-rec-optional")
    add(s, other, "uprec", directory, digest)
    chosen = s.value(other, "install", "app", "--with-optional")
    assert chosen["recommendations"] == [] and ("extra", "1.0.0") in s.names(other), chosen
    # A local archive and a dry run show them too; nothing without optional deps.
    local = s.state("up-rec-local")
    dry = s.value(local, "install", app, "--key", s.c["key"], "--dry-run")
    assert dry["recommendations"][0]["requirement"] == "extra@>=1.0.0" and not local.exists(), dry
    assert s.value(local, "install", extra, "--key", s.c["key"])["recommendations"] == []
    # An upgrade shows the new version's recommendations.
    app2 = archive(s, "app", "1.1.0", path="bin/app", optional="extra@>=1.0.0;more")
    release(s, directory, "uprec", [extra, app, app2], 2)
    s.value(state, "update")
    done = s.value(state, "upgrade")
    assert {(r["requirement"], r["installed"]) for r in done["recommendations"]} == {
        ("extra@>=1.0.0", True), ("more@*", False)}, done
    # An optional selection is kept by the new version (D-134 (e)).
    app3 = archive(s, "app", "1.2.0", path="bin/app", optional="extra@>=1.0.0")
    release(s, directory, "uprec", [extra, app, app2, app3], 3)
    s.value(other, "update")
    done = s.value(other, "upgrade")
    assert done["recommendations"] == [] and s.value(other, "info", "app")["version"] == "1.2.0", done
    assert s.value(other, "check")["ok"]


def hint(s):
    """Review of D-134, P3-6: the recommendation line promises nothing that may
    not happen. `spam install NAME --with-optional` would fail for a package from
    a local archive without a repository, make a recommending dependency
    explicit, or install a newer version: the line is the same neutral statement
    in all three cases."""
    app = archive(s, "happ", "1.0.0", path="bin/happ", optional="hext@*")
    ext = archive(s, "hext", "1.0.0", path="bin/hext")
    local = s.state("up-hint-local")
    out, _ = human(s, local, "install", app, "--key", s.c["key"])
    assert "recommended by happ@1.0.0: hext@* (not installed)\n" in out and "installs it" not in out, out
    lib = archive(s, "hlib", "1.0.0", path="bin/hlib", optional="hext@*")
    top = archive(s, "htop", "1.0.0", path="bin/htop", dependency="hlib@*")
    newer = archive(s, "happ", "2.0.0", path="bin/happ", optional="hext@*")
    directory, digest = repository(s, "uphint", [lib, top, ext, app, newer])
    state = s.state("up-hint")
    add(s, state, "uphint", directory, digest)
    out, _ = human(s, state, "install", "htop")
    assert "recommended by hlib@1.0.0: hext@* (not installed)\n" in out and "installs it" not in out, out
    out, _ = human(s, state, "install", "happ@1.0.0")
    assert "recommended by happ@1.0.0: hext@* (not installed)\n" in out and "installs it" not in out, out
    assert s.value(state, "info", "hlib")["reason"] == "dependency"


def limits(s):
    """Review of D-134, P2-2 and P2-1. The candidate bound of an upgrade counts
    what install NAME counts for each name (the installed versions and the
    name's entries), and the chosen version's entries towards the plan's total:
    two names with 257 listed versions each are upgraded together. A full
    upgrade whose planning would hold more than 256 package versions (the
    installed ones and the new ones together) is refused with the limit, the
    numbers and `spam upgrade NAME` when several names are outdated; `upgrade
    NAME` works and nothing changes."""
    names = ["la", "lb"]
    first = [archive(s, n, "1.0.0", path=f"bin/{n}") for n in names]
    directory, digest = repository(s, "upbound", first)
    state = s.state("up-bound")
    add(s, state, "upbound", directory, digest)
    for n in names:
        s.value(state, "install", n)
    many = [archive(s, n, f"1.{k}.0", path=f"bin/{n}") for n in names for k in range(1, 257)]
    release(s, directory, "upbound", first + many, 2)
    s.value(state, "update")
    found = rows(s, state)
    assert all(found[n]["status"] == "outdated" and found[n]["available"] == "1.256.0" for n in names), found
    dry = s.value(state, "upgrade", "--dry-run")
    assert [(u["name"], u["to"]) for u in dry["upgrades"]] == [("la", "1.256.0"), ("lb", "1.256.0")], dry
    done = s.value(state, "upgrade")
    assert s.names(state) == {("la", "1.256.0"), ("lb", "1.256.0")}, done

    count = 129
    small = [f"pl{k:03d}" for k in range(count)]
    v1 = [archive(s, n, "1.0.0", path=f"bin/{n}") for n in small]
    meta = archive(s, "plall", "1.0.0", path="bin/plall", dependency=";".join(f"{n}@*" for n in small))
    directory, digest = repository(s, "uplimit", v1 + [meta])
    state = s.state("up-limit")
    add(s, state, "uplimit", directory, digest)
    s.value(state, "install", "plall")
    v2 = [archive(s, n, "1.1.0", path=f"bin/{n}") for n in small]
    release(s, directory, "uplimit", v1 + v2 + [meta], 2)
    s.value(state, "update")
    out, _ = human(s, state, "outdated")
    assert "129 package(s) can be upgraded" in out and "more than 256" in out and "spam upgrade NAME" in out, out
    before = s.snapshot(state / "profiles")
    for args in (["upgrade", "--dry-run"], ["upgrade"]):
        error = s.error(state, *args)
        assert error["code"] == "invalid", (args, error)
        message = error["message"]
        assert "256" in message and "130 installed" in message and "129" in message, message
        assert "spam upgrade NAME" in message and "nothing was changed" in message, message
    assert s.snapshot(state / "profiles") == before
    one = s.value(state, "upgrade", "pl000")
    assert [u["name"] for u in one["upgrades"]] == ["pl000"] and ("pl000", "1.1.0") in s.names(state), one
    assert s.value(state, "check")["ok"]

    # Issue #301: a full upgrade with one outdated package at the installed
    # limit cannot be split by NAME (`upgrade NAME` plans the same set), so
    # neither `outdated` nor the refusal may suggest `spam upgrade NAME`.
    count = 255
    small = [f"sg{k:03d}" for k in range(count)]
    v1 = [archive(s, n, "1.0.0", path="-") for n in small]
    meta = archive(s, "sgall", "1.0.0", path="-", dependency=";".join(f"{n}@*" for n in small))
    directory, digest = repository(s, "upfull", v1 + [meta])
    state = s.state("up-full")
    add(s, state, "upfull", directory, digest)
    s.value(state, "install", "sgall")
    installed = s.names(state)
    assert len(installed) == 256, len(installed)
    new = archive(s, "sg000", "1.1.0", path="-")
    release(s, directory, "upfull", v1 + [new, meta], 2)
    s.value(state, "update")
    found = rows(s, state)
    assert [n for n, r in found.items() if r["status"] == "outdated"] == ["sg000"], found
    out, _ = human(s, state, "outdated")
    assert "1 package(s) can be upgraded" in out and "more than 256" in out, out
    assert "spam upgrade NAME" not in out, out
    before = s.snapshot(state / "profiles")
    for args in (["upgrade", "--dry-run"], ["upgrade"], ["upgrade", "sg000"]):
        error = s.error(state, *args)
        assert error["code"] == "invalid", (args, error)
        message = error["message"]
        assert "256" in message and "256 installed" in message and "1" in message, message
        assert "nothing was changed" in message, message
        assert "spam upgrade NAME" not in message, (args, message)
    assert s.snapshot(state / "profiles") == before


def needed_by_name(s):
    """Review of D-134, P2-3: a replaced version stays when a remaining package
    requires that name at a version only it satisfies, under install's
    claimed-name rule (only a package of that name counts), even though another
    package provides the name."""
    foo1 = archive(s, "foo", "1.0.0", path="bin/foo")
    user = archive(s, "xuser", "1.0.0", path="bin/xuser", dependency="foo@<2.0.0")
    prov = archive(s, "fooprov", "1.0.0", path="bin/fooprov", provides="foo@1.5.0")
    directory, digest = repository(s, "upneeded", [foo1, user, prov])
    state = s.state("up-needed")
    add(s, state, "upneeded", directory, digest)
    s.value(state, "install", "xuser")
    s.value(state, "install", "fooprov")
    foo2 = archive(s, "foo", "2.0.0", path="bin/foo")
    release(s, directory, "upneeded", [foo1, user, prov, foo2], 2)
    s.value(state, "update")
    done = s.value(state, "upgrade")
    assert [(u["name"], u["to"]) for u in done["upgrades"]] == [("foo", "2.0.0")], done
    assert [(k["name"], k["version"], k["reason"]) for k in done["kept"]] == [("foo", "1.0.0", "needed")], done
    assert "xuser@1.0.0 requires foo@<2.0.0" in done["kept"][0]["message"], done
    assert {("foo", "1.0.0"), ("foo", "2.0.0"), ("xuser", "1.0.0"), ("fooprov", "1.0.0")} == s.names(state)
    assert s.value(state, "current", "foo")["version"] == "2.0.0"
    assert s.value(state, "check")["ok"]


def published_providers(s, upgrade):
    """#330: backtrack on alpha's virtual dependency, not beta's real one."""
    label = "cycleup" if upgrade else "cyclerm"
    state = s.state(label)
    old = archive(s, "alpha", "2.0.0", path="bin/alpha2")
    one = archive(s, "alpha", dependency="virt", path="bin/alpha1")
    if upgrade:
        directory, digest = repository(s, label, [old])
        add(s, state, label, directory, digest)
        s.value(state, "install", "alpha")
    else:
        s.value(state, "install", old, "--key", s.c["key"])
    for pkg in (archive(s, "charlie", provides="virt@1.0.0"),
                archive(s, "beta", dependency="alpha@<3.0.0", provides="virt@1.0.0"),
                one, archive(s, "delta", provides="alpha@1.0.0")):
        s.value(state, "install", pkg, "--key", s.c["key"])
    if upgrade:
        release(s, directory, label, [one, old, archive(s, "alpha", "3.0.0")], 2)
        s.value(state, "update")
        command = ["upgrade", "alpha"]
    else:
        add(s, state, label, *repository(s, label, [one]))
        command = ["remove", "alpha@2.0.0"]
    assert s.value(state, "graph", "beta")["nodes"] == ["alpha@2.0.0", "beta@1.0.0"]
    before = s.snapshot(state)
    assert s.value(state, *command, "--dry-run")["would_change"]
    assert s.snapshot(state) == before
    assert s.value(state, *command)["changed"]
    assert ("alpha", "2.0.0") not in s.names(state)
    graph = s.value(state, "graph", "beta")
    assert graph["nodes"] == ["alpha@1.0.0", "beta@1.0.0", "charlie@1.0.0"], graph
    for alias in ("beta", "beta@1.0.0"):
        files = state / "profiles/default/current/aliases" / alias / "bin"
        assert sorted(p.name for p in files.iterdir()) == ["alpha1", "beta", "charlie"]
    assert s.value(state, "check")["ok"]


def needed_capability(s):
    # The replacement has no dependencies, so its discovery does not visit
    # vcap. A repository now claims that name. Just like explicit removal,
    # upgrade must not drop a provider and silently switch to another one.
    old = archive(s, "capone", provides="vcap@1.0.0")
    other = archive(s, "captwo", provides="vcap@1.0.0")
    user = archive(s, "capuser", dependency="vcap")
    directory, digest = repository(s, "upcap", [old, other, user])
    state = s.state("up-capability")
    add(s, state, "upcap", directory, digest)
    for name in ("capone", "captwo", "capuser"):
        s.value(state, "install", name)
    new = archive(s, "capone", "2.0.0")
    release(s, directory, "upcap", [old, other, user, new, archive(s, "vcap")], 2)
    s.value(state, "update")
    assert s.error(state, "remove", "capone")["code"] == "dependency"
    done = s.value(state, "upgrade", "capone")
    assert [(k["name"], k["reason"]) for k in done["kept"]] == [("capone", "needed")], done
    assert {("capone", "1.0.0"), ("capone", "2.0.0")} <= s.names(state)
    assert s.value(state, "check")["ok"]


def stuck_prerelease(s):
    """Review of D-134, P3-1: with a pre-release installed and an older release
    listed, no version is taken (choice (c)), and `outdated` never shows an
    `available` version older than the installed one."""
    rel_ = archive(s, "pre", "1.0.0", path="bin/pre")
    rc1 = archive(s, "pre", "2.0.0-rc.1", path="bin/pre")
    rc2 = archive(s, "pre", "2.0.0-rc.2", path="bin/pre")
    directory, digest = repository(s, "upstuck", [rel_, rc1])
    state = s.state("up-stuck")
    add(s, state, "upstuck", directory, digest)
    s.value(state, "install", "pre@2.0.0-rc.1")
    release(s, directory, "upstuck", [rel_, rc1, rc2], 2)
    s.value(state, "update")
    row = rows(s, state)["pre"]
    assert row["status"] == "current" and row["available"] == "2.0.0-rc.2", row
    assert "pre-release" in (row["message"] or ""), row
    before = s.snapshot(state / "profiles")
    assert not s.value(state, "upgrade")["changed"]
    assert s.snapshot(state / "profiles") == before


def version_order(s):
    """Review of D-134, P3-7: versions are compared as versions, not text
    (1.9.0 -> 1.10.0), and the pre-release rule of choice (c) through the real
    spam: a release is not replaced by a newer pre-release; a pre-release is
    replaced by a newer pre-release, then by the release."""
    v19 = archive(s, "multi9", "1.9.0", path="bin/multi9")
    v110 = archive(s, "multi9", "1.10.0", path="bin/multi9")
    r1 = archive(s, "prel", "1.0.0", path="bin/prel")
    rc = archive(s, "prel", "1.1.0-rc.1", path="bin/prel")
    p1 = archive(s, "pren", "2.0.0-rc.1", path="bin/pren")
    p2 = archive(s, "pren", "2.0.0-rc.2", path="bin/pren")
    p3 = archive(s, "pren", "2.0.0", path="bin/pren")
    directory, digest = repository(s, "uporder", [v19, r1, p1])
    state = s.state("up-order")
    add(s, state, "uporder", directory, digest)
    for n in ("multi9", "prel", "pren"):
        s.value(state, "install", n)
    release(s, directory, "uporder", [v19, v110, r1, rc, p1, p2], 2)
    s.value(state, "update")
    found = rows(s, state)
    assert found["multi9"]["status"] == "outdated" and found["multi9"]["available"] == "1.10.0", found
    assert found["prel"]["status"] == "current" and found["prel"]["available"] == "1.0.0", found
    assert found["pren"]["status"] == "outdated" and found["pren"]["available"] == "2.0.0-rc.2", found
    done = s.value(state, "upgrade")
    assert {(u["name"], u["from"], u["to"]) for u in done["upgrades"]} == {
        ("multi9", "1.9.0", "1.10.0"), ("pren", "2.0.0-rc.1", "2.0.0-rc.2")}, done
    assert s.names(state) == {("multi9", "1.10.0"), ("prel", "1.0.0"), ("pren", "2.0.0-rc.2")}
    release(s, directory, "uporder", [v19, v110, r1, rc, p1, p2, p3], 3)
    s.value(state, "update")
    done = s.value(state, "upgrade")
    assert [(u["name"], u["to"]) for u in done["upgrades"]] == [("pren", "2.0.0")], done
    assert s.value(state, "check")["ok"]
    # A repository that now lists only a newer pre-release of an installed
    # release: the pre-release rule alone decides (no release to prefer).
    only = s.state("up-order-only")
    lone = archive(s, "prer", "1.0.0", path="bin/prer")
    rc_only = archive(s, "prer", "1.1.0-rc.1", path="bin/prer")
    d2, r2 = repository(s, "uponly", [lone])
    add(s, only, "uponly", d2, r2)
    s.value(only, "install", "prer")
    release(s, d2, "uponly", [rc_only], 2)
    s.value(only, "update")
    row = rows(s, only)["prer"]
    assert row["status"] == "current" and row["available"] == "1.1.0-rc.1", row
    assert "pre-release" in (row["message"] or ""), row
    assert not s.value(only, "upgrade")["changed"] and s.names(only) == {("prer", "1.0.0")}


def first_repository(s):
    """Review of D-134, P3-7: the first repository that lists a name decides it
    also when it drops the name (held as `other-source`; the later repository's
    version is never taken) and when its metadata expires (`unavailable`; the
    whole upgrade is refused, nothing changes)."""
    a1 = archive(s, "sh", "1.0.0", path="bin/sh1")
    b9 = archive(s, "sh", "9.0.0", path="bin/sh1")
    other = archive(s, "keepme", "1.0.0", path="bin/keepme")
    first, first_root = repository(s, "upfirst", [a1, other])
    later, later_root = repository(s, "uplater", [b9])
    state = s.state("up-first")
    add(s, state, "upfirst", first, first_root)
    add(s, state, "uplater", later, later_root)
    s.value(state, "install", "sh")
    release(s, first, "upfirst", [other], 2)
    s.value(state, "update")
    row = rows(s, state)["sh"]
    assert row["status"] == "other-source" and row["repository"] == "uplater", row
    before = s.snapshot(state / "profiles")
    done = s.value(state, "upgrade")
    assert not done["changed"] and [h["status"] for h in done["held"]] == ["other-source"], done
    assert s.snapshot(state / "profiles") == before
    expiring = s.state("up-first-expired")
    release(s, first, "upfirst", [a1, other], 3)
    add(s, expiring, "upfirst", first, first_root)
    add(s, expiring, "uplater", later, later_root)
    s.value(expiring, "install", "sh")
    soon = int(time.time()) + 3
    release(s, first, "upfirst", [a1, other], 4, expires=[soon, soon, soon])
    s.value(expiring, "update")
    time.sleep(5)
    row = rows(s, expiring)["sh"]
    assert row["status"] == "unavailable" and "repository upfirst is unavailable" in row["message"], row
    before = s.snapshot(expiring / "profiles")
    error = s.error(expiring, "upgrade")
    assert error["code"] == "unavailable" and "nothing was upgraded" in error["message"], error
    assert s.snapshot(expiring / "profiles") == before and s.names(expiring) == {("sh", "1.0.0")}


def conflicts(s):
    """Review of D-134, P3-7: a late failure in a two-package upgrade (the
    second archive swapped on the server) and a new version conflicting with an
    installed package or with its own old version (choice (o)) refuse the whole
    upgrade; nothing changes and `check` passes."""
    l1 = archive(s, "ll", "1.0.0", path="lib/ll")
    h1 = archive(s, "lh", "1.0.0", path="bin/lh", dependency="ll@>=1.0.0")
    directory, digest = repository(s, "uplate", [l1, h1])
    state = s.state("up-late")
    add(s, state, "uplate", directory, digest)
    s.value(state, "install", "lh")
    s.value(state, "install", archive(s, "zz", "1.0.0", path="bin/zz"), "--key", s.c["key"])
    l2 = archive(s, "ll", "1.1.0", path="lib/ll")
    h2 = archive(s, "lh", "1.1.0", path="bin/lh", dependency="ll@>=1.1.0")
    release(s, directory, "uplate", [l1, h1, l2, h2], 2)
    s.value(state, "update")
    (directory / f"p/{l2.name}").write_bytes(archive(s, "ll", "1.1.0", path="lib/other").read_bytes())
    before = s.snapshot(state / "profiles")
    error = s.error(state, "upgrade")
    assert error["code"] == "untrusted" and "ll@1.1.0" in error["message"], error
    assert s.snapshot(state / "profiles") == before and s.value(state, "check")["ok"]
    h3 = archive(s, "lh", "1.2.0", path="bin/lh", dependency="ll@>=1.0.0", conflicts="zz@*")
    release(s, directory, "uplate", [l1, h1, h3], 3)
    s.value(state, "update")
    error = s.error(state, "upgrade")
    assert error["code"] == "dependency" and "lh@1.2.0 and zz@1.0.0" in error["message"], error
    assert s.snapshot(state / "profiles") == before
    h4 = archive(s, "lh", "1.3.0", path="bin/lh", dependency="ll@>=1.0.0", conflicts="lh@<1.3.0")
    release(s, directory, "uplate", [l1, h1, h4], 4)
    s.value(state, "update")
    error = s.error(state, "upgrade", "lh")
    assert error["code"] == "dependency" and "lh@1.3.0 and lh@1.0.0" in error["message"], error
    assert s.snapshot(state / "profiles") == before and s.value(state, "check")["ok"]


def pinned_dependency(s):
    """Review of D-134, P3-3: upgrading `pa` installs `pb` 2.0.0 beside the
    pinned `pb` 1.0.0 when the new `pa` requires it, as `install pa@2` does; the
    pin and the default of `pb` stay (choice (g))."""
    b1 = archive(s, "pb", "1.0.0", path="bin/pb")
    a1 = archive(s, "pa", "1.0.0", path="bin/pa", dependency="pb@>=1.0.0")
    directory, digest = repository(s, "uppin", [b1, a1])
    state = s.state("up-pin-dep")
    add(s, state, "uppin", directory, digest)
    s.value(state, "install", "pa")
    s.value(state, "pin", "pb")
    b2 = archive(s, "pb", "2.0.0", path="bin/pb")
    a2 = archive(s, "pa", "2.0.0", path="bin/pa", dependency="pb@>=2.0.0")
    release(s, directory, "uppin", [b1, a1, b2, a2], 2)
    s.value(state, "update")
    found = rows(s, state)
    assert found["pb"]["status"] == "pinned" and found["pa"]["status"] == "outdated", found
    done = s.value(state, "upgrade")
    assert [(u["name"], u["to"]) for u in done["upgrades"]] == [("pa", "2.0.0")], done
    assert [h["name"] for h in done["held"]] == ["pb"], done
    assert s.names(state) == {("pa", "2.0.0"), ("pb", "1.0.0"), ("pb", "2.0.0")}, s.names(state)
    current = s.value(state, "current", "pb")
    assert current["version"] == "1.0.0" and current["pinned"], current
    assert s.value(state, "check")["ok"]


def matrix(s, directory, digest):
    """Errors and self-SIGKILL at every checkpoint of an upgrade of hello and
    libgreet: afterwards `check` passes, the profile has the old or the new
    versions and a retry ends with the new ones."""
    c = s.c
    lib1 = archive(s, "libgreet", "1.0.0", path="lib/greet")
    hello1 = archive(s, "hello", "1.0.0", dependency="libgreet@>=1.0.0")
    lib2 = archive(s, "libgreet", "1.1.0", path="lib/greet")
    hello2 = archive(s, "hello", "1.1.0", dependency="libgreet@>=1.1.0")
    mine, root = repository(s, "upmatrix", [lib1, hello1])
    # The state is built at the path it is restored to: its links name that path.
    work = s.state("up-matrix-work")
    add(s, work, "upmatrix", mine, root)
    s.value(work, "install", "hello")
    release(s, mine, "upmatrix", [lib1, hello1, lib2, hello2], 2)
    s.value(work, "update")
    backup = s.base / "up-matrix-backup"
    if backup.exists():
        shutil.rmtree(backup)
    shutil.copytree(work, backup, symlinks=True)
    old = {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    new = {("hello", "1.1.0"), ("libgreet", "1.1.0")}

    def reset():
        shutil.rmtree(work)
        shutil.copytree(backup, work, symlinks=True)

    reset()
    calibration = s.spam(work, "upgrade", executable=c["fault"])
    steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert sum(l.endswith(" cache-written") for l in steps) == 2, steps
    assert sum(l.endswith(" store-published") for l in steps) == 2, steps
    assert s.names(work) == new
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            injected = dict(c["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            s.spam(work, "upgrade", executable=c["fault"], status=-9 if killed else 1, environment=injected)
            assert s.value(work, "check")["ok"], (number, killed)
            assert s.names(work) in (old, new), (number, killed, s.names(work))
            s.value(work, "upgrade")
            assert s.names(work) == new and s.value(work, "check")["ok"], (number, killed)
            leftovers = [p for p in (work / "cache").iterdir() if p.name.startswith(".tmp-")]
            assert not leftovers, (number, killed, leftovers)
    return f"upgrade: {len(steps)} checkpoints, error and SIGKILL at each"


def test(s):
    usage(s)
    directory, digest, state, archives = basics(s)
    never_downgrade(s, directory, state, archives)
    pins_and_protection(s, directory, state, archives)
    several_versions(s)
    sources(s)
    hostile(s)
    recommendations(s)
    # The independent review of D-134 (fix round).
    hint(s)
    limits(s)
    needed_by_name(s)
    needed_capability(s)
    published_providers(s, False)
    published_providers(s, True)
    stuck_prerelease(s)
    version_order(s)
    first_repository(s)
    conflicts(s)
    pinned_dependency(s)
    s.c["matrix"].append(matrix(s, directory, digest))
