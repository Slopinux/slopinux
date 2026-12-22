"""Stage 8 #7 integration (D-090), invoked only by the BUILD-confined spam-core runner.
Several versions side by side, aliases, use/current/versions, pin/unpin, the
default-version policy, alias tampering, old database refusal and fault matrices.
"""
import json
import os
import shutil
import subprocess


def test(c):
    run, value, package, invoke = c["run"], c["value"], c["package"], c["invoke"]
    key, state, env, fault = c["key"], c["state"], c["env"], c["fault"]
    profile = c["profile"]
    snapshot, scratch = c["snapshot"], c["scratch"]

    def reset():
        if state.exists():
            shutil.rmtree(state)

    def install(p, *candidates, **kw):
        args = ["install", p, "--key", key]
        for candidate in candidates:
            args += ["--with", candidate]
        return value(*args, **kw)

    def installed(name="xyz"):
        return [r["version"] for r in value("list", name)]

    def current(name="xyz"):
        return value("current", name)["version"]

    def refused(*args, code, status=1):
        before = snapshot(state)
        result = run(*args, status=status)
        assert json.loads(result.stderr)["error"]["code"] == code, (args, result.stderr)
        assert snapshot(state) == before, args
        if state.exists():
            assert value("check")["ok"]
        return result

    def digest(archive):
        import hashlib
        return hashlib.sha256(archive.read_bytes()).hexdigest()

    def human(*args, status=0):
        return invoke(list(args), status=status).stdout.decode()

    aliases = profile / "current/aliases"
    reset()
    x110 = package("xyz", "1.1.0")
    x123 = package("xyz", "1.2.3")
    x200 = package("xyz", "2.0.0")
    xrc = package("xyz", "2.1.0-rc.1")

    # Explicit installs add versions; each explicit install becomes the default.
    install(x123)
    assert installed() == ["1.2.3"] and current() == "1.2.3"
    install(x200)
    assert installed() == ["1.2.3", "2.0.0"] and current() == "2.0.0"
    plan = value("install", x110, "--key", key, "--dry-run")["plan"]
    assert {"action": "install", "name": "xyz", "version": "1.1.0", "reason": "explicit",
            "protected": False, "default": True} in plan
    assert {"action": "default", "name": "xyz", "from": "2.0.0", "to": "1.1.0"} in plan
    assert not any(p["action"] == "remove" for p in plan) and installed() == ["1.2.3", "2.0.0"]
    install(x110)
    assert installed() == ["1.1.0", "1.2.3", "2.0.0"] and current() == "1.1.0"

    # use with a series resolves by the alias rules; the active tree follows it.
    value("use", "xyz@1.2")
    assert current() == "1.2.3"
    tree_link = profile / "current/tree/bin/xyz"
    assert digest(x123) in os.readlink(tree_link)
    rows = value("list", "xyz")
    assert [(r["version"], r["default"], r["pinned"]) for r in rows] == [
        ("1.1.0", False, False), ("1.2.3", True, False), ("2.0.0", False, False)]
    table = value("versions", "xyz")
    assert table["default"] == "1.2.3" and not table["pinned"] and len(table["versions"]) == 3
    assert {a["alias"]: a["version"] for a in table["aliases"]} == {
        "xyz": "1.2.3", "xyz@1": "1.2.3", "xyz@1.1": "1.1.0", "xyz@1.1.0": "1.1.0",
        "xyz@1.2": "1.2.3", "xyz@1.2.3": "1.2.3", "xyz@2": "2.0.0", "xyz@2.0": "2.0.0",
        "xyz@2.0.0": "2.0.0"}
    assert sorted(os.listdir(aliases)) == sorted(a["alias"] for a in table["aliases"])
    assert os.readlink(aliases / "xyz") == "xyz@1.2.3"
    assert os.readlink(aliases / "xyz@1") == "xyz@1.2.3"
    # An exact alias is a directory tree of links (D-090 amendment), not a symlink.
    assert (aliases / "xyz@2.0.0").is_dir() and not (aliases / "xyz@2.0.0").is_symlink()
    assert os.readlink(aliases / "xyz@2.0.0/bin/xyz") == f"{state}/store/{digest(x200)}/root/bin/xyz"
    assert (aliases / "xyz@1.1.0" / "bin").is_dir() and not (aliases / "xyz@1.1.0" / "bin").is_symlink()
    text = human("versions", "xyz")
    assert "xyz 1.2.3 explicit default" in text and "xyz@1 -> xyz@1.2.3" in text
    assert human("current", "xyz").strip() == "xyz@1.2.3"
    assert "xyz 2.0.0 explicit\n" in human("list", "xyz") + "\n"
    # Both versions run side by side through alias paths.
    for alias in ["xyz@1", "xyz@2", "xyz", "xyz@1.1.0"]:
        result = subprocess.run([aliases / alias / "bin/xyz"], capture_output=True, timeout=10)
        assert result.returncode == 0 and b"Slopinux" in result.stdout, alias
    assert value("files", "xyz@2") == [f"{profile}/current/aliases/xyz@2.0.0/bin", f"{profile}/current/aliases/xyz@2.0.0/bin/xyz"]
    assert value("files", "xyz")[-1] == f"{profile}/current/tree/bin/xyz"
    info = value("info", "xyz@1.1")
    assert info["version"] == "1.1.0" and not info["default"] and not info["pinned"]
    for spec in ["xyz", "xyz@1.1.0", "xyz@2"]:
        assert value("verify", spec)["ok"]
    assert value("owns", "bin/xyz") == ["xyz"]
    # Shown paths use the normalised state path: the same text as the links on disk.
    odd = f"{state.parent}//{state.name}/"

    def at_odd(*args):
        return invoke([*args, "--root", odd], add_root=False).stdout.decode()
    shown = json.loads(at_odd("versions", "xyz", "--json"))
    assert all(a["path"] == f"{profile}/current/aliases/{a['alias']}" for a in shown["aliases"]), shown
    stored = [line.split(" -> ") for line in at_odd("versions", "xyz").splitlines() if " -> /" in line]
    # An exact entry shows the store root its own files link into.
    assert len(stored) == 3 and all(os.readlink(aliases / a / "bin/xyz") == f"{t}/bin/xyz" for a, t in stored), stored
    assert json.loads(at_odd("current", "xyz", "--json"))["path"] == f"{profile}/current/aliases/xyz"
    assert json.loads(at_odd("files", "xyz@2", "--json")) == value("files", "xyz@2")
    assert json.loads(at_odd("files", "xyz", "--json")) == value("files", "xyz")
    assert json.loads(at_odd("use", "xyz@1.2.3", "--json"))["path"] == f"{profile}/current/tree"
    for path in [f"{profile}/current/tree/bin/xyz", f"{odd}profiles/default/current/tree/bin/xyz"]:
        assert json.loads(at_odd("owns", path, "--json")) == ["xyz"], path
    plan = value("use", "xyz@2", "--dry-run")
    assert plan["dry_run"] and plan["plan"] == [{"action": "default", "name": "xyz", "from": "1.2.3", "to": "2.0.0"}]
    assert current() == "1.2.3"
    value("use", "xyz@2")
    assert current() == "2.0.0" and digest(x200) in os.readlink(tree_link)
    assert not value("use", "xyz@2.0.0")["changed"]

    # A pre-release joins a series only when that series has no release.
    install(xrc)
    assert current() == "2.1.0-rc.1"
    links = {a["alias"]: a["version"] for a in value("versions", "xyz")["aliases"]}
    assert links["xyz@2"] == "2.0.0" and links["xyz@2.1"] == "2.1.0-rc.1"
    value("use", "xyz@2")
    assert current() == "2.0.0"

    # Bare remove with several versions is ambiguous; NAME@VERSION removes one.
    result = refused("remove", "xyz", code="ambiguous")
    assert "xyz@VERSION" in json.loads(result.stderr)["error"]["message"]
    # A series matching several installed versions is just as ambiguous for remove
    # (owner answer B), also as a dry run; use/info still resolve it by alias.
    for spec, listed in [("xyz@1", "(1.1.0, 1.2.3)"), ("xyz@2", "(2.0.0, 2.1.0-rc.1)")]:
        for extra in [(), ("--dry-run",)]:
            result = refused("remove", spec, *extra, code="ambiguous")
            assert listed in json.loads(result.stderr)["error"]["message"], (spec, result.stderr)
        before = snapshot(state)
        text = invoke(["remove", spec], status=1).stderr.decode()
        assert listed in text and snapshot(state) == before, text
    assert value("info", "xyz@1")["version"] == "1.2.3"
    value("remove", "xyz@2.1.0-rc.1")
    value("remove", "xyz@1.1")  # a series matching exactly one version removes it
    assert installed() == ["1.2.3", "2.0.0"] and current() == "2.0.0"

    # pin selects and holds a version.
    plan = value("pin", "xyz@1.2.3", "--dry-run")["plan"]
    assert {"action": "pin", "name": "xyz", "version": "1.2.3"} in plan
    assert not value("versions", "xyz")["pinned"]
    value("pin", "xyz@1.2.3")
    assert value("current", "xyz") == {"name": "xyz", "version": "1.2.3", "pinned": True,
                                       "path": f"{profile}/current/aliases/xyz"}
    assert human("current", "xyz").strip() == "xyz@1.2.3 (pinned)"
    refused("use", "xyz@2", code="pinned")
    refused("pin", "xyz@2", code="pinned")
    refused("remove", "xyz@1.2.3", code="pinned")
    assert not value("pin", "xyz")["changed"] and not value("use", "xyz@1.2.3")["changed"]
    install(x110)  # explicit, but the pin holds the default
    assert installed() == ["1.1.0", "1.2.3", "2.0.0"] and current() == "1.2.3"
    value("mark-dependency", "xyz@1.2.3")
    value("mark-dependency", "xyz@1.1.0")
    assert value("info", "xyz")["reason"] == "dependency"
    value("autoremove")  # the pinned version stays although it is a dependency
    assert installed() == ["1.2.3", "2.0.0"]
    value("mark-explicit", "xyz")
    value("unpin", "xyz")
    assert current() == "1.2.3" and not value("versions", "xyz")["pinned"]
    assert not value("unpin", "xyz")["changed"]
    plan = value("remove", "xyz@1.2.3")["plan"]
    assert {"action": "default", "name": "xyz", "from": "1.2.3", "to": "2.0.0"} in plan
    assert installed() == ["2.0.0"] and current() == "2.0.0"
    value("pin", "xyz")
    assert value("current", "xyz")["pinned"]
    # The pinned version stays even when it is the only version of its name.
    for spec in ["xyz", "xyz@2.0.0", "xyz@2"]:
        refused("remove", spec, code="pinned")
    value("mark-dependency", "xyz")
    value("autoremove")
    assert installed() == ["2.0.0"] and value("current", "xyz")["pinned"]
    value("mark-explicit", "xyz")
    value("unpin", "xyz")
    value("remove", "xyz")  # the only version: a bare name is unique
    assert value("list") == [] and os.listdir(aliases) == []

    # Usage errors (exit 2) and failures (exit 1) of the new commands.
    install(x123)
    for args in [("use", "xyz"), ("versions", "xyz@1"), ("current",), ("unpin", "xyz@1"),
                 ("list", "xyz@1"), ("pin",), ("use",), ("versions", "a", "b"),
                 ("install", "xyz@1", "--key", key), ("use", "xyz@1", "--with", x123),
                 ("current", "xyz", "--dry-run"), ("versions", "xyz", "--dry-run")]:
        assert json.loads(run(*args, status=2).stderr)["error"]["code"] == "usage", args
    for args, code in [(("use", "xyz@9"), "not-found"), (("use", "none@1"), "not-found"),
                       (("current", "none"), "not-found"), (("versions", "none"), "not-found"),
                       (("list", "none"), "not-found"), (("pin", "xyz@9"), "not-found"),
                       (("unpin", "none"), "not-found"), (("info", "xyz@9"), "not-found"),
                       (("use", "xyz@>=1"), "invalid"), (("remove", "xyz@"), "invalid"),
                       (("install", "xyz@2"), "not-found")]:
        refused(*args, code=code)
    human("use", "xyz@9", status=1)
    before = snapshot(state)
    for args in [("use", "xyz@1.2.3"), ("pin", "xyz"), ("unpin", "xyz")]:
        assert value(*args, "--dry-run")["dry_run"] and snapshot(state) == before

    # Exact beats series for remove too (owner answer E): an installed generic
    # version `1` is removed by xyz@1; then the series 1.x is ambiguous again.
    install(package("xyz", "1"))
    install(x110)
    assert sorted(installed()) == ["1", "1.1.0", "1.2.3"]
    value("remove", "xyz@1")
    assert sorted(installed()) == ["1.1.0", "1.2.3"]
    refused("remove", "xyz@1", code="ambiguous")
    value("remove", "xyz@1.2.3")  # an exact version removes it
    assert installed() == ["1.1.0"]

    # install NAME@SPEC picks the newest match over installed and --with archives.
    reset()
    refused("install", "xyz@1", code="not-found")  # creates no state directory
    assert not state.exists()
    for args in [("remove", "xyz"), ("remove", "xyz@1"), ("use", "xyz@1"), ("pin", "xyz"),
                 ("pin", "xyz@1"), ("unpin", "xyz"), ("mark-explicit", "xyz"),
                 ("mark-dependency", "xyz"), ("protect", "xyz"), ("unprotect", "xyz")]:
        refused(*args, code="not-found")
        assert not state.exists(), args
    assert not value("autoremove")["changed"] and not state.exists()
    result = value("install", "xyz@1", "--with", x110, "--with", x123, "--with", x200, "--key", key)
    assert installed() == ["1.2.3"] and result["changed"]
    refused("install", "xyz@2", code="not-found")  # nothing is looked up elsewhere
    value("install", "xyz@1.1", "--with", x110, "--key", key)
    assert installed() == ["1.1.0", "1.2.3"] and current() == "1.1.0"
    value("install", "xyz@1.2")  # installed: no archive, no key, becomes default
    assert current() == "1.2.3"
    assert not value("install", "xyz")["changed"]  # bare: the newest installed release
    value("install", "xyz", "--with", x200, "--key", key)
    assert current() == "2.0.0"

    # Switching the default must validate the new merged tree.
    tool = package("tool", path="bin/tool")
    x300 = package("xyz", "3.0.0", path="bin/tool")
    install(tool)
    value("pin", "xyz")
    install(x300)  # stays non-default under the pin, so no conflict yet
    assert "3.0.0" in installed() and current() == "2.0.0"
    value("unpin", "xyz")
    refused("use", "xyz@3", code="conflict")
    refused("pin", "xyz@3", code="conflict")
    refused("install", x300, "--key", key, code="conflict")
    refused("remove", "xyz@2.0.0", code="conflict")  # 3.0.0 would become the default
    # A package may declare a conflict with other versions of its own name.
    x400 = package("xyz", "4.0.0", path="bin/xyz4", conflicts="xyz@<4.0.0")
    refused("install", x400, "--key", key, code="dependency")

    # Alias tampering is detected like a dirty active tree; mutations are refused.
    backup = scratch / "versions-backup"
    shutil.copytree(state, backup, symlinks=True)

    def restore():
        reset()
        shutil.copytree(backup, state, symlinks=True)
    target = aliases / "xyz@1"
    target.unlink()
    target.symlink_to("xyz@1.1.0")
    run("check", status=1)
    run("use", "xyz@1.1.0", status=1)
    assert os.readlink(target) == "xyz@1.1.0"
    restore()
    (aliases / "xyz@9").symlink_to("xyz@1.1.0")
    run("check", status=1)
    run("remove", "tool", status=1)
    restore()
    shutil.rmtree(aliases / "xyz@1.1.0")
    run("check", status=1)
    run("verify", "xyz@1.1.0", status=1)
    assert value("verify", "xyz@2")["ok"]
    restore()
    exact = aliases / "xyz@2.0.0"
    shutil.rmtree(exact)
    exact.symlink_to(f"{state}/store/{digest(x110)}/root")
    run("check", status=1)
    run("verify", "xyz", status=1)
    restore()
    # Any mode other than the scope's (0700 user, 0755 system as uid 0) is tampering.
    tampered = 0o700 if c["ROOT"] else 0o755
    aliases.chmod(tampered)
    run("check", status=1)
    run("use", "xyz@1.1.0", status=1)
    run("remove", "tool", status=1)
    assert aliases.stat().st_mode & 0o777 == tampered and current() == "2.0.0"
    restore()
    assert value("check")["ok"]

    # use and pin also validate the new merged link graph: x -> a/../a/f resolves
    # inside lf's alias tree (lf and d 1.0.0) until a default d 2.0.0 adds a -> .
    reset()
    install(package("lf", path="x", target="a/../a/f", dependency="d@<2.0.0"), package("d", "1.0.0", path="a/f"))
    value("pin", "d")
    install(package("d", "2.0.0", path="a", target="."))  # not merged under the pin
    assert installed("d") == ["1.0.0", "2.0.0"] and current("d") == "1.0.0"
    value("unpin", "d")
    refused("use", "d@2", code="package")
    refused("pin", "d@2", code="package")
    assert current("d") == "1.0.0" and not value("versions", "d")["pinned"]

    # Several versions of one dependency and name@version graph output.
    reset()
    lib1 = package("lib", "1.0.0", path="bin/lib")
    lib2 = package("lib", "2.0.0", path="bin/lib")
    app1 = package("app-one", dependency="lib@<2.0.0")
    app2 = package("app-two", dependency="lib@>=2.0.0")
    install(app1, lib1, lib2)
    assert installed("lib") == ["1.0.0"]
    install(app2, lib2)
    assert installed("lib") == ["1.0.0", "2.0.0"]
    assert current("lib") == "1.0.0"  # a dependency never steals the default
    assert value("info", "lib@2")["reason"] == "dependency"
    assert value("deps", "app-one") == ["lib@1.0.0"] and value("deps", "app-two") == ["lib@2.0.0"]
    assert value("rdeps", "lib@2") == ["app-two@1.0.0"] and value("rdeps", "lib") == ["app-one@1.0.0"]
    graph = value("graph", "app-two")
    assert graph["root"] == "app-two@1.0.0" and graph["nodes"] == ["app-two@1.0.0", "lib@2.0.0"]
    assert graph["edges"] == [{"from": "app-two@1.0.0", "to": "lib@2.0.0", "requirement": "lib@>=2.0.0"}]
    assert '"app-one@1.0.0" -> "lib@1.0.0";' in human("graph", "app-one")
    assert human("deps", "app-one").strip() == "lib@1.0.0"
    refused("remove", "lib@1.0.0", code="dependency")
    value("remove", "app-two")
    assert [p["version"] for p in value("autoremove", "--dry-run")["plan"]] == ["2.0.0"]
    value("autoremove")
    assert installed("lib") == ["1.0.0"]
    # autoremove may remove a name's default version; the plan reports the new default.
    reset()
    install(app1, lib1, lib2)
    install(app2, lib2)
    assert installed("lib") == ["1.0.0", "2.0.0"] and current("lib") == "1.0.0"
    value("remove", "app-one")
    plan = value("autoremove", "--dry-run")["plan"]
    assert plan == [{"action": "remove", "name": "lib", "version": "1.0.0"},
                    {"action": "default", "name": "lib", "from": "1.0.0", "to": "2.0.0"}], plan
    assert value("autoremove")["plan"] == plan
    assert installed("lib") == ["2.0.0"] and current("lib") == "2.0.0"
    assert value("deps", "app-two") == ["lib@2.0.0"] and value("check")["ok"]

    # Old database formats give one explicit error and are never rewritten.
    db_path = profile / os.readlink(profile / "current") / "database.json"
    old = json.loads(db_path.read_text())
    old["format"] = 2
    del old["selections"]
    db_path.write_text(json.dumps(old))
    before = db_path.read_bytes()
    for args in [("list",), ("check",), ("install", lib2, "--key", key), ("remove", "app-one")]:
        error = json.loads(run(*args, status=1).stderr)["error"]
        assert error == {"code": "invalid", "message": "unsupported database format: only formats 3, 4 and 5 are read; older development formats are not converted"}, error
    assert db_path.read_bytes() == before
    reset()

    # Fault matrices: an injected error and a self-SIGKILL at every checkpoint
    # leave the complete old or the complete new state; a retry completes it.
    def matrix(label, args, setup, old_state, new_state, expected_steps, trees):
        reset()
        setup()
        base = scratch / f"versions-{label}"
        if base.exists():
            shutil.rmtree(base)
        shutil.copytree(state, base, symlinks=True)

        def observed():
            return (tuple(installed()), current(), value("versions", "xyz")["pinned"])
        calibration = run(*args, executable=fault)
        steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
        assert len(steps) == expected_steps, (label, steps)
        assert any("aliases-written" in line for line in steps)
        assert sum(line.endswith(" alias-tree-written") for line in steps) == trees, (label, steps)
        assert observed() == new_state, (label, observed())
        for number in range(1, len(steps) + 1):
            for killed in [False, True]:
                reset()
                shutil.copytree(base, state, symlinks=True)
                injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                run(*args, executable=fault, status=-9 if killed else 1, environment=injected)
                assert value("check")["ok"], (label, number, killed)
                assert observed() in [old_state, new_state], (label, number, killed, observed())
                if observed() == old_state:
                    run(*args)
                assert observed() == new_state and value("check")["ok"]
        c["matrix"].append(f"{label}: {len(steps)} checkpoints, error and SIGKILL at each")

    def two():
        install(x123)
        install(x200)
        value("use", "xyz@1.2.3")
    matrix("install second version", ["install", x200, "--key", key], lambda: install(x123),
           (("1.2.3",), "1.2.3", False), (("1.2.3", "2.0.0"), "2.0.0", False), 17, 2)
    matrix("use", ["use", "xyz@2"], two,
           (("1.2.3", "2.0.0"), "1.2.3", False), (("1.2.3", "2.0.0"), "2.0.0", False), 12, 2)
    matrix("pin", ["pin", "xyz@2"], two,
           (("1.2.3", "2.0.0"), "1.2.3", False), (("1.2.3", "2.0.0"), "2.0.0", True), 12, 2)
    matrix("remove one of two versions", ["remove", "xyz@1.2.3"], two,
           (("1.2.3", "2.0.0"), "1.2.3", False), (("2.0.0",), "2.0.0", False), 11, 1)
    reset()
    print("spam-core: versions/aliases integration PASS", flush=True)
