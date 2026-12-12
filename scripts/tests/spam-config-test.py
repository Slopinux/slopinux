#!/usr/bin/env python3
"""Stage 8 #12 part 4 (D-132): SPAM's configuration files through the real
commands.

The real `spam` reads /etc/spam/config.toml, which a host test must never touch:
it runs here only with --root (where no configuration file is read). Every other
case uses the test-only spam-fault with SPAM_TEST_SYSTEM_CONFIG, which reads and
writes a file under this suite's scratch directory (owned by the caller) in place
of /etc/spam/config.toml, and HOME pointing into the scratch directory.

Covers: `spam config` (text and --json) with no file, one file, both files and
--system; `spam config set` creating directories and files with their modes, no
change, keeping comments, the system file, every usage refusal; files that
cannot be used (syntax, unknown key, type, range, symbolic link, link in the
path, hard link, FIFO, directory, modes, size, owner, unreadable) and the
commands they refuse; error and self-SIGKILL at every checkpoint of `config set`;
two `config set` at once. /etc/spam is compared before and after.
"""
import json
import os
import shutil
import stat
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
cli = build / "bin/spam"
fault = build / "bin/spam-fault"
scratch = build / "test/spam-config"
if scratch.exists():
    shutil.rmtree(scratch)
scratch.mkdir(parents=True, mode=0o700)
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
report = reports / f"spam-config-{stamp}.txt"
ROOT = os.geteuid() == 0
checks = 0
matrix = []

home = scratch / "home"
etc = scratch / "etc"
system = etc / "spam/config.toml"
user = home / ".config/spam/config.toml"
env = dict(os.environ, HOME=str(home), SPAM_TEST_SYSTEM_CONFIG=str(system))
for name in ["SPAM_TEST_HTTP_LIMITS", "SPAM_TEST_STEP", "SPAM_TEST_KILL", "SPAM_TEST_HOLD"]:
    env.pop(name, None)
KEYS = ["download.connect_timeout_ms", "download.idle_timeout_ms", "download.attempt_timeout_ms"]
DEFAULTS = [15000, 30000, 3600000]


def reset():
    for p in (home, etc):
        if p.exists():
            shutil.rmtree(p)
    home.mkdir(mode=0o700)
    etc.mkdir(mode=0o755)


def run(*args, status=0, executable=fault, scope="--user", environment=None, stdin=None):
    """One command. Every call names its scope (--user, --system or --root), so as
    uid 0 nothing ever selects /var/lib/spam; only spam-fault runs without --root."""
    global checks
    command = [str(executable), *map(str, args)] + ([scope] if scope else [])
    if executable == cli:
        assert "--root" in command, f"the real spam reads /etc/spam/config.toml: only with --root here: {command}"
    assert {"--root", "--user", "--system"} & set(command), command
    result = subprocess.run(command, cwd=scratch, env=environment or env, capture_output=True, timeout=60, stdin=stdin)
    checks += 1
    assert status is None or result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
    return result


def value(*args, **kw):
    return json.loads(run(*args, "--json", **kw).stdout)


def error(*args, status=1, **kw):
    result = run(*args, "--json", status=status, **kw)
    return json.loads(result.stderr.decode().strip().splitlines()[-1])["error"]


def write(path, text, mode=0o600):
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700 if path.is_relative_to(home) else 0o755)
    if path.exists() or path.is_symlink():
        path.unlink()
    path.write_bytes(text if isinstance(text, bytes) else text.encode())
    path.chmod(mode)


def mode(path):
    return stat.S_IMODE(path.lstat().st_mode)


def settings(shown):
    return [(r["key"], r["value"], r["source"]) for r in shown["settings"]]


def snapshot(path):
    if not path.exists():
        return None
    return sorted((str(p), p.lstat().st_mode, p.lstat().st_mtime_ns) for p in [path, *path.rglob("*")])


# ------------------------------------------------------------------ spam config
def show():
    reset()
    shown = value("config")
    assert shown["ok"] and shown["scope"] == "user", shown
    assert settings(shown) == [(k, d, "default") for k, d in zip(KEYS, DEFAULTS)], shown
    assert shown["files"] == [
        {"path": str(system), "source": "system", "status": "missing", "error": None},
        {"path": str(user), "source": "user", "status": "missing", "error": None},
    ], shown
    assert all(r["default"] == d for r, d in zip(shown["settings"], DEFAULTS)), shown
    text = run("config").stdout.decode()
    assert f"download.idle_timeout_ms = 30000 (default;" in text and f"user file {user}: missing" in text, text
    # Both files: the user file wins for a key both set; --system reads the system file only.
    write(system, "# machine\n[download]\nconnect_timeout_ms = 1000\nidle_timeout_ms = 2000\n", 0o644)
    write(user, "[download]\nidle_timeout_ms = 3000\n")
    shown = value("config")
    assert settings(shown) == [(KEYS[0], 1000, "system"), (KEYS[1], 3000, "user"), (KEYS[2], 3600000, "default")], shown
    assert [f["status"] for f in shown["files"]] == ["read", "read"], shown
    text = run("config").stdout.decode()
    assert f"download.idle_timeout_ms = 3000 (user file {user};" in text, text
    assert f"download.connect_timeout_ms = 1000 (system file {system};" in text, text
    shown = value("config", scope="--system")
    assert shown["scope"] == "system" and [f["source"] for f in shown["files"]] == ["system"], shown
    assert settings(shown) == [(KEYS[0], 1000, "system"), (KEYS[1], 2000, "system"), (KEYS[2], 3600000, "default")], shown
    # The real spam with --root: no file is read, also a broken one.
    write(user, "[download]\nidle_timeout_ms = 0\n")
    shown = json.loads(run("config", "--json", "--root", scratch / "state", executable=cli, scope=None).stdout)
    assert shown["ok"] and shown["files"] == [] and settings(shown) == [(k, d, "default") for k, d in zip(KEYS, DEFAULTS)], shown
    text = run("config", "--root", scratch / "state", executable=cli, scope=None).stdout.decode()
    assert "no configuration file is read" in text, text
    assert not (scratch / "state").exists(), "spam config created the state directory"
    # A HOME with a line break and control characters: every path is escaped, so
    # each line of human output stays one line (--json keeps the path exact).
    odd = scratch / "odd\nfake line\x1b[31m"
    odd.mkdir(mode=0o700)
    odd_env = dict(env, HOME=str(odd))
    for args in [("config", "set", "download.idle_timeout_ms", "5"), ("config",)]:
        text = run(*args, environment=odd_env).stdout.decode()
        assert not any(l.startswith("fake line") for l in text.splitlines()) and "\x1b" not in text, text
        assert "odd\\u{a}fake line\\u{1b}[31m/.config/spam/config.toml" in text, text
    write(odd / ".config/spam/config.toml", "[download]\nfoo = 1\n")
    text = run("config", environment=odd_env, status=1).stdout.decode()
    assert not any(l.startswith("fake line") for l in text.splitlines()) and "cannot be used" in text, text
    assert json.loads(run("config", "--json", environment=odd_env, status=1).stdout)["files"][1]["path"] == \
        str(odd / ".config/spam/config.toml")
    matrix.append("show: defaults, both files (user wins), --system, --root (no file read), a HOME with a line break")


def set_values():
    reset()
    done = value("config", "set", "download.idle_timeout_ms", "500")
    assert done == {"ok": True, "changed": True, "file": str(user), "key": KEYS[1], "value": 500, "previous": None,
                    "removed": [], "scope": "user"}, done
    assert mode(home / ".config") == 0o700 and mode(home / ".config/spam") == 0o700 and mode(user) == 0o600
    assert user.read_text() == "[download]\nidle_timeout_ms = 500\n", user.read_text()
    done = value("config", "set", "download.idle_timeout_ms", "500")
    assert not done["changed"] and done["previous"] == 500, done
    text = run("config", "set", "download.idle_timeout_ms", "600").stdout.decode()
    assert text.startswith(f"download.idle_timeout_ms = 600 in {user} (was 500)"), text
    # Comments, order and spacing stay; a 0644 file becomes 0600.
    write(user, "# mine\n[download]   # limits\nidle_timeout_ms = 1_000 # one second\n\n# end\n", 0o644)
    value("config", "set", "download.idle_timeout_ms", "2000")
    value("config", "set", "download.attempt_timeout_ms", "86400000")
    assert user.read_text() == ("# mine\n[download]   # limits\nattempt_timeout_ms = 86400000\n"
                                "idle_timeout_ms = 2000 # one second\n\n# end\n"), user.read_text()
    assert mode(user) == 0o600
    # A form set cannot rewrite faithfully, and an invalid file, are refused unchanged.
    for text, what in [("download = { idle_timeout_ms = 1 }\n", "edit the file by hand"),
                       ("[download]\nidle_timeout_ms = 1\nfoo = 2\n", f"{user}:3: unknown key download.foo")]:
        write(user, text)
        e = error("config", "set", "download.idle_timeout_ms", "5")
        assert e["code"] == "invalid" and what in e["message"], e
        assert user.read_text() == text
    # A change that would make the file larger than spam reads (64 KiB) is refused
    # unchanged; one that keeps it at 65,536 bytes is written.
    body = "[download]\nidle_timeout_ms = 1\n"
    full = "#" * (65536 - len(body) - 1) + "\n" + body
    write(user, full)
    e = error("config", "set", "download.idle_timeout_ms", "86400000")
    assert e["code"] == "invalid" and "larger than 65536 bytes" in e["message"] and "by hand" in e["message"], e
    assert user.read_text() == full
    assert value("config", "set", "download.idle_timeout_ms", "2")["changed"]
    assert user.stat().st_size == 65536 and settings(value("config"))[1] == (KEYS[1], 2, "user")
    # The system file: root only (the override path, owned by the caller).
    if ROOT:
        done = value("config", "set", "download.connect_timeout_ms", "700", scope="--system")
        assert done["file"] == str(system) and done["scope"] == "system", done
        assert mode(etc / "spam") == 0o755 and mode(system) == 0o644 and system.stat().st_uid == 0
        assert settings(value("config", scope="--system"))[0] == (KEYS[0], 700, "system")
    else:
        e = error("config", "set", "download.connect_timeout_ms", "700", scope="--system")
        assert e["code"] == "permission", e
        assert not (etc / "spam").exists()
    matrix.append("set: directories 0700, file 0600" + (", system file 0644 in 0755 (as root)" if ROOT else
                  ", --system refused for an ordinary user") + ", no change, comments kept, unfaithful and invalid files and results over 64 KiB refused")


def usage():
    reset()
    lines = [
        ["config", "set"], ["config", "set", "download.idle_timeout_ms"],
        ["config", "set", "download.idle_timeout_ms", "5", "6"], ["config", "set", "download.bogus", "5"],
        ["config", "set", "idle_timeout_ms", "5"], ["config", "get"], ["config", "unset", "download.idle_timeout_ms"],
        ["config", "extra"], ["config", "--profile", "work"], ["config", "--dry-run"],
        ["config", "set", "download.idle_timeout_ms", "5", "--dry-run"],
    ] + [["config", "set", "download.idle_timeout_ms", v] for v in ["0", "86400001", "-5", "+5", "05", "1_000", "5s", "1.5", "", "4294967296"]]
    for args in lines:
        e = error(*args, status=2)
        assert e["code"] == "usage", (args, e)
    e = error("config", "set", "download.idle_timeout_ms", "5", "--root", scratch / "state", scope=None, status=2)
    assert "--root" in e["message"], e
    e = error("config", "set", "download.idle_timeout_ms", "5", "--root", scratch / "state", executable=cli, scope=None, status=2)
    assert "--root" in e["message"], e
    assert not user.exists() and not (etc / "spam").exists()
    matrix.append(f"usage: {len(lines) + 2} refused command lines (exit 2), nothing written")


# ------------------------------------------------------------------ files that cannot be used
def broken():
    reset()
    cases = [
        ("[download\n", f"{user}:1:10: "),
        ("\n[download]\nfoo = 1\n", f"{user}:3: unknown key download.foo"),
        ("[download]\nidle_timeout_ms = \"5\"\n", f"{user}:2: download.idle_timeout_ms must be an integer"),
        ("[download]\nattempt_timeout_ms = 86400001\n", f"{user}:2: download.attempt_timeout_ms must be between 1 and 86400000"),
        ("colour = true\n", f"{user}:1: unknown key colour"),
    ]
    for text, expected in cases:
        write(user, text)
        result = run("config", "--json", status=1)
        shown = json.loads(result.stdout)
        e = json.loads(result.stderr)["error"]
        assert not shown["ok"] and shown["files"][1]["status"] == "invalid" and expected in shown["files"][1]["error"], shown
        assert e["code"] == "invalid" and expected in e["message"], e
        human = run("config", status=1)
        assert f"user file {user}: cannot be used: {expected}" in human.stdout.decode(), human.stdout
    # The checks before a file is trusted.
    def refused(prepare, expected, label, path=user):
        reset()
        prepare()
        result = run("config", "--json", status=1)
        shown = json.loads(result.stdout)
        entry = [f for f in shown["files"] if f["path"] == str(path)][0]
        assert entry["status"] == "invalid" and expected in entry["error"], (label, entry)
        return label
    labels = []
    def symlink_file():
        write(home / ".config/spam/real.toml", "")
        user.symlink_to("real.toml")
    labels.append(refused(symlink_file, "symbolic link", "a symbolic link"))
    def symlink_dir():
        write(scratch / "home-elsewhere/spam/config.toml", "")
        (home / ".config").symlink_to(scratch / "home-elsewhere")
    labels.append(refused(symlink_dir, "symbolic link", "a symbolic link in the path"))
    shutil.rmtree(scratch / "home-elsewhere")
    def hard_link():
        write(user, "")
        os.link(user, home / ".config/spam/copy.toml")
    labels.append(refused(hard_link, "more than one hard link", "a hard link"))
    def fifo():
        user.parent.mkdir(parents=True, mode=0o700)
        os.mkfifo(user, 0o600)
    labels.append(refused(fifo, "not a regular file", "a FIFO"))
    labels.append(refused(lambda: user.mkdir(parents=True, mode=0o700), "not a regular file", "a directory"))
    labels.append(refused(lambda: write(user, "", 0o620), "not writable by group or others", "a group-writable file"))
    labels.append(refused(lambda: write(user, "", 0o606), "not writable by group or others", "a world-writable file"))
    def open_dir():
        write(user, "")
        user.parent.chmod(0o770)
    labels.append(refused(open_dir, "writable by group or others", "a group-writable directory"))
    labels.append(refused(lambda: write(user, b"#" * 65536 + b"\n"), "larger than 65536 bytes", "65,537 bytes"))
    labels.append(refused(lambda: write(system, "", 0o664), "not writable by group or others", "a group-writable system file", system))
    if ROOT:
        def other_owner():
            write(user, "")
            os.chown(user, 1000, 1000)
        labels.append(refused(other_owner, "must be owned by root", "another owner"))
    else:
        reset()
        write(user, "", 0o000)
        if os.access(user, os.R_OK):
            # Some bind mounts (Docker on macOS) do not enforce file modes.
            labels.append("an unreadable file (skipped: this file system does not enforce modes)")
        else:
            labels.append(refused(lambda: write(user, "", 0o000), "permission denied", "an unreadable file"))
    reset()
    write(user, b"#" * 65535 + b"\n")
    assert value("config")["ok"], "the largest file (64 KiB) is read"
    matrix.append("files refused: " + ", ".join(labels) + "; syntax, unknown keys, type and range with FILE:LINE")


def refusing_commands():
    """A file that cannot be used refuses every command that may download, before
    anything else; other commands are not affected."""
    reset()
    write(user, "\n[download]\nidle_timeout_ms = 0\n")
    state = scratch / "state-cmd"
    for args in [["install", "hello"], ["install", "hello@1"], ["update"], ["repo", "update"],
                 ["repo", "add", "main", str(scratch / "no-such-repo"), "--root-sha256", "0" * 64]]:
        e = error(*args)
        assert e["code"] == "invalid" and f"{user}:3: download.idle_timeout_ms" in e["message"], (args, e)
        assert "refuses to run commands that download" in e["message"], e
    assert not (home / ".local").exists(), "a refused command created state"
    for args in [["list"], ["repo", "list"], ["search", "x"], ["profile", "list"]]:
        run(*args, "--json")
    # The real spam with --root reads no file: the broken one does not refuse.
    run("repo", "update", "--json", "--root", state, executable=cli, scope=None)
    matrix.append("a broken file refuses install NAME, update, repo update, repo add (not list, repo list, search, profile list, nor --root)")


# ------------------------------------------------------------------ interruption
def interrupted():
    original = "# keep\n[download]\nidle_timeout_ms = 1000 # one\n"
    changed = "# keep\n[download]\nidle_timeout_ms = 2000 # one\n"
    args = ["config", "set", "download.idle_timeout_ms", "2000"]
    reset()
    write(user, original)
    calibration = run(*args)
    steps = [l.split()[-1] for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert steps == ["locked", "config-written", "committed", "commit-synced"], steps
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            reset()
            write(user, original)
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            result = run(*args, "--json", environment=injected, status=-9 if killed else 1)
            if not killed:
                e = json.loads(result.stderr.decode().strip().splitlines()[-1])["error"]
                assert e["code"] == ("commit-uncertain" if number >= 3 else "invalid"), (number, e)
            assert user.read_text() == (original if number <= 2 else changed), (number, killed, user.read_text())
            assert mode(user) == 0o600 and value("config")["ok"]
            leftovers = sorted(p.name for p in user.parent.iterdir() if p.name.startswith(".tmp-"))
            assert len(leftovers) <= 1 and (number == 2 or not leftovers), (number, killed, leftovers)
            done = value(*args)
            assert done["removed"] == leftovers, (done, leftovers)
            assert user.read_text() == changed and sorted(p.name for p in user.parent.iterdir()) == ["config.toml"]
    matrix.append(f"config set: {len(steps)} checkpoints, error and SIGKILL at each; the file is old or new, a retry removes the leftover")


def concurrent():
    reset()
    write(user, "[download]\nidle_timeout_ms = 1\n")
    held = subprocess.Popen([str(fault), "config", "set", "download.idle_timeout_ms", "2", "--user", "--json"],
                            cwd=scratch, env=dict(env, SPAM_TEST_HOLD="locked"), stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        line = b""
        deadline = time.monotonic() + 30
        while b"fault-hold: locked" not in line and time.monotonic() < deadline:
            line += held.stderr.readline()
        assert b"fault-hold: locked" in line, line
        e = error("config", "set", "download.idle_timeout_ms", "3")
        assert e["code"] == "busy" and str(user) in e["message"], e
        held.stdin.write(b"x")
        held.stdin.close()
        assert held.wait(timeout=30) == 0
    finally:
        if held.poll() is None:
            held.kill()
    global checks
    checks += 1
    assert user.read_text() == "[download]\nidle_timeout_ms = 2\n"
    value("config", "set", "download.idle_timeout_ms", "3")
    matrix.append("two config set at once: the second is busy, the first completes")


try:
    outside = Path("/etc/spam")
    before = snapshot(outside)
    show()
    set_values()
    usage()
    broken()
    refusing_commands()
    interrupted()
    concurrent()
    assert snapshot(outside) == before, "the suite changed /etc/spam"
    report.write_text(f"test: spam-config\nresult: PASS\nchecks: {checks}\n" + "\n".join(matrix) + "\n")
    print(f"spam-config: PASS ({checks} commands; {'; '.join(matrix)}); report: {report}")
except Exception as e:  # noqa: BLE001
    report.write_text(f"test: spam-config\nresult: FAIL\nchecks: {checks}\nerror: {e!r}\n")
    print(f"spam-config: FAIL: {e!r}; report: {report}", file=sys.stderr)
    raise
