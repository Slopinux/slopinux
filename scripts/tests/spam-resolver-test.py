"""Item #6 integration, invoked only by the BUILD-confined spam-core runner."""
import json
import os
import shutil


def test(c):
    run, value, package = c["run"], c["value"], c["package"]
    key, state, env, fault = c["key"], c["state"], c["env"], c["fault"]
    profile = c["profile"]

    def reset():
        if state.exists():
            shutil.rmtree(state)

    def install(p, *candidates, **kw):
        args = ["install", p, "--key", key]
        for candidate in candidates:
            args += ["--with", candidate]
        return value(*args, **kw)

    def names():
        return {p["name"] for p in value("list")}

    def refused(*args, status=1):
        pointer = os.readlink(profile / "current") if (profile / "current").is_symlink() else None
        result = run(*args, status=status)
        assert json.loads(result.stderr)["error"]["code"] in {"dependency", "package", "conflict", "usage"}
        assert (os.readlink(profile / "current") if (profile / "current").is_symlink() else None) == pointer
        assert value("check")["ok"]

    reset()
    leaf = package("leaf")
    lib = package("lib", dependency="leaf")
    lib2 = package("lib", "2.0.0", dependency="leaf")
    app = package("app", dependency="lib@>=1.0.0,<2.0.0")
    other = package("other", dependency="leaf")
    missing = package("missing", dependency="no-such-package")
    refused("install", missing, "--key", key)
    # The original core suite installed alpha in a separate default HOME root.
    # This profile must not borrow it or change its explicit reason.
    default_alpha = c["home"] / ".local/share/spam/profiles/default/current/tree/bin/alpha"
    assert default_alpha.exists()  # as uid 0 through --user (D-093 answer J)
    cross = package("cross-profile", dependency="alpha")
    refused("install", cross, "--key", key)
    assert default_alpha.exists()
    plan = value("install", app, "--with", lib, "--with", leaf, "--key", key, "--dry-run")
    assert {p["name"] for p in plan["plan"]} == {"app", "lib", "leaf"}
    assert not (profile / "current").exists()
    install(app, lib, leaf)
    assert names() == {"app", "lib", "leaf"}
    assert value("info", "app")["reason"] == "explicit"
    assert value("info", "lib")["reason"] == value("info", "leaf")["reason"] == "dependency"
    # Graph queries print name@version (Stage 8 #7).
    assert value("deps", "app") == ["leaf@1.0.0", "lib@1.0.0"]
    assert value("rdeps", "leaf") == ["app@1.0.0", "lib@1.0.0"]
    graph = value("graph", "app")
    assert graph["profile"] == "default" and graph["root"] == "app@1.0.0"
    assert {(e["from"], e["to"]) for e in graph["edges"]} == {("app@1.0.0", "lib@1.0.0"), ("lib@1.0.0", "leaf@1.0.0")}
    refused("remove", "leaf")
    # Stage 8 #7: lib 2.0.0 would be added beside 1.0.0 (app keeps its lib),
    # not refused as a replacement; preview it without changing the state.
    plan = value("install", lib2, "--key", key, "--dry-run")["plan"]
    assert {(p["action"], p.get("version")) for p in plan} == {("install", "2.0.0"), ("default", None)}
    install(other)  # Existing signed store archives are real candidates.
    value("remove", "app")
    preview = value("autoremove", "--dry-run")
    assert [p["name"] for p in preview["plan"]] == ["lib"] and "lib" in names()
    value("autoremove")
    assert names() == {"other", "leaf"}
    value("remove", "other")
    value("protect", "leaf")
    assert not value("autoremove")["changed"] and names() == {"leaf"}
    value("unprotect", "leaf")
    value("autoremove")
    assert names() == set()

    # Explicit promotion and protection retain the complete transitive closure.
    install(app, lib, leaf)
    install(lib)
    value("remove", "app")
    value("autoremove")
    assert names() == {"lib", "leaf"} and value("info", "lib")["reason"] == "explicit"
    value("mark-dependency", "lib")
    value("protect", "lib")
    value("autoremove")
    assert names() == {"lib", "leaf"}
    value("unprotect", "lib")
    value("autoremove")
    assert not names()

    # Prefer installed versions even when a newer compatible local archive exists.
    install(lib, leaf)
    plain = package("plain", dependency="lib")
    install(plain, lib2)
    assert value("info", "lib")["version"] == "1.0.0"
    # Installed versions stay; a constraint adds a second version as a
    # dependency, which never changes the explicit default (Stage 8 #7).
    upgrade_app = package("new-app", dependency="lib@>=2.0.0")
    install(upgrade_app, lib2)
    assert [p["version"] for p in value("list", "lib")] == ["1.0.0", "2.0.0"]
    assert value("info", "lib")["version"] == "1.0.0"
    assert value("info", "lib")["reason"] == "explicit"
    assert value("info", "lib@2")["reason"] == "dependency"
    reset()
    # Descending version order is deterministic for supplied candidates.
    install(plain, lib, lib2, leaf)
    assert value("info", "lib")["version"] == "2.0.0"
    reset()

    provider = package("provider", provides="tls@3.0.0")
    provider2 = package("provider2", provides="tls@3.0.0")
    consumer = package("consumer", dependency="tls@>=3.0.0")
    install(consumer, provider)
    assert value("deps", "consumer") == ["provider@1.0.0"]
    refused("remove", "provider")
    install(provider2)
    value("remove", "provider")
    assert value("deps", "consumer") == ["provider2@1.0.0"]
    conflict = package("conflict", conflicts="tls@>=3.0.0")
    refused("install", conflict, "--key", key)
    reset()
    a = package("a", dependency="b")
    b = package("b", dependency="a")
    refused("install", a, "--with", b, "--key", key)
    selfcycle = package("selfcycle", dependency="selfcycle")
    refused("install", selfcycle, "--key", key)
    optional = package("optional-app", optional="leaf")
    install(optional)
    assert value("deps", "optional-app") == [] and names() == {"optional-app"}
    refused("install", optional, "--with-optional", "--key", key)
    value("install", optional, "--with-optional", "--with", leaf, "--key", key)
    assert value("deps", "optional-app") == ["leaf@1.0.0"]
    # New processes reconstruct the selected optional edge from stored state.
    refused("remove", "leaf")
    value("remove", "optional-app")
    value("autoremove")
    assert not names()

    # An unused candidate is still signature checked; candidate paths are bounded
    # regular files, never implicitly trusted archives or a repository scan.
    bad = package("bad")
    raw = bytearray(bad.read_bytes())
    raw[-1] ^= 1
    bad.write_bytes(raw)
    refused("install", leaf, "--with", bad, "--key", key)
    for args in [("list", "--with", leaf), ("autoremove", "--with-optional"), ("install", leaf, "--key", key, "--with")]:
        refused(*args, status=2)

    # Stage 8 #7 (D-090) dropped the development formats 1 and 2: they are
    # refused with one explicit error and never rewritten (formerly: v1 read).
    install(leaf)
    db_path = profile / os.readlink(profile / "current") / "database.json"
    legacy = json.loads(db_path.read_text())
    legacy["format"] = 1
    del legacy["selections"]
    for p in legacy["packages"]:
        del p["with_optional"]
    db_path.write_text(json.dumps(legacy))
    before = db_path.read_bytes()
    for args in [("check",), ("deps", "leaf"), ("protect", "leaf")]:
        assert "unsupported database format" in json.loads(run(*args, status=1).stderr)["error"]["message"]
    assert db_path.read_bytes() == before
    reset()
    install(leaf)

    # Dirty/unmanaged state is still refused before dependency installation.
    unmanaged = profile / "current/tree/unmanaged"
    unmanaged.write_text("keep me")
    run("install", app, "--with", lib, "--with", leaf, "--key", key, status=1)
    assert unmanaged.read_text() == "keep me"
    unmanaged.unlink()
    reset()

    # Full dependency transaction fault matrix: three store objects, one commit.
    args = ["install", app, "--with", lib, "--with", leaf, "--key", key]
    calibration = run(*args, executable=fault)
    steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
    # 24 before Stage 8 #7 added aliases-written; three alias trees since its amendment.
    assert len(steps) == 28 and sum(line.endswith(" alias-tree-written") for line in steps) == 3
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            run(*args, executable=fault, status=-9 if killed else 1, environment=injected)
            assert value("check")["ok"]
            assert names() in [set(), {"app", "lib", "leaf"}], (number, killed, names())
            install(app, lib, leaf)
            assert names() == {"app", "lib", "leaf"} and value("check")["ok"]
    c["matrix"].append("dependency install: 28 checkpoints, error and SIGKILL at each")
    # Autoremove all unreachable dependencies together, preserving a protected root.
    value("mark-dependency", "app")
    value("protect", "leaf")
    backup = c["scratch"] / "resolver-backup"
    shutil.copytree(state, backup, symlinks=True)
    calibration = run("autoremove", executable=fault)
    steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
    # 9 before Stage 8 #7 added aliases-written; one alias tree (leaf) since its amendment.
    assert len(steps) == 11 and sum(line.endswith(" alias-tree-written") for line in steps) == 1
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            shutil.copytree(backup, state, symlinks=True)
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            run("autoremove", executable=fault, status=-9 if killed else 1, environment=injected)
            assert value("check")["ok"]
            assert names() in [{"app", "lib", "leaf"}, {"leaf"}]
            value("autoremove")
            assert names() == {"leaf"} and value("check")["ok"]
    c["matrix"].append("autoremove: 11 checkpoints, error and SIGKILL at each")
    print("spam-core: dependency resolver integration PASS", flush=True)
