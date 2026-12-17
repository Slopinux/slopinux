#!/usr/bin/env python3
"""Core CLI/transaction tests. All writes are under BUILD/test/spam-core.
Fault and SIGKILL checkpoints run only in the separately audited test binary.
"""
import fcntl
import hashlib
import json
import os
import resource
import signal
import stat
from pathlib import Path
import shutil
import subprocess
import time

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
cli = build / "bin/spam"
fault = build / "bin/spam-fault"
fixture = build / "bin/spam-core-fixture"
scratch = build / "test/spam-core"
if scratch.exists():
    shutil.rmtree(scratch)
scratch.mkdir(parents=True, mode=0o700)
state = scratch / "state"
# Stage 8 #8 (D-093): each profile has its own current/generations.
profile = state / "profiles/default"
home = scratch / "home"
home.mkdir(mode=0o700)
env = dict(os.environ, HOME=str(home))
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
report = reports / f"spam-core-{stamp}.txt"
checks = 0
matrix = []
# Stage 8 #8 (D-093): uid 0 without a scope flag means the system scope
# (/var/lib/spam). A host suite must never touch it, also when CI runs it as
# root: every invocation as uid 0 must name its own --root or use --user (root's
# own user scope under the test HOME, D-093 answer J), and /var/lib/spam is
# compared before and after the whole suite.
ROOT = os.geteuid() == 0
skipped = []
system_state = Path("/var/lib/spam")


def invoke(args, *, executable=cli, status=0, environment=env, add_root=True, setup=None):
    global checks
    command = [str(executable), *map(str, args)]
    if add_root:
        command += ["--root", str(state)]
    if ROOT and not {"--root", "--user", "--help", "--version"} & set(command[1:]):
        raise AssertionError(f"as uid 0 a host test must pass --root or --user (would use /var/lib/spam): {command}")
    result = subprocess.run(command, cwd=scratch, env=environment,
                            capture_output=True, timeout=30, preexec_fn=setup)
    checks += 1
    assert status is None or result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
    return result


def run(*args, **kwargs):
    return invoke([*args, "--json"], **kwargs)


def value(*args, **kwargs):
    return json.loads(run(*args, **kwargs).stdout)


def package(name, version="1.0.0", path=None, target="", dependency="", architecture="x86_64", mode="755", optional="", provides="", conflicts=""):
    global checks
    path = path or f"bin/{name}"
    result = subprocess.run([fixture, "build", name, version, path, target,
                             dependency, architecture, mode, optional, provides, conflicts], input=payload, capture_output=True, timeout=10)
    checks += 1
    assert result.returncode == 0, result.stderr
    dest = scratch / f"{name}-{version}-{checks}.slpkg"
    dest.write_bytes(result.stdout)
    return dest


def install(archive, **kwargs):
    return value("install", archive, "--key", key, **kwargs)


def snapshot(path):
    if not path.exists():
        return None
    entries = []
    for p in sorted(path.rglob("*")):
        rel = str(p.relative_to(path))
        if p.is_symlink():
            entries.append((rel, "link", os.readlink(p)))
        elif p.is_dir():
            entries.append((rel, "dir", p.stat().st_mode & 0o7777))
        else:
            entries.append((rel, "file", p.stat().st_mode & 0o7777, hashlib.sha256(p.read_bytes()).hexdigest()))
    return entries


def metadata(path):
    """lstat metadata of every entry under `path` (type and mode, owner, size,
    modification and change times, link text). Nothing is opened or read, and
    entries this user may not list are recorded as unlistable, so a non-root run
    works beside a real, root-owned /var/lib/spam and still sees any change made
    where it can look."""
    try:
        top = os.lstat(path)
    except FileNotFoundError:
        return None
    entries = []

    def entry(p, st):
        link = ""
        if os.path.islink(p):
            try:
                link = os.readlink(p)
            except OSError as e:
                link = f"unreadable link: {e.errno}"
        return (str(p), st.st_mode, st.st_uid, st.st_gid, st.st_size, st.st_mtime_ns, st.st_ctime_ns, link)

    def walk(directory):
        try:
            names = sorted(os.listdir(directory))
        except OSError as e:
            entries.append((str(directory), f"unlistable: {e.errno}"))
            return
        for name in names:
            p = directory / name
            try:
                st = os.lstat(p)
            except OSError as e:
                entries.append((str(p), f"unexaminable: {e.errno}"))
                continue
            entries.append(entry(p, st))
            if stat.S_ISDIR(st.st_mode):
                walk(p)
    entries.append(entry(path, top))
    if stat.S_ISDIR(top.st_mode):
        walk(path)
    return entries


def names():
    return {p["name"] for p in value("list")}


def restore():
    if state.exists():
        shutil.rmtree(state)
    shutil.copytree(backup, state, symlinks=True)


def skip(what, why):
    skipped.append(what)
    print(f"spam-core: SKIP as uid 0: {what}: {why}", flush=True)


system_before = metadata(system_state)
try:
    payload = (build / "bin/slophello").read_bytes()
    result = subprocess.run([fixture, "key"], capture_output=True, timeout=10)
    assert result.returncode == 0 and len(result.stdout) == 32
    key = scratch / "key.pub"
    key.write_bytes(result.stdout)
    alpha = package("alpha")
    beta = package("beta")
    collision = package("other", path="bin/alpha")
    upgrade = package("alpha", "2.0.0")
    dependency = package("needs", dependency="missing")
    wrongarch = package("wrongarch", architecture="aarch64")
    unreadable = package("unreadable", mode="000")
    # Every link must resolve inside its own alias tree (D-090 amendment), so the
    # first link reaches a/f through its dependency; a later default version of
    # that dependency turns a into "." and the merged active tree would escape.
    linkbase = package("linkdir", "1.0.0", path="a/f")
    linkfirst = package("linkfirst", path="x", target="a/../a/f", dependency="linkdir@<2.0.0")
    linksecond = package("linkdir", "2.0.0", path="a", target=".")

    # A private leaf cannot make a writable ancestor trustworthy (the CI workspace
    # failure in PR #100). Only root-owned sticky ancestors have an exception.
    state_parent = scratch / "state-ancestor"
    state_parent.mkdir(mode=0o700)
    private = state_parent / "private"
    private.mkdir(mode=0o700)
    modes = [0o775, 0o757] + ([0o1777] if os.geteuid() != 0 else [])
    for mode in modes:
        state_parent.chmod(mode)
        try:
            rejected = run("list", "--root", private / "state",
                           add_root=False, status=1)
            assert json.loads(rejected.stderr)["error"] == {
                "code": "invalid", "message": "unsafe state path ancestor"}
            assert not (private / "state").exists()
        finally:
            state_parent.chmod(0o700)
    assert value("list", "--root", private / "state", add_root=False) == []
    assert not (private / "state").exists()

    assert value("list") == [] and not state.exists()
    assert value("install", alpha, "--key", key, "--dry-run")["dry_run"]
    assert not state.exists()
    assert value("check")["ok"] and not state.exists()
    before = snapshot(scratch)
    # The default user state is under the test HOME (as uid 0: root's own user
    # scope through --user, D-093 answer J).
    assert value("install", alpha, "--key", key, *(["--user"] if ROOT else []), add_root=False)["changed"]
    assert (home / ".local/share/spam/profiles/default/current/tree/bin/alpha").exists()
    # The explicit root remains independent of the default root.
    assert not state.exists()
    assert install(alpha, add_root=True)["changed"]
    assert names() == {"alpha"}
    assert value("info", "alpha")["reason"] == "explicit"
    assert value("owns", "bin/alpha") == ["alpha"]
    assert value("owns", profile / "current/tree/bin/alpha") == ["alpha"]
    assert str(profile / "current/tree/bin/alpha") in value("files", "alpha")
    assert value("verify", "alpha")["ok"] and value("check")["ok"]
    result = subprocess.run([profile / "current/tree/bin/alpha"], capture_output=True, timeout=10)
    assert result.returncode == 0 and b"Slopinux" in result.stdout
    old = os.readlink(profile / "current")
    assert not install(alpha)["changed"] and os.readlink(profile / "current") == old
    before = snapshot(state)
    assert install(beta, environment=env)["changed"]
    assert names() == {"alpha", "beta"}
    for command in ["mark-dependency", "protect", "unprotect", "mark-explicit"]:
        value(command, "alpha")
    value("mark-dependency", "alpha")
    value("protect", "alpha")
    info = value("info", "alpha")
    assert info["reason"] == "dependency" and info["protected"]
    assert {p["name"] for p in value("list", "--dependencies")} == {"alpha"}
    value("unprotect", "alpha")
    assert value("info", "alpha")["reason"] == "dependency"
    install(alpha)
    assert value("info", "alpha")["reason"] == "explicit"
    before = snapshot(state)
    for args in [("install", upgrade, "--key", key), ("remove", "alpha"), ("protect", "alpha")]:
        assert value(*args, "--dry-run")["dry_run"]
        assert snapshot(state) == before
    for archive in [collision, dependency, wrongarch, unreadable]:
        run("install", archive, "--key", key, status=1)
        assert snapshot(state) == before
    value("install", linkfirst, "--with", linkbase, "--key", key)
    merged_before = snapshot(state)
    run("install", linksecond, "--key", key, status=1)
    assert snapshot(state) == merged_before
    value("remove", "linkfirst")
    value("remove", "linkdir")
    # Stage 8 #7: a second version is added beside the first, not replacing it.
    install(upgrade)
    assert value("info", "alpha")["version"] == "2.0.0"
    assert [p["version"] for p in value("list", "alpha")] == ["1.0.0", "2.0.0"]
    assert value("check")["ok"]
    value("remove", "beta")
    assert names() == {"alpha"} and not (profile / "current/tree/bin/beta").exists()
    # Original data and old generations remain available; remove publishes a new tree.
    assert len(list((profile / "generations").iterdir())) > 1
    run("remove", "alpha", status=1)  # ambiguous with two versions installed
    value("remove", "alpha@2.0.0")
    value("remove", "alpha")
    assert value("list") == [] and value("check")["ok"]
    install(alpha)
    shutil.rmtree(state)
    install(alpha)
    backup = scratch / "baseline"
    shutil.copytree(state, backup, symlinks=True)

    # Modified payloads, unexpected files and changed active links block mutations.
    db = json.loads((profile / "current/database.json").read_text())
    stored = state / "store" / db["packages"][0]["archive"] / "root/bin/alpha"
    stored.write_bytes(b"user modification")
    verify_error = json.loads(run("verify", "alpha", status=1).stderr)["error"]
    assert verify_error["code"] == "modified" and "mutation refused" not in verify_error["message"], verify_error
    remove_error = json.loads(run("remove", "alpha", status=1).stderr)["error"]
    assert remove_error["code"] == "modified" and remove_error["message"].endswith("; mutation refused"), remove_error
    assert f"store/{db['packages'][0]['archive']}/root/bin/alpha" in verify_error["message"], verify_error
    assert stored.read_bytes() == b"user modification"
    restore()
    # Issue #181: a removed package's store object is still audited by check,
    # and reusing it reports its digest, package and recovery.
    install(beta)
    beta_db = json.loads((profile / "current/database.json").read_text())
    beta_digest = next(p["archive"] for p in beta_db["packages"] if p["name"] == "beta")
    value("remove", "beta")
    beta_object = state / "store" / beta_digest
    assert (beta_object / "root/bin/beta").exists()
    stored_beta = beta_object / "root/bin/beta"
    stored_beta.write_bytes(b"damaged unused object")
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified", check_error
    assert f"store/{beta_digest}/root/bin/beta" in check_error["message"], check_error
    lines = invoke(["check"], status=1).stderr.splitlines()
    assert not any(line.startswith(b"check: PASS") for line in lines), lines
    reuse_error = json.loads(run("install", beta, "--key", key, status=1).stderr)["error"]
    assert reuse_error["code"] == "modified", reuse_error
    assert beta_digest in reuse_error["message"] and "beta@1.0.0" in reuse_error["message"], reuse_error
    assert f"remove {beta_object}/" in reuse_error["message"], reuse_error
    assert "next install fetches the archive again" in reuse_error["message"], reuse_error
    # Removing the damaged object is the documented recovery: the next install
    # unpacks it again and check passes.
    shutil.rmtree(beta_object)
    install(beta)
    assert stored_beta.read_bytes() != b"damaged unused object"
    assert value("check")["ok"]
    restore()
    # Other damage in an object no profile uses still names its digest and path.
    install(beta)
    beta_db = json.loads((profile / "current/database.json").read_text())
    beta_digest = next(p["archive"] for p in beta_db["packages"] if p["name"] == "beta")
    value("remove", "beta")
    beta_object = state / "store" / beta_digest
    archive_file = beta_object / "package.slpkg"
    original_archive = archive_file.read_bytes()
    archive_mode = stat.S_IMODE(archive_file.stat().st_mode)
    archive_file.write_bytes(original_archive[:-1] + bytes([original_archive[-1] ^ 1]))
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified", check_error
    assert f"store/{beta_digest}/package.slpkg" in check_error["message"], check_error
    archive_file.unlink()
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified", check_error
    assert f"store/{beta_digest}/package.slpkg" in check_error["message"], check_error
    archive_file.write_bytes(original_archive)
    archive_file.chmod(archive_mode)
    (beta_object / "stray").write_bytes(b"x")
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified", check_error
    assert f"missing or unmanaged files in store/{beta_digest}/: unexpected entry stray" in check_error["message"], check_error
    (beta_object / "stray").unlink()
    shutil.rmtree(beta_object / "root")
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified", check_error
    assert f"store/{beta_digest}/root" in check_error["message"], check_error
    restore()
    # Issue #177: a top-level mismatch in a store object names the object, its
    # root directory and the first unexpected or missing entry.
    object_root = state / "store" / db["packages"][0]["archive"] / "root"
    for tree_root in (profile / "current/tree", object_root, profile / "current/aliases"):
        malicious = tree_root / "x\ncheck: PASS"
        malicious.write_bytes(b"x")
        lines = invoke(["check"], status=1).stderr.splitlines()
        assert any(b"unexpected entry" in line for line in lines), lines
        assert not any(line.startswith(b"check: PASS") for line in lines), lines
        malicious.unlink()
    (object_root / "stray").write_bytes(b"x")
    error = json.loads(run("check", status=1).stderr)["error"]
    assert error["code"] == "modified", error
    assert f"missing or unmanaged files in store/{db['packages'][0]['archive']}/root/: unexpected entry stray" in error["message"], error
    restore()
    shutil.rmtree(object_root / "bin")
    error = json.loads(run("check", status=1).stderr)["error"]
    assert error["code"] == "modified", error
    assert f"missing or unmanaged files in store/{db['packages'][0]['archive']}/root/: missing entry bin" in error["message"], error
    restore()
    extra = profile / "current/tree/bin/user-data"
    extra.write_bytes(b"preserve me")
    check_error = json.loads(run("check", status=1).stderr)["error"]
    assert check_error["code"] == "modified" and "mutation refused" not in check_error["message"], check_error
    assert f"missing or unmanaged active paths in {profile}/current/tree/bin/: unexpected entry user-data" in check_error["message"], check_error
    remove_error = json.loads(run("remove", "alpha", status=1).stderr)["error"]
    assert remove_error["code"] == "modified" and remove_error["message"].endswith("; mutation refused"), remove_error
    assert extra.read_bytes() == b"preserve me" and names() == {"alpha"}
    restore()
    stray = state / "profiles" / "bad name"
    stray.mkdir()
    list_error = json.loads(run("profile", "list", status=1).stderr)["error"]
    assert list_error["code"] == "modified" and "mutation refused" not in list_error["message"], list_error
    stray.rmdir()
    # Issue #177: a mismatch at the root of the active tree names the profile,
    # tree/ and the first unexpected or missing entry (never an empty path).
    stray = profile / "current/tree/stray"
    stray.write_bytes(b"x")
    error = json.loads(run("check", status=1).stderr)["error"]
    assert error["code"] == "modified", error
    assert f"missing or unmanaged active paths in {profile}/current/tree/: unexpected entry stray" in error["message"], error
    restore()
    shutil.rmtree(profile / "current/tree/bin")
    error = json.loads(run("check", status=1).stderr)["error"]
    assert error["code"] == "modified", error
    assert f"missing or unmanaged active paths in {profile}/current/tree/: missing entry bin" in error["message"], error
    restore()
    link = profile / "current/tree/bin/alpha"
    link.unlink(); link.symlink_to(scratch / "outside")
    damaged = json.loads(run("verify", "alpha", status=1).stderr)["error"]
    assert f"{profile}/current/tree/bin/alpha" in damaged["message"], damaged
    run("install", beta, "--key", key, status=1)
    assert os.readlink(link) == str(scratch / "outside")
    restore()
    with (state / ".lock").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        assert json.loads(run("list", status=1).stderr)["error"]["code"] == "busy"
    before = snapshot(state)
    bad = scratch / "tampered.slpkg"
    bad.write_bytes(alpha.read_bytes()[:-1] + bytes([alpha.read_bytes()[-1] ^ 1]))
    run("install", bad, "--key", key, status=1)
    assert snapshot(state) == before
    fifo = scratch / "fifo"
    os.mkfifo(fifo)
    run("install", fifo, "--key", key, status=1)
    run("install", alpha, "--key", fifo, status=1)
    assert snapshot(state) == before
    unsafe_parent = scratch / "unsafe-keys"
    unsafe_parent.mkdir(mode=0o777)
    unsafe_parent.chmod(0o777)
    swapped_key = unsafe_parent / "key.pub"
    swapped_key.write_bytes(key.read_bytes())
    swapped_key.chmod(0o600)
    run("install", beta, "--key", swapped_key, status=1)
    assert snapshot(state) == before
    public_link = scratch / "key-link"; public_link.symlink_to(key)
    run("install", beta, "--key", public_link, status=1)
    key.chmod(0o666)
    run("install", beta, "--key", key, status=1)
    key.chmod(0o600)
    corrupt = profile / "current/database.json"
    corrupt.write_bytes(b"{corrupt")
    run("list", status=1); run("install", beta, "--key", key, status=1)
    assert corrupt.read_bytes() == b"{corrupt"
    restore()
    # A user-created source or lock symlink must never redirect writes.
    outside = scratch / "outside"; outside.write_bytes(b"unchanged")
    (state / ".lock").unlink(); (state / ".lock").symlink_to(outside)
    run("install", beta, "--key", key, status=1)
    assert outside.read_bytes() == b"unchanged"
    restore()
    # Stage 8 #7: `list NAME` is valid (spec 5.2); two names remain a usage error.
    run("list", "extra", status=1)
    for args in [[], ["unknown"], ["install", alpha], ["remove"], ["list", "extra", "more"],
                 ["list", "--bogus"], ["list", "--key", key], ["list", "--dry-run"],
                 ["list", "--profile", "../other"], ["check", "--user", "--system"]]:
        result = run(*args, status=2)
        assert json.loads(result.stderr)["error"]["code"] == "usage"
    # Stage 8 #8 (D-093) changed two former usage errors deliberately: named
    # profiles exist now (a missing one is not-found), and --system as an
    # ordinary user is a permission refusal (exit 1), not a syntax error.
    assert json.loads(run("list", "--profile", "other", status=1).stderr)["error"]["code"] == "not-found"
    if os.geteuid() != 0:
        # Changes to the system scope need root; read-only queries do not (D-093
        # answer I), but a system state must belong to root.
        assert json.loads(run("mark-dependency", "alpha", "--system", status=1).stderr)["error"]["code"] == "permission"
        error = json.loads(run("check", "--system", status=1).stderr)["error"]
        assert error == {"code": "invalid", "message": "system state root must be owned by root with mode 0755"}, error
    invoke(["--help"], add_root=False)
    invoke(["--version"], add_root=False)
    run("files", "missing", status=1)
    run("owns", "missing", status=1)
    run("verify", "missing", status=1)

    # A real write syscall failure, not just a callback error, must not publish.
    def no_file_writes():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (0, 0))
    current_before = os.readlink(profile / "current")
    run("install", beta, "--key", key, status=1, setup=no_file_writes)
    assert os.readlink(profile / "current") == current_before and value("check")["ok"]
    install(beta)
    assert value("check")["ok"]
    restore()

    # Determine checkpoints from a successful test-binary run, then inject failure
    # AND SIGKILL at each one. Every surviving current points to one complete state.
    for label, args in [("install", ["install", beta, "--key", key]),
                        ("remove", ["remove", "alpha"]),
                        ("reason", ["mark-dependency", "alpha"])]:
        restore()
        calibration = run(*args, executable=fault)
        steps = [line for line in calibration.stderr.decode().splitlines() if line.startswith("fault-step:")]
        assert steps
        # Stage 8 #7 alias trees (D-090 amendment): one alias-tree-written per exact
        # alias of the new generation (before: install 15, remove 10, reason 10).
        trees = {"install": 2, "remove": 0, "reason": 1}[label]
        assert len(steps) == {"install": 17, "remove": 10, "reason": 11}[label], (label, steps)
        assert sum(line.endswith(" alias-tree-written") for line in steps) == trees, (label, steps)
        if label == "install":
            assert all(any(name in line for line in steps) for name in
                ["store-created", "store-extracted", "archive-written", "store-published", "aliases-written"])
        print(f"spam-core: testing {label}, {len(steps)} checkpoints", flush=True)
        for number in range(1, len(steps) + 1):
            for killed in [False, True]:
                restore()
                injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                run(*args, executable=fault, status=-9 if killed else 1, environment=injected)
                assert value("check")["ok"], (label, number, killed)
                current = names()
                allowed = [{"alpha"}, {"alpha", "beta"}] if label == "install" else ([{"alpha"}, set()] if label == "remove" else [{"alpha"}])
                assert current in allowed, (label, number, current)
                if "alpha" in current:
                    assert value("verify", "alpha")["ok"]
                # A normal retry must recover a stale pending pointer/object safely.
                if label == "install":
                    install(beta)
                    assert names() == {"alpha", "beta"}
                elif label == "remove":
                    if "alpha" in current:
                        value("remove", "alpha")
                    assert names() == set()
                else:
                    value("mark-dependency", "alpha")
                    assert value("info", "alpha")["reason"] == "dependency"
                assert value("check")["ok"]
        matrix.append(f"{label}: {len(steps)} checkpoints, error and SIGKILL at each")
    import runpy
    runpy.run_path(str(root / "scripts/tests/spam-resolver-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-versions-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-profiles-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-repo-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-publish-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-unpublish-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-doctor-test.py"))["test"](globals())
    alias_suite = runpy.run_path(str(root / "scripts/tests/spam-alias-test.py"))["test"]
    alias_suite(globals())
    alias_suite(globals(), "work")  # the same trees in a named profile (D-093)
    runpy.run_path(str(root / "scripts/tests/spam-history-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-meta-test.py"))["test"](globals())
    runpy.run_path(str(root / "scripts/tests/spam-completion-test.py"))["test"](globals())
    # No host suite may create or change the system scope's state.
    assert metadata(system_state) == system_before, "a host suite changed /var/lib/spam"
    note = f"; skipped as uid 0: {', '.join(skipped)}" if skipped else ""
    report.write_text(f"test: spam-core\nresult: PASS\nchecks: {checks}\n" + "\n".join(matrix) + "\n" + note + "\n")
    print(f"spam-core: PASS ({checks} commands; {'; '.join(matrix)}{note}); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-core\nresult: FAIL\nchecks: {checks}\nerror: {error}\n" + "\n".join(matrix) + "\n")
    raise
