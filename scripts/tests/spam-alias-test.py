"""Stage 8 #7 alias trees (D-090 as amended 2026-12-06), invoked only by the
BUILD-confined spam-core runner. Each exact alias is a tree of links holding the
version's files plus its dependency closure, so relative links between packages
work through every alias (PR #106 review finding); refusals, tampering at several
depths inside alias trees, and the fault matrices of the new checkpoints. Stage 8 #8
(D-093): the trees live in a profile's generation (`STATE/profiles/NAME/...`) and
link into the scope's shared store; `test` runs once in `default` and once in a
named profile. As uid 0 an explicit --root follows the system rules (0755).
"""
import hashlib
import json
import os
import shutil
import subprocess


def test(c, name="default"):
    package, key = c["package"], c["key"]
    state, env, fault, snapshot, scratch = c["state"], c["env"], c["fault"], c["snapshot"], c["scratch"]
    named = [] if name == "default" else ["--profile", name]
    prof = state / "profiles" / name
    aliases = prof / "current/aliases"
    # Exact alias directories have the scope's directory mode (D-093).
    tree_mode = 0o755 if c["ROOT"] else 0o700

    def run(*args, **kw):
        return c["run"](*args, *named, **kw)

    def value(*args, **kw):
        return c["value"](*args, *named, **kw)

    def wipe():
        if state.exists():
            shutil.rmtree(state)

    def reset():
        wipe()
        if named:
            c["run"]("profile", "create", name)

    def install(p, *candidates, **kw):
        args = ["install", p, "--key", key]
        for candidate in candidates:
            args += ["--with", candidate]
        return value(*args, **kw)

    def digest(archive):
        return hashlib.sha256(archive.read_bytes()).hexdigest()

    def runs(path):
        result = subprocess.run([path], capture_output=True, timeout=10)
        return result.returncode == 0 and b"Slopinux" in result.stdout

    def resolves(path, archive, inner="lib/engine"):
        return os.path.realpath(path) == f"{state}/store/{digest(archive)}/root/{inner}"

    def refused(*args, code):
        before = snapshot(state)
        result = run(*args, status=1)
        error = json.loads(result.stderr)["error"]
        assert error["code"] == code, (args, result.stderr)
        assert snapshot(state) == before, args
        if state.exists():
            assert value("check")["ok"]
        return error["message"]

    engine1 = package("engine", "1.0.0", path="lib/engine")
    engine2 = package("engine", "2.0.0", path="lib/engine")
    launch1 = package("launch", "1.0.0", path="bin/launch", target="../lib/engine", dependency="engine")
    launch2 = package("launch", "2.0.0", path="bin/launch", target="../lib/engine", dependency="engine")

    # The reviewer's reproduction: launch provides bin/launch -> ../lib/engine and
    # depends on engine, which provides lib/engine.
    reset()
    install(launch1, engine1)
    assert runs(prof / "current/tree/bin/launch")
    for alias in ["launch", "launch@1", "launch@1.0", "launch@1.0.0"]:
        assert runs(aliases / alias / "bin/launch"), alias
        assert resolves(aliases / alias / "bin/launch", engine1), alias
    assert (aliases / "launch@1.0.0").is_dir() and not (aliases / "launch@1.0.0").is_symlink()
    assert os.readlink(aliases / "launch@1.0.0/lib/engine") == f"{state}/store/{digest(engine1)}/root/lib/engine"
    assert os.readlink(aliases / "launch@1.0.0/bin/launch") == "../lib/engine"
    assert sorted(os.listdir(aliases / "engine@1.0.0")) == ["lib"]  # no reverse dependencies
    assert value("check")["ok"] and value("verify", "launch@1.0.0")["ok"]
    assert value("files", "launch") == [f"{prof}/current/tree/bin", f"{prof}/current/tree/bin/launch"]

    # Two versions of launch: the non-default one works through its alias.
    install(launch2)
    assert value("current", "launch")["version"] == "2.0.0"
    value("use", "launch@1.0.0")
    value("use", "launch@2")
    for alias in ["launch@1.0.0", "launch@1", "launch@2.0.0", "launch"]:
        assert runs(aliases / alias / "bin/launch"), alias
    assert value("files", "launch@1") == [f"{prof}/current/aliases/launch@1.0.0/bin",
                                          f"{prof}/current/aliases/launch@1.0.0/bin/launch"]
    shown = value("versions", "launch")["aliases"]
    assert all(a["path"] == f"{prof}/current/aliases/{a['alias']}" for a in shown)

    # Two versions of engine: each launch version reaches the engine version its
    # dependency edge names, default or not.
    reset()
    a1 = package("launch", "1.0.0", path="bin/launch", target="../lib/engine", dependency="engine@<2.0.0")
    a2 = package("launch", "2.0.0", path="bin/launch", target="../lib/engine", dependency="engine@>=2.0.0")
    install(a1, engine1)
    install(a2, engine2)
    assert [r["version"] for r in value("list", "engine")] == ["1.0.0", "2.0.0"]
    assert value("current", "engine")["version"] == "1.0.0"  # a dependency never moves it
    assert value("current", "launch")["version"] == "2.0.0"
    for alias, archive in [("launch@1.0.0", engine1), ("launch@1", engine1),
                           ("launch@2.0.0", engine2), ("launch", engine2)]:
        assert runs(aliases / alias / "bin/launch"), alias
        assert resolves(aliases / alias / "bin/launch", archive), alias
    # The active tree merges default versions only (engine 1.0.0 here).
    assert resolves(prof / "current/tree/bin/launch", engine1)
    for spec in ["launch@1.0.0", "launch@2.0.0", "engine@1.0.0", "engine@2.0.0"]:
        assert value("verify", spec)["ok"], spec
    value("remove", "launch@1.0.0")
    assert sorted(os.listdir(aliases)) == sorted([
        "engine", "engine@1", "engine@1.0", "engine@1.0.0", "engine@2", "engine@2.0", "engine@2.0.0",
        "launch", "launch@2", "launch@2.0", "launch@2.0.0"])
    assert runs(aliases / "launch/bin/launch") and value("check")["ok"]

    # New refusals, before staging and with no change on disk. Two members of one
    # dependency closure providing the same path (owner to confirm, D-090).
    reset()
    lib1 = package("lib", "1.0.0", path="bin/lib")
    lib2 = package("lib", "2.0.0", path="bin/lib")
    left = package("left", dependency="lib@<2.0.0")
    right = package("right", dependency="lib@>=2.0.0")
    install(left, lib1)
    install(right, lib2)  # fine: no closure holds both lib versions
    app = package("app", dependency="left;right")
    message = refused("install", app, "--key", key, code="conflict")
    assert "aliases/app@1.0.0/bin/lib" in message and "lib@1.0.0" in message and "lib@2.0.0" in message, message
    # A link that does not resolve inside its own alias tree.
    orphan = package("orphan", path="bin/orphan", target="../lib/none")
    message = refused("install", orphan, "--key", key, code="conflict")
    assert "aliases/orphan@1.0.0/bin/orphan" in message and "does not resolve" in message, message
    # A link escaping its alias tree through a non-default dependency version, while
    # the active tree (default d 1.0.0) is fine: x -> a/../a/f with a -> . escapes.
    install(package("d", "1.0.0", path="a/f"))
    d2 = package("d", "2.0.0", path="a", target=".")
    up = package("up", path="x", target="a/../a/f", dependency="d@>=2.0.0")
    message = refused("install", up, "--with", d2, "--key", key, code="conflict")
    assert "aliases/up@1.0.0" in message and "Symlink" in message, message
    assert value("check")["ok"]

    # check and the pre-mutation audit detect tampering at every depth of an alias
    # tree: a missing entry, an extra entry, a changed link text, a changed mode.
    reset()
    install(launch1, engine1)
    install(launch2)
    backup = scratch / "alias-backup"
    if backup.exists():
        shutil.rmtree(backup)
    shutil.copytree(state, backup, symlinks=True)

    def restore():
        wipe()
        shutil.copytree(backup, state, symlinks=True)

    tree = aliases / "launch@1.0.0"

    def replace_link(path, text):
        path.unlink()
        path.symlink_to(text)
    tampering = [
        ("missing file link", lambda: (tree / "lib/engine").unlink()),
        ("missing directory", lambda: shutil.rmtree(tree / "lib")),
        ("missing exact tree", lambda: shutil.rmtree(tree)),
        ("extra top entry", lambda: (tree / "extra").write_text("x")),
        ("extra nested entry", lambda: (tree / "lib/extra").symlink_to("engine")),
        ("extra alias", lambda: (aliases / "launch@9.0.0").mkdir(mode=0o700)),
        ("changed link text", lambda: replace_link(tree / "bin/launch", "../lib/other")),
        ("changed file link", lambda: replace_link(tree / "lib/engine", f"{state}/store/{digest(launch1)}/root/bin/launch")),
        ("changed partial link", lambda: replace_link(aliases / "launch@1", "launch@2.0.0")),
        ("exact tree as link", lambda: (shutil.rmtree(tree), tree.symlink_to(f"{state}/store/{digest(launch1)}/root"))),
        ("changed tree mode", lambda: tree.chmod(0o700 if tree_mode == 0o755 else 0o755)),
        ("changed directory mode", lambda: (tree / "lib").chmod(0o700)),
        ("changed nested mode", lambda: (aliases / "engine@1.0.0/lib").chmod(0o750)),
    ]
    root_mismatch = {
        "missing directory": f"missing or unmanaged active paths in {aliases}/launch@1.0.0/: missing entry lib",
        "extra top entry": f"missing or unmanaged active paths in {aliases}/launch@1.0.0/: unexpected entry extra",
        "extra nested entry": f"missing or unmanaged active paths in {aliases}/launch@1.0.0/lib/: unexpected entry extra",
    }
    for label, change in tampering:
        restore()
        change()
        after = snapshot(state)
        for args in [("check",), ("use", "launch@1.0.0"), ("mark-dependency", "launch"),
                     ("remove", "launch@2.0.0"), ("install", engine2, "--key", key)]:
            error = json.loads(run(*args, status=1).stderr)["error"]
            assert error["code"] == "modified", (label, args, error)
            if args == ("check",) and label in root_mismatch:
                assert root_mismatch[label] in error["message"], (label, error)
        assert snapshot(state) == after, label
        if label != "extra alias":  # verify checks the entries of one version
            spec = "engine@1.0.0" if "nested mode" in label else "launch@1.0.0"
            assert run("verify", spec, status=1), label
    restore()
    assert value("check")["ok"]

    # check validates every alias tree's link graph, not only the files on disk: an
    # optional dependency that the database no longer selects leaves bin/launch
    # dangling in the expected tree, which check reports (before: check PASS).
    reset()
    optional = package("launch", "3.0.0", path="bin/launch", target="../lib/engine", optional="engine")
    value("install", optional, "--with", engine1, "--with-optional", "--key", key)
    assert runs(aliases / "launch@3.0.0/bin/launch") and value("check")["ok"]
    db_path = prof / os.readlink(prof / "current") / "database.json"
    data = json.loads(db_path.read_text())
    for record in data["packages"]:
        if record["name"] == "launch":
            record["with_optional"] = False
    db_path.write_text(json.dumps(data, separators=(",", ":")))
    error = json.loads(run("check", status=1).stderr)["error"]
    assert error["code"] == "conflict" and "aliases/launch@3.0.0/bin/launch" in error["message"], error
    run("mark-dependency", "engine", status=1)
    reset()

    # Fault matrices: an injected error and a self-SIGKILL at every checkpoint,
    # including one alias-tree-written per exact alias.
    def matrix(label, args, setup, observe, old_state, new_state, expected_steps, trees):
        reset()
        setup()
        base = scratch / f"alias-{label}"
        if base.exists():
            shutil.rmtree(base)
        shutil.copytree(state, base, symlinks=True)
        calibration = run(*args, executable=fault)
        steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
        assert len(steps) == expected_steps, (label, steps)
        assert sum(line.endswith(" alias-tree-written") for line in steps) == trees, (label, steps)
        assert observe() == new_state, (label, observe())
        for number in range(1, len(steps) + 1):
            for killed in [False, True]:
                wipe()
                shutil.copytree(base, state, symlinks=True)
                injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                run(*args, executable=fault, status=-9 if killed else 1, environment=injected)
                assert value("check")["ok"], (label, number, killed)
                assert observe() in [old_state, new_state], (label, number, killed, observe())
                if observe() == old_state:
                    run(*args)
                assert observe() == new_state and value("check")["ok"]
                assert runs(aliases / "launch@1.0.0/bin/launch")
        c["matrix"].append(f"{label} ({name}): {len(steps)} checkpoints ({trees} alias trees), error and SIGKILL at each")

    def launched():
        return (tuple(r["version"] for r in value("list", "launch")), value("current", "launch")["version"])
    # Installing a package with its dependency into an empty state.
    reset()
    calibration = run("install", launch1, "--with", engine1, "--key", key, executable=fault)
    steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
    assert len(steps) == 22 and sum(line.endswith(" alias-tree-written") for line in steps) == 2, steps
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            run("install", launch1, "--with", engine1, "--key", key,
                executable=fault, status=-9 if killed else 1, environment=injected)
            assert value("check")["ok"], (number, killed)
            assert [r["name"] for r in value("list")] in [[], ["engine", "launch"]], (number, killed)
            install(launch1, engine1)
            assert runs(aliases / "launch@1.0.0/bin/launch") and value("check")["ok"]
    c["matrix"].append(f"alias: install with a dependency ({name}): {len(steps)} checkpoints (2 alias trees), error and SIGKILL at each")
    matrix("alias: install a second version", ["install", launch2, "--key", key],
           lambda: install(launch1, engine1), launched,
           (("1.0.0",), "1.0.0"), (("1.0.0", "2.0.0"), "2.0.0"), 18, 3)

    def both():
        install(launch1, engine1)
        install(launch2)
    matrix("alias: use", ["use", "launch@1"], both, launched,
           (("1.0.0", "2.0.0"), "2.0.0"), (("1.0.0", "2.0.0"), "1.0.0"), 13, 3)
    matrix("alias: remove one of two versions", ["remove", "launch@2.0.0"], both, launched,
           (("1.0.0", "2.0.0"), "2.0.0"), (("1.0.0",), "1.0.0"), 12, 2)
    assert (aliases / "launch@1.0.0").stat().st_mode & 0o7777 == tree_mode
    reset()
    print(f"spam-core: alias trees integration PASS (profile {name})", flush=True)
