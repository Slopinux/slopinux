#!/usr/bin/env python3
"""Stage 8 #10 part 2 (D-118): HTTP repositories through the real `spam`.

Repositories written by the test-only spam-repo-fixture are served by the fixture
server of tests/spam/httpfixture.py (`RepoServer`) on 127.0.0.1, on free ports, for
the duration of this run; nothing else is contacted. Covers: repo add by http://
URL and fingerprint, list, search, info, install with a dependency, two versions,
use, remove; mirrors (order, a stale mirror first and second, a wrong file on one
mirror, resume across mirrors); acceptance criterion 9 and the selection rules over
HTTP (Stage 8 #9's own cases, with every repository directory replaced by its URL),
and across an HTTP and a local repository in both orders; every defined result of
a misbehaving server (status, redirects, loops, https://, truncation, wrong lengths,
resets, Range answered with 200 or the wrong range, a content coding, a slow drip,
a silent server, an endless body); parallel downloads (at most 5, more than 1, one
failure fails all); no network for repo list, search, info, check and a cached
install (no request reaches the server, then the server is stopped); progress on a
pseudo-terminal and none otherwise; error and SIGKILL at every checkpoint of an
install over HTTP. Slow-server cases use the test-only spam-fault with short time
limits (SPAM_TEST_HTTP_LIMITS); spam itself uses its defaults unless the
configuration files set them (D-132, `configured_limits` in spam-http-repo-servers.py).

Every write is under BUILD/test/spam-http-repo; HOME points there. As uid 0 every
command names its own --root or uses --user, never /var/lib/spam.
"""
import fcntl
import hashlib
import json
import os
import pty
import re
import runpy
import shutil
import stat
import struct
import subprocess
import sys
import termios
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "spam"))
import httpfixture  # noqa: E402

build = Path(os.environ.get("BUILD", root / "build")).resolve()
cli = build / "bin/spam"
fault = build / "bin/spam-fault"
fixture = build / "bin/spam-core-fixture"
scratch = build / "test/spam-http-repo"
if scratch.exists():
    shutil.rmtree(scratch)
scratch.mkdir(parents=True, mode=0o700)
home = scratch / "home"
home.mkdir(mode=0o700)
env = dict(os.environ, HOME=str(home))
for name in ["http_proxy", "HTTP_PROXY", "all_proxy", "ALL_PROXY", "no_proxy"]:
    env.pop(name, None)
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
report = reports / f"spam-http-repo-{stamp}.txt"
ROOT = os.geteuid() == 0
checks = 0
matrix = []
LIMITS = "2000,1500,4000"  # connect, idle, total (ms) for slow-server cases


def invoke(args, *, executable=cli, status=0, environment=env, add_root=True, setup=None, stderr=None):
    global checks
    command = [str(executable), *map(str, args)]
    assert not add_root, "this suite always passes its own --root"
    if ROOT and not {"--root", "--user", "--help", "--version"} & set(command[1:]):
        raise AssertionError(f"as uid 0 a host test must pass --root or --user: {command}")
    result = subprocess.run(command, cwd=scratch, env=environment, capture_output=stderr is None,
                            stdout=subprocess.PIPE if stderr is not None else None, stderr=stderr,
                            timeout=120, preexec_fn=setup)
    checks += 1
    assert status is None or result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
    return result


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


payload = (build / "bin/slophello").read_bytes()
made = subprocess.run([fixture, "key"], capture_output=True, timeout=10, check=True)
key = scratch / "key.pub"
key.write_bytes(made.stdout)
c = {"scratch": scratch, "build": build, "key": key, "fixture": fixture, "invoke": invoke, "cli": cli,
     "fault": fault, "env": env, "snapshot": snapshot, "ROOT": ROOT, "matrix": matrix, "root": root}
R = runpy.run_path(str(root / "scripts/tests/spam-repo-test.py"))
DAY = R["DAY"]


class Suite(R["Suite"]):
    """Stage 8 #9's test suite with every repository directory below the test base
    given to spam as its URL on `server` (which serves the whole base)."""

    server = None

    def url(self, a):
        if self.server is not None and isinstance(a, Path) and a.is_dir() and self.base in a.parents:
            return f"{self.server.url}/{a.relative_to(self.base)}"
        return a

    def spam(self, state, *args, **kwargs):
        return super().spam(state, *map(self.url, args), **kwargs)


s = Suite(c)
server = httpfixture.RepoServer(s.base)
s.server = server
standard, add = R["standard"], R["add"]


def fault_error(result):
    """The JSON error of a spam-fault run (its stderr also has fault-step lines)."""
    return json.loads(result.stderr.decode().strip().splitlines()[-1])["error"]


def tmp_leftovers(path):
    return [p for p in path.rglob(".tmp-*")] if path.exists() else []


# ------------------------------------------------------------------ basics
def basics():
    """An HTTP repository through every consumer command."""
    directory, digest, packages = standard(s, "web")
    state = s.state("http-basic")
    url = f"{server.url}/repo-web"
    # https:// without --ca is refused (D-120: no default CA); userinfo and queries too.
    for bad, text in [("https://127.0.0.1/r", "needs --ca FILE"), (f"http://user@127.0.0.1:{server.port}/r", "user information"),
                      (f"{url}?x=1", "query"), (f"{url}/../x", ". or .. segments")]:
        error = s.error(state, "repo", "add", "web", bad, "--root-sha256", digest, status=2)
        assert error["code"] == "usage" and text in error["message"], (bad, error)
    for bad, text in [("https://127.0.0.1/m", "may not mix http:// and https://"), ("/srv/mirror", "must be an http:// URL"),
                      (url, "equals the repository URL")]:
        error = s.error(state, "repo", "add", "web", url, "--root-sha256", digest, "--mirror", bad, status=2)
        assert error["code"] == "usage" and text in error["message"], (bad, error)
    # (A directory given as text stays a path: the suite turns Path objects into URLs.)
    error = s.error(state, "repo", "add", "web", str(directory), "--root-sha256", digest, "--mirror", url, status=2)
    assert "mirrors need an http:// or https:// repository URL" in error["message"], error
    error = s.error(state, "repo", "list", "--mirror", url, status=2)
    assert "--mirror is only valid for repo add and repo set-mirrors" in error["message"], error
    assert not state.exists()
    # A missing repository at the URL: a defined error naming the server; nothing added.
    error = s.error(state, "repo", "add", "web", f"{server.url}/missing", "--root-sha256", digest)
    assert error["code"] == "repository" and "no root metadata file has the given SHA-256" in error["message"], error
    assert not state.exists()
    server.clear()
    added = s.value(state, "repo", "add", "web", url + "/", "--root-sha256", digest)
    row = added["repository"]
    assert row["url"] == url and row["mirrors"] == [] and row["status"] == "ok" and row["packages"] == 3, row
    # The TUF order: root 1 (anchor), root 2 (absent), timestamp, snapshot, targets.
    assert server.paths() == ["/repo-web/metadata/root/1.json", "/repo-web/metadata/root/2.json",
                              "/repo-web/repository.json", "/repo-web/metadata/snapshot/1.json",
                              "/repo-web/metadata/targets/1.json"], server.paths()
    headers = server.requests()[0][1]
    assert headers.get("user-agent") == "spam" and "range" not in headers, headers
    listed = json.loads((state / "repositories/list.json").read_text())
    assert listed["format"] == 2 and listed["repositories"][0]["ca"] is None, listed
    # Read-only commands use no network: nothing reaches the server.
    server.clear()
    assert [r["name"] for r in s.value(state, "repo", "list")] == ["web"]
    assert [r["name"] for r in s.value(state, "search", "hello")["results"]] == ["hello"]
    assert s.value(state, "info", "hello")["version"] == "2.0.0"
    assert s.value(state, "check")["ok"]
    assert server.paths() == [], server.paths()
    human = invoke(["repo", "list", "--root", state], add_root=False).stdout.decode()
    assert human.startswith(f"web {url} ok"), human
    # Install a program and its dependency; run it.
    server.clear()
    dry = s.value(state, "install", "hello@1", "--dry-run")
    assert dry["dry_run"] and not (state / "cache").exists(), dry
    s.value(state, "install", "hello@1")
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    fetched = [p for p in server.paths() if p.endswith(".slpkg")]
    assert sorted(fetched) == sorted(["/repo-web/packages/hello-1.0.0.slpkg", "/repo-web/packages/libgreet-1.0.0.slpkg"] * 2), fetched
    tree = state / "profiles/default/current/tree"
    ran = subprocess.run([tree / "bin/hello"], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    # A second version side by side; switch; remove.
    s.value(state, "install", "hello")
    assert s.value(state, "current", "hello")["version"] == "2.0.0"
    s.value(state, "use", "hello@1.0.0")
    assert s.value(state, "current", "hello")["version"] == "1.0.0"
    s.value(state, "remove", "hello@2.0.0")
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    cache = sorted(p.name for p in (state / "cache").iterdir())
    assert len(cache) == 3 and not tmp_leftovers(state), cache
    # A cached install needs no network: no request, then with the server stopped.
    server.clear()
    s.value(state, "install", "hello@2")
    assert server.paths() == [], server.paths()
    s.value(state, "remove", "hello@2.0.0")
    # update over HTTP: no change keeps the state.
    files = sorted(p.name for p in (state / "repositories").iterdir())
    assert [r["last_update"] for r in s.value(state, "update")] == ["ok"]
    assert sorted(p.name for p in (state / "repositories").iterdir()) == files
    return directory, digest, state, url


def offline(state, url, directory, digest):
    """The server is stopped: local commands still work; a download names the
    server and the reason; update records the failure and makes it unavailable."""
    other = httpfixture.RepoServer(s.base)
    port = other.port
    st = s.state("http-offline")
    s.value(st, "repo", "add", "web", f"{other.url}/repo-web", "--root-sha256", digest)
    s.value(st, "install", "hello@1")
    other.stop()
    assert [r["status"] for r in s.value(st, "repo", "list")] == ["ok"]
    assert s.value(st, "search", "hello")["results"]
    assert s.value(st, "info", "hello@2")["version"] == "2.0.0"
    assert s.value(st, "check")["ok"]
    s.value(st, "remove", "hello@1.0.0")
    s.value(st, "install", "hello@1")  # from the cache
    before = snapshot(st)
    error = s.error(st, "install", "hello@2")
    assert error["code"] == "fetch" and f"127.0.0.1:{port}:" in error["message"] \
        and "connection failed" in error["message"] and "nothing was installed" in error["message"], error
    assert snapshot(st) == before
    error = s.error(st, "update")
    assert error["code"] == "repository" and f"127.0.0.1:{port}:" in error["message"], error
    row = s.value(st, "repo", "list")[0]
    assert row["last_update"] == "transport:root:net-connect" and row["status"] == "unavailable", row
    assert s.error(st, "install", "hello@2")["code"] == "unavailable"
    human = invoke(["update", "--root", st], add_root=False, status=1).stderr.decode()
    assert f"127.0.0.1:{port}: connection failed" in human and "\x1b" not in human, human


# ------------------------------------------------------------------ mirrors
def mirrors(digest):
    """Mirrors: order, a dead primary (archives), a wrong file on one mirror,
    resume across mirrors, stale mirrors before and after a fresh one, and an
    update with the primary down (owners' answer 170.b: it fails)."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    pk = [(lib, "packages/libgreet.slpkg"), (hello, "packages/hello.slpkg")]
    fresh_dir = s.base / "mir-fresh"
    for d in [fresh_dir]:
        if d.exists():
            shutil.rmtree(d)
    roots = s.publish(fresh_dir, "mir", roots=[s.root()], packages=pk)
    anchor = roots["1"]
    stale_dir = s.base / "mir-stale"
    if stale_dir.exists():
        shutil.rmtree(stale_dir)
    shutil.copytree(fresh_dir, stale_dir)  # release 1
    s.publish(fresh_dir, "mir", packages=pk, version=2)
    primary = httpfixture.RepoServer(fresh_dir)
    mirror1 = httpfixture.RepoServer(fresh_dir)
    mirror2 = httpfixture.RepoServer(fresh_dir)
    stale = httpfixture.RepoServer(stale_dir)
    servers = [primary, mirror1, mirror2, stale]
    try:
        st = s.state("mirrors")
        added = s.value(st, "repo", "add", "mir", primary.url, "--root-sha256", anchor,
                        "--mirror", mirror1.url + "/", "--mirror", mirror2.url)
        # A URL without a path is stored with the root path "/".
        assert added["repository"]["url"] == primary.url + "/", added
        assert added["repository"]["mirrors"] == [mirror1.url + "/", mirror2.url + "/"], added
        assert added["repository"]["versions"]["targets"] == 2
        # The primary answered every file, the probe for a next root version too:
        # its 404 is final, the mirrors are not asked (owners' answer, 2026-12-07).
        assert mirror1.paths() == [] and mirror2.paths() == [], (mirror1.paths(), mirror2.paths())
        # A redirect may use a configured mirror, even on a single-server
        # root probe. A second hop outside that set fails before any request.
        primary.rule("/metadata/root/2.json", "redirect", mirror2.url + "/probe", times=1)
        mirror2.rule("/probe", "status", 404, times=1)
        primary.rule("/repository.json", "redirect", mirror2.url + "/hop", times=1)
        mirror2.rule("/hop", "redirect", stale.url + "/outside", times=1)
        s.value(st, "update")
        assert "/probe" in mirror2.paths() and "/hop" in mirror2.paths(), mirror2.paths()
        assert "/repository.json" in mirror1.paths() and stale.paths() == [], (mirror1.paths(), stale.paths())
        mirror1.clear()
        mirror2.clear()
        human = invoke(["repo", "list", "--root", st], add_root=False).stdout.decode()
        assert f"(mirrors: {mirror1.url}/, {mirror2.url}/)" in human, human
        # A dead primary: every file from the first mirror.
        primary.stop()
        s.value(st, "install", "hello")
        assert sorted(mirror1.paths()) == ["/packages/hello.slpkg", "/packages/libgreet.slpkg"], mirror1.paths()
        assert mirror2.paths() == []
        s.value(st, "remove", "hello@1.0.0")
        s.value(st, "autoremove")
        shutil.rmtree(st / "cache")
        # A wrong archive on mirror 1: mirror 2 serves it, from zero.
        mirror1.clear()
        mirror1.rule("/packages/hello", "tamper")
        s.value(st, "install", "hello")
        assert "/packages/hello.slpkg" in mirror2.paths() and not [r for r in mirror2.requests() if "range" in r[1]], mirror2.requests()
        s.value(st, "remove", "hello@1.0.0")
        s.value(st, "autoremove")
        shutil.rmtree(st / "cache")
        # A cut on mirror 1: mirror 2 continues with Range from the bytes received
        # (an archive has a signed SHA-256, so a splice cannot pass unnoticed).
        mirror1.clear()
        mirror2.clear()
        mirror1.rule("/packages/hello", "truncate", 700)
        s.value(st, "install", "hello")
        ranged = [r[1].get("range") for r in mirror2.requests() if r[0] == "/packages/hello.slpkg"]
        assert ranged == ["bytes=700-"], mirror2.requests()
        s.value(st, "remove", "hello@1.0.0")
        s.value(st, "autoremove")
        shutil.rmtree(st / "cache")
        # Mirror 2 answers the range with the wrong start: that attempt fails and,
        # with no mirror left, nothing is installed and nothing is cached.
        mirror1.clear()
        mirror2.clear()
        mirror1.rule("/packages/hello", "truncate", 700)
        mirror2.rule("/packages/hello", "bad-range")
        error = s.error(st, "install", "hello")
        assert error["code"] == "fetch" and "invalid Content-Range" in error["message"], error
        assert s.names(st) == set() and not any((st / "cache").iterdir() if (st / "cache").exists() else [])
        # Mirror 2 ignores Range (200): the file restarts from zero and verifies.
        mirror1.clear()
        mirror2.clear()
        mirror1.rule("/packages/hello", "truncate", 700)
        mirror2.rule("/packages/hello", "ignore-range")
        s.value(st, "install", "hello")
        assert s.names(st) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
        # A wrong file on every server: untrusted, nothing installed.
        s.value(st, "remove", "hello@1.0.0")
        s.value(st, "autoremove")
        shutil.rmtree(st / "cache")
        mirror1.clear()
        mirror2.clear()
        mirror1.rule("/packages/hello", "tamper")
        mirror2.rule("/packages/hello", "tamper")
        error = s.error(st, "install", "hello")
        assert error["code"] == "untrusted" and "SHA-256 differs" in error["message"] \
            and f"127.0.0.1:{mirror1.port}" in error["message"], error
        assert s.names(st) == set()
        # A wrong targets file on the primary and on mirror 1 (a wrong copy is an
        # answer, so the primary is not down: owners' answer 170.b): mirror 2's is
        # used, since snapshot and targets files are fetched with their signed
        # length and SHA-256.
        primary_t = httpfixture.RepoServer(fresh_dir)
        servers.append(primary_t)
        st_t = s.state("mirrors-targets")
        s.value(st_t, "repo", "add", "mir", primary_t.url, "--root-sha256", anchor,
                "--mirror", mirror1.url, "--mirror", mirror2.url)
        s.publish(fresh_dir, "mir", packages=pk, version=3)
        mirror1.clear()
        mirror2.clear()
        primary_t.rule("/metadata/targets/", "tamper")
        mirror1.rule("/metadata/targets/", "tamper")
        rows = s.value(st_t, "update")
        assert rows[0]["last_update"] == "ok" and rows[0]["versions"]["targets"] == 3, rows
        assert "/metadata/targets/3.json" in mirror2.paths(), mirror2.paths()
        matrix.append("mirrors: dead primary (archives), wrong archive, wrong targets file, resume with Range, wrong range, "
                      "ignored range")
        # Stale but validly signed metadata (D-118). The client trusts release 3.
        # A stale mirror after a fresh one is never used for a file the fresh one has.
        mirror1.clear()
        s2 = s.state("stale-second")
        primary2 = httpfixture.RepoServer(fresh_dir)
        servers.append(primary2)
        s.value(s2, "repo", "add", "mir", primary2.url, "--root-sha256", anchor, "--mirror", stale.url)
        stale.clear()
        assert [r["last_update"] for r in s.value(s2, "update")] == ["ok"]
        assert stale.paths() == [], stale.paths()  # the fresh server's 404 for root 2 is final
        # Fresh server down (owners' answer 170.b): the update fails, the stale
        # mirror is not asked; the trusted state stays at 3.
        primary2.stop()
        stale.clear()
        error = s.error(s2, "update")
        row = s.value(s2, "repo", "list")[0]
        assert row["last_update"] == "transport:root:net-connect" and row["versions"]["targets"] == 3, (error, row)
        assert stale.paths() == [], stale.paths()
        # A stale mirror first in the list, before a fresh one, and a primary that
        # answers 404 for repository.json (an answer, so not down: 170.b): the
        # stale timestamp is refused as a rollback and the next server is asked
        # (owners' answer, 2026-12-07); its release 3 is no change.
        s3 = s.state("stale-first")
        primary3 = httpfixture.RepoServer(fresh_dir)
        servers.append(primary3)
        s.value(s3, "repo", "add", "mir", primary3.url, "--root-sha256", anchor, "--mirror", stale.url,
                "--mirror", mirror2.url)
        primary3.rule("/repository.json", "status", 404)
        mirror2.clear()
        rows = s.value(s3, "update")
        row = s.value(s3, "repo", "list")[0]
        assert rows[0]["last_update"] == "ok" and row["versions"]["targets"] == 3, (rows, row)
        assert "/repository.json" in mirror2.paths(), mirror2.paths()
        # Freeze: a client that trusts release 1 sees the stale (equal) release as
        # no change; only expiry ends that (TUF's freeze bound, D-091 decision 6).
        s4 = s.state("stale-freeze")
        s.value(s4, "repo", "add", "mir", stale.url, "--root-sha256", anchor)
        assert s.value(s4, "repo", "list")[0]["versions"]["targets"] == 1
        assert [r["last_update"] for r in s.value(s4, "update")] == ["ok"]
        matrix.append("stale mirrors: second never used, primary down fails the update, first refused as rollback "
                      "then the next server, freeze until expiry")
    finally:
        for srv in servers:
            srv.stop()


# ------------------------------------------------------------------ misbehaviour
def misbehaviour(url, directory, digest):
    """Each misbehaving answer to an update or a download has its defined result."""
    st = s.state("http-misbehave")
    s.value(st, "repo", "add", "web", url, "--root-sha256", digest)
    s.publish(directory, "web", packages=[(s.archive("hello", "3.0.0", description="Says Hello"),
                                           "packages/hello-3.0.0.slpkg")], version=2)
    ts = "/repo-web/repository.json"
    trusted = s.value(st, "repo", "list")[0]["versions"]
    outside = httpfixture.RepoServer(s.base)
    try:
        server.rule(ts, "redirect", outside.url + ts, times=1)
        error = s.error(st, "update")
        assert "unconfigured origin" in error["message"] and not outside.paths(), (error, outside.paths())
        assert s.value(st, "repo", "list")[0]["last_update"] == "transport:timestamp:net-redirect-origin"
    finally:
        outside.stop()
    cases = [
        ("status", 500, "transport:timestamp:net-status-500", "server answered 500"),
        ("status", 404, "missing:timestamp", "missing"),
        ("status", 403, "transport:timestamp:net-status-403", "server answered 403"),
        ("loop", None, "transport:timestamp:net-redirect", "redirect loop"),
        ("https", None, "transport:timestamp:net-https", "https:// needs trusted CA certificates"),
        ("truncate", 10, "transport:timestamp:net-protocol", "invalid response"),
        ("reset", 10, ("transport:timestamp:net-connection", "transport:timestamp:net-protocol"), ""),
        ("long-length", 5, "transport:timestamp:net-protocol", "invalid response"),
        ("gzip", None, "transport:timestamp:net-protocol", "Content-Encoding"),
        ("endless", None, "malformed:timestamp", "file larger than allowed"),
    ]
    for kind, arg, code, text in cases:
        server.clear()
        server.rule(ts, kind, arg)
        started = time.monotonic()
        error = s.error(st, "update")
        # An endless body is cut at the file's bound at once (the server would send
        # for 30 s): the bound, not the time limit, ends it.
        assert kind != "endless" or time.monotonic() - started < 15, (kind, time.monotonic() - started)
        row = s.value(st, "repo", "list")[0]
        assert row["last_update"] in (code if isinstance(code, tuple) else (code,)) and row["status"] == "unavailable", (kind, row, error)
        # The trusted state is the one before the failed update (review item 6).
        assert row["versions"] == trusted, (kind, row["versions"], trusted)
        if kind != "status" or arg != 404:
            assert text in error["message"] and f"127.0.0.1:{server.port}" in error["message"], (kind, error)
        assert "{" not in error["message"].replace("{}", ""), error
        assert s.error(st, "install", "hello@3")["code"] == "unavailable"
    # Redirects: up to 5 are followed (relative, absolute, another server), the
    # 6th fails; a close-delimited or chunked body is accepted.
    server.clear()
    for i in range(5):
        server.rule(ts if i == 0 else f"/hop{i}", "redirect", f"/hop{i + 1}", times=1)
    server.rule("/hop5", "serve", "repo-web/repository.json", times=1)
    assert [r["last_update"] for r in s.value(st, "update")] == ["ok"], server.paths()
    s.publish(directory, "web", packages=[(s.archive("hello", "3.0.0", description="Says Hello"),
                                           "packages/hello-3.0.0.slpkg")], version=3)
    server.clear()
    for i in range(6):
        server.rule(ts if i == 0 else f"/hop{i}", "redirect", f"{server.url}/hop{i + 1}", times=1)
    server.rule("/hop6", "serve", "repo-web/repository.json", times=1)
    error = s.error(st, "update")
    assert s.value(st, "repo", "list")[0]["last_update"] == "transport:timestamp:net-redirect", error
    version = [3]

    def bump():
        version[0] += 1
        s.publish(directory, "web", packages=[(s.archive("hello", "3.0.0", description="Says Hello"),
                                               "packages/hello-3.0.0.slpkg")], version=version[0])
    for kind in ["close", "chunked", "short-length"]:
        bump()
        server.clear()
        server.rule("/repo-web/metadata/snapshot/", kind)
        got = s.spam(st, "update", status=None)
        last = s.value(st, "repo", "list")[0]["last_update"]
        if kind == "short-length":
            assert got.returncode == 1 and last == "binding:snapshot", (kind, last)
        else:
            assert got.returncode == 0 and last == "ok", (kind, last, got.stderr)
    # Slow servers with short per-attempt limits (spam-fault only).
    limited = dict(env, SPAM_TEST_HTTP_LIMITS=LIMITS)
    bump()
    # With one server the drip is cut by the attempt's total limit, not by an
    # overall limit over servers (issue #182); silence is cut by the idle limit.
    for kind, arg in [("drip", 0.5), ("silent", 30)]:
        server.clear()
        server.rule(ts, kind, arg)
        started = time.monotonic()
        error = fault_error(s.spam(st, "update", executable=fault, environment=limited, status=1))
        took = time.monotonic() - started
        assert s.value(st, "repo", "list")[0]["last_update"] == "transport:timestamp:net-timeout", (kind, error)
        assert took < 30, (kind, took)
        expected = "download took too long" if kind == "drip" else "no data received in time"
        assert expected in error["message"] and "overall limit" not in error["message"], (kind, error)
    server.clear()
    assert [r["last_update"] for r in s.value(st, "update")] == ["ok"]
    # Archives: truncated, reset, longer than signed, endless, ignored range, wrong
    # file; each fails the install with nothing installed and nothing cached.
    arch = "/repo-web/packages/hello-3.0.0.slpkg"
    outside = httpfixture.RepoServer(s.base)
    try:
        server.clear()
        server.rule(arch, "redirect", outside.url + arch)
        before = snapshot(scratch)
        error = s.error(st, "install", "hello@3")
        assert "unconfigured origin" in error["message"] and not outside.paths(), (error, outside.paths())
        assert snapshot(scratch) == before
    finally:
        outside.stop()
    for kind, arg, code, text in [
        ("truncate", 100, "fetch", "invalid response"),
        ("reset", 100, "fetch", ""),
        ("long-length", 1, "untrusted", "length differs"),
        ("endless", None, "untrusted", "length differs"),
        ("tamper", None, "untrusted", "SHA-256 differs"),
        ("status", 503, "fetch", "server answered 503"),
        ("https", None, "fetch", "https:// needs trusted CA certificates"),
    ]:
        server.clear()
        server.rule(arch, kind, arg)
        # The whole test directory (the state, every repository, HOME and the
        # working directory of spam): a failed download leaves no file anywhere.
        before = snapshot(scratch)
        started = time.monotonic()
        error = s.error(st, "install", "hello@3")
        assert error["code"] == code and text in error["message"] and "nothing was installed" in error["message"], (kind, error)
        assert snapshot(scratch) == before, kind
        assert kind != "endless" or time.monotonic() - started < 15, (kind, time.monotonic() - started)
    # An archive with the signed length and SHA-256 but signed by a publisher key
    # the metadata does not name: refused, and it never enters the cache (which
    # exists here), so the cache holds only fully verified archives.
    d = s.base / "unnamed-key"
    if d.exists():
        shutil.rmtree(d)
    good = s.archive("good", "1.0.0", description="Good")
    bad = s.archive("bad", "1.0.0", description="Bad")
    roots = s.publish(d, "keys", roots=[s.root()], packages=[(good, "p/good.slpkg"), (bad, "p/bad.slpkg", [s.seeds[9]])])
    ks = s.state("unnamed-key")
    s.value(ks, "repo", "add", "keys", d, "--root-sha256", roots["1"])
    s.value(ks, "install", "good")
    before = snapshot(scratch)
    error = s.error(ks, "install", "bad")
    assert error["code"] == "untrusted" and "publisher key" in error["message"], error
    assert snapshot(scratch) == before and len(list((ks / "cache").iterdir())) == 1
    # A drip under the short limits: a timeout, then the normal download works.
    server.clear()
    server.rule(arch, "drip", 0.05)
    error = fault_error(s.spam(st, "install", "hello@3", executable=fault, environment=limited, status=1))
    assert error["code"] == "fetch" and "download took too long" in error["message"], error
    server.clear()
    s.value(st, "install", "hello@3")
    assert ("hello", "3.0.0") in s.names(st) and s.value(st, "check")["ok"]
    matrix.append(f"misbehaving server: {len(cases)} timestamp answers, 5/6 redirects, 3 framings, "
                  "drip and silent under short limits, 7 archive answers")


# ------------------------------------------------------------------ criterion 9 and selection
def criterion9_over_http():
    """Stage 8 #9's acceptance criterion 9 cases and selection cases, every
    repository given as its http:// URL."""
    R["criterion9"](s)
    R["selection"](s)
    # PR #109's architecture rule: only the x86_64 variants are fetched (the
    # others' files are removed from the server's directory).
    runpy.run_path(str(root / "scripts/tests/spam-repo-rules-test.py"))["arch_variants"](s)
    matrix.append("criterion 9, selection and architecture variants (Stage 8 #9's cases) over HTTP")


def mixed_order():
    """The first repository that has a name wins, an HTTP one or a local one."""
    def repo(label, version):
        d = s.base / f"mix-{label}"
        if d.exists():
            shutil.rmtree(d)
        roots = s.publish(d, label, roots=[s.root()], packages=[
            (s.archive("tool", version, description=f"Tool {label}"), "p/tool.slpkg")])
        return d, roots["1"]
    a, da = repo("web", "1.0.0")
    b, db = repo("disk", "2.0.0")
    for order in [("web", "disk"), ("disk", "web")]:
        st = s.state(f"mix-{order[0]}")
        for name in order:
            d, digest = (a, da) if name == "web" else (b, db)
            # The suite gives directories as URLs; give the local one as text.
            location = s.url(d) if name == "web" else str(d)
            s.value(st, "repo", "add", name, location, "--root-sha256", digest)
        info = s.value(st, "info", "tool")
        assert info["repository"] == order[0] and info["version"] == ("1.0.0" if order[0] == "web" else "2.0.0"), info
        s.value(st, "install", "tool")
        assert s.names(st) == {("tool", info["version"])}
        assert s.error(st, "install", "tool@" + ("2" if order[0] == "web" else "1"))["code"] == "not-found"
    matrix.append("selection across an HTTP and a local repository in both orders")


# ------------------------------------------------------------------ parallel downloads
def parallel():
    """An install of 10 archives: at most 5 transfers at once and more than 1;
    one failing archive fails the transaction and installs nothing; after it no
    further download starts (counted exactly in spam-http-repo-servers.py)."""
    d = s.base / "wide"
    if d.exists():
        shutil.rmtree(d)
    libs = [(s.archive(f"lib{i}", "1.0.0", path=f"lib/l{i}", description=f"Library {i}"), f"p/lib{i}.slpkg")
            for i in range(9)]
    meta = s.archive("meta", "1.0.0", dependency=";".join(f"lib{i}" for i in range(9)), description="All")
    roots = s.publish(d, "wide", roots=[s.root()], packages=[*libs, (meta, "p/meta.slpkg")])
    st = s.state("parallel")
    s.value(st, "repo", "add", "wide", d, "--root-sha256", roots["1"])
    server.clear()
    server.rule("/wide/p/", "delay", 0.6)
    s.value(st, "install", "meta", "--dry-run")
    assert 1 < server.peak <= 5, server.peak
    server.clear()
    server.rule("/wide/p/lib7", "status", 500)
    server.rule("/wide/p/", "delay", 0.3)
    before = snapshot(st)
    error = s.error(st, "install", "meta")
    assert error["code"] == "fetch" and "lib7" in error["message"], error
    assert snapshot(st) == before and not (st / "cache").exists()
    assert 1 < server.peak <= 5, server.peak
    assert len([p for p in server.paths() if p.startswith("/wide/p/")]) <= 10, server.paths()
    server.clear()
    server.rule("/wide/p/", "delay", 0.3)
    s.value(st, "install", "meta")
    assert len(s.names(st)) == 10 and 1 < server.peak <= 5, server.peak
    assert len(list((st / "cache").iterdir())) == 10
    matrix.append(f"parallel downloads: 10 archives, peak {server.peak} of at most 5, one failure fails all")


# ------------------------------------------------------------------ progress
def progress(url, digest):
    """Progress only on a terminal (standard error), never with --json or when
    standard error is not a terminal; standard output is the same either way."""
    def fresh(label):
        st = s.state(label)
        s.value(st, "repo", "add", "web", url, "--root-sha256", digest)
        return st

    def on_pty(args, columns):
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, columns, 0, 0))
        try:
            result = invoke(args, add_root=False, stderr=slave)
        finally:
            os.close(slave)
        out = b""
        while True:
            try:
                chunk = os.read(master, 65536)
            except OSError:
                break
            if not chunk:
                break
            out += chunk
        os.close(master)
        return result.stdout, out

    a, b = fresh("progress-pty"), fresh("progress-pipe")
    stdout_tty, shown = on_pty(["install", "hello@1", "--root", a], 40)
    piped = invoke(["install", "hello@1", "--root", b], add_root=False)
    assert b"downloaded hello@1.0.0" in shown and b"downloaded libgreet@1.0.0" in shown and b"\x1b[K" in shown, shown
    for line in shown.replace(b"\r\n", b"\n").split(b"\n"):
        for part in line.split(b"\r"):
            assert len(part.replace(b"\x1b[K", b"").decode()) <= 39, (part, shown)
    assert piped.stderr == b"" and b"\x1b" not in piped.stdout, piped
    # The state path and the random generation name differ between two states.
    norm = lambda out, st: re.sub(rb"g-[0-9a-f]{32}", b"g-ID", out.replace(str(st).encode(), b"STATE"))
    assert norm(stdout_tty, a) == norm(piped.stdout, b), (stdout_tty, piped.stdout)
    j1, j2 = fresh("progress-json-pty"), fresh("progress-json-pipe")
    json_tty, json_shown = on_pty(["install", "hello@1", "--json", "--root", j1], 80)
    json_piped = invoke(["install", "hello@1", "--json", "--root", j2], add_root=False)
    assert json_shown == b"" and json_piped.stderr == b"", (json_shown, json_piped.stderr)
    assert norm(json_tty, j1) == norm(json_piped.stdout, j2)
    v1, v2 = fresh("progress-verbose-pty"), fresh("progress-verbose-pipe")
    _, verbose_shown = on_pty(["install", "hello@1", "--verbose", "--root", v1], 80)
    verbose_piped = invoke(["install", "hello@1", "--verbose", "--root", v2], add_root=False)
    assert verbose_shown.replace(b"\r\n", b"\n").startswith(verbose_piped.stderr), (verbose_shown, verbose_piped.stderr)
    matrix.append("progress: pseudo-terminal 40 columns, pipe and --json unchanged")


# ------------------------------------------------------------------ fault matrix
def faults(directory, digest):
    """Error and SIGKILL at every checkpoint of an install over HTTP."""
    base = s.state("http-matrix-base")
    s.value(base, "repo", "add", "matrix", directory, "--root-sha256", digest)
    baseline = s.base / "http-matrix-baseline"
    if baseline.exists():
        shutil.rmtree(baseline)
    shutil.copytree(base, baseline, symlinks=True)
    work = s.base / "http-matrix-work"

    def reset():
        if work.exists():
            shutil.rmtree(work)
        shutil.copytree(baseline, work, symlinks=True)
    reset()
    calibration = s.spam(work, "install", "hello@1", executable=fault)
    steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert len(steps) == 28, steps
    assert sum(l.endswith(" download-started") for l in steps) == 2, steps
    assert sum(l.endswith(" download-finished") for l in steps) == 2, steps
    assert sum(l.endswith(" cache-written") for l in steps) == 2, steps
    for number in range(1, len(steps) + 1):
        for killed in [False, True]:
            reset()
            injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            s.spam(work, "install", "hello@1", executable=fault, status=-9 if killed else 1, environment=injected)
            assert s.value(work, "check")["ok"], (number, killed)
            assert s.names(work) in (set(), {("hello", "1.0.0"), ("libgreet", "1.0.0")}), (number, killed)
            # Only verified archives are ever in the cache.
            for p in (work / "cache").iterdir() if (work / "cache").exists() else []:
                assert p.name == hashlib.sha256(p.read_bytes()).hexdigest() + ".slpkg", p
            assert not tmp_leftovers(work), (number, killed, tmp_leftovers(work))
            s.value(work, "install", "hello@1")
            assert s.names(work) == {("hello", "1.0.0"), ("libgreet", "1.0.0")} and s.value(work, "check")["ok"]
    matrix.append(f"install over HTTP: {len(steps)} checkpoints, error and SIGKILL at each")


def user_scope(url, digest):
    """The default user scope (HOME), no --root: ~/.local/bin links (root: --user)."""
    flags = ["--user"] if ROOT else []

    def run(*args, status=0):
        r = invoke([*args, *flags, "--json"], status=status, add_root=False)
        return json.loads(r.stdout) if status == 0 else json.loads(r.stderr)["error"]
    run("repo", "add", "web", url, "--root-sha256", digest)
    run("install", "hello@1")
    link = home / ".local/bin/hello"
    ran = subprocess.run([link], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    assert run("check")["ok"]
    matrix.append("user scope over HTTP" + (" (--user as root)" if ROOT else " as an ordinary user"))


try:
    outside = Path("/var/lib/spam")
    before_system = snapshot(outside) if os.access(outside, os.R_OK | os.X_OK) or not outside.exists() else "unreadable"
    directory, digest, state, url = basics()
    offline(state, url, directory, digest)
    user_scope(url, digest)
    progress(url, digest)
    misbehaviour(url, directory, digest)
    mirrors(digest)
    parallel()
    mixed_order()
    criterion9_over_http()
    runpy.run_path(str(root / "scripts/tests/spam-http-repo-servers.py"))["run"](dict(
        s=s, server=server, httpfixture=httpfixture, invoke=invoke, fault=fault, env=env, snapshot=snapshot,
        matrix=matrix, scratch=scratch, fault_error=fault_error, tmp_leftovers=tmp_leftovers, R=R, root=root))
    clean_dir, clean_digest, _ = standard(s, "matrix")
    faults(clean_dir, clean_digest)
    after_system = snapshot(outside) if os.access(outside, os.R_OK | os.X_OK) or not outside.exists() else "unreadable"
    assert after_system == before_system, "the suite changed /var/lib/spam"
    report.write_text(f"test: spam-http-repo\nresult: PASS\nchecks: {checks}\n" + "\n".join(matrix) + "\n")
    print(f"spam-http-repo: PASS ({checks} commands; {'; '.join(matrix)}); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-http-repo\nresult: FAIL\nchecks: {checks}\nerror: {error!r}\n" + "\n".join(matrix) + "\n")
    raise
finally:
    server.stop()
